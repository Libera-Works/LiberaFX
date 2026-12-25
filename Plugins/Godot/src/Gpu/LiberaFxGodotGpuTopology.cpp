// GPU particles as Topology sources in Godot (#82 W8-4). See LiberaFxGodotGpuTopology.h.
#include "LiberaFxGodotGpuTopology.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotRibbonMaterial.h"
#include "Shaders/LiberaGpuTopology.h"
#include "Shaders/LiberaGpuTopologyPublish.h"
#include "Shaders/LiberaGpuTopologyStrip.h"

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

constexpr auto topologyPushBytes = 128u; // Godot's push constant limit: the GpuTopology constants fill it exactly
constexpr auto publishPushBytes = 16u;
enum TopologyKernel : std::uint32_t { Trail, Neighbors, Seed, Relax, Build, Args, Publish };
constexpr auto maxImageWidth = 4096u;
// One mesh holds this many quads; the MultiMesh instance picks the chunk (no per-vertex buffers).
constexpr auto chunkQuads = 1024u;
constexpr auto kLbChunkVertices = chunkQuads * 6u;

constexpr auto topologyMaterialSource =
#include "Shaders/LgpkTopology.gdshader.inc"
;

auto compile(RenderingDevice& device, const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> Result
{
    return liberafx::godot_adapter::sharedCompute(device, source, name, shader, pipeline, error) ? Result::Ok : Result::NotReady;
}

auto buffer(RenderingDevice& device, std::uint64_t bytes) -> RID
{
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(bytes)) != OK) return {};
    zero.fill(0);
    return device.storage_buffer_create(static_cast<std::uint32_t>(bytes), zero);
}

void putWords(std::uint8_t* bytes, std::initializer_list<std::uint32_t> values)
{
    for (const auto value : values)
    {
        gpu_detail::putWord(bytes, value);
        bytes += 4;
    }
}

void putFloats(std::uint8_t* bytes, std::initializer_list<float> values)
{
    for (const auto value : values)
    {
        gpu_detail::putFloat(bytes, value);
        bytes += 4;
    }
}

// Built once per process; released when the extension unloads.
std::array<Ref<Shader>, 2> whiteTopologyShaders; // the second one for a slot that adds
std::array<Ref<Shader>, 8 * surface::kLbBlends> topologyProgramShaders;
} // namespace

auto topologyShader(bool slotAdds) -> Ref<Shader>
{
    auto& shader = whiteTopologyShaders[slotAdds ? 1 : 0];
    const auto blend = surface::inView(surface::Blend::Alpha, 0, slotAdds);
    if (shader.is_valid()) return shader;
    shader.instantiate();
    shader->set_code(String("shader_type spatial;\n"
        "render_mode unshaded, cull_disabled, shadows_disabled") + surface::renderModes(blend) +
        ", depth_test_disabled;\n" + (slotAdds ? surface::defines(blend) : String()) + liberafx::gpu::shaders::kLbGpuTopologyStrip + topologyMaterialSource);
    return shader;
}

auto topologyProgramShader(surface::Blend blend, bool doubleSided, bool lodFade, bool values) -> Ref<Shader>
{
    auto& shader = topologyProgramShaders[static_cast<std::size_t>(blend) * 8 + (values ? 4 : 0) + (lodFade ? 2 : 0) + (doubleSided ? 1 : 0)];
    if (shader.is_valid()) return shader;
    shader.instantiate();
    // A strip's triangles do not say which side is its front (the camera or the Render Graph decides): the shader finds out.
    shader->set_code(String("shader_type spatial;\n"
        "render_mode unshaded, cull_disabled, shadows_disabled") + surface::renderModes(blend) + ";\n" + surface::defines(blend) +
        (doubleSided ? "" : "#define LIBERA_RIBBON_ONE_SIDED\n") + liberafx::gpu::shaders::kLbGpuTopologyStrip +
        ribbon_material::programSource(lodFade, values) + topologyMaterialSource);
    return shader;
}

void releaseTopologyShaders()
{
    for (auto& shader : whiteTopologyShaders) shader.unref();
    for (auto& shader : topologyProgramShaders) shader.unref();
}

auto GpuTopologyPipelines::create(RenderingDevice& device, String& error) -> Result
{
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuTopologyTrail, kLbGpuTopologyNeighbors, kLbGpuTopologySeed, kLbGpuTopologyRelax, kLbGpuTopologyBuild,
        kLbGpuTopologyArgs, kLbGpuTopologyPublish};
    const char* names[] = {"LiberaFX GPU topology Trail", "LiberaFX GPU topology Neighbors", "LiberaFX GPU topology Seed",
        "LiberaFX GPU topology Relax", "LiberaFX GPU topology Build", "LiberaFX GPU topology Args", "LiberaFX GPU topology Publish"};
    for (auto index = 0u; index < count; ++index)
    {
        const auto result = compile(device, sources[index], names[index], shaders[index], pipelines[index], error);
        if (result != Result::Ok) return result;
    }
    auto result = createCustomPipelines(device, *this, error);
    if (result == Result::Ok) result = createInterpolatePipelines(device, *this, error);
    if (result == Result::Ok) result = createTopologyRenderPipelines(device, *this, error);
    return result != Result::Ok ? result : createSurfacePipelines(device, *this, error);
}

namespace gpu_topology_detail {
void bindTopologyBuild(RenderingDevice& device, const GpuTopologyPipelines& pipelines, GpuTopologyResources& topology)
{
    for (auto kernel = 0u; kernel < GpuTopologyPipelines::publish; ++kernel)
    {
        auto bindings = TypedArray<RDUniform>{};
        for (const auto& [binding, resource] : std::initializer_list<std::pair<std::int32_t, RID>>{{0, topology.sources[0]},
                 {1, topology.history}, {2, topology.meta}, {3, topology.built.points}, {4, topology.built.segments}, {5, topology.built.counters},
                 {6, topology.pointRows}, {7, topology.sources[1]}})
            bindings.append(gpu_runtime_detail::storageUniform(binding, resource));
        topology.uniforms[kernel] = device.uniform_set_create(bindings, pipelines.shaders[kernel], 0);
    }
}

// #479: PointRows with another surface behind its rows.
auto replaceSurface(RenderingDevice& device, const GpuTopologyPipelines& pipelines, GpuTopologyResources& topology) -> bool
{
    for (auto kernel = 0u; kernel < GpuTopologyPipelines::publish; ++kernel)
        if (topology.uniforms[kernel].is_valid() && device.uniform_set_is_valid(topology.uniforms[kernel])) device.free_rid(topology.uniforms[kernel]);
    if (topology.pointRows.is_valid()) device.free_rid(topology.pointRows);
    const auto bytes = static_cast<std::uint32_t>(topology.cornerRows.size());
    topology.pointRows = buffer(device, 64u + std::uint64_t{bytes});
    if (!topology.pointRows.is_valid()) return false;
    if (bytes != 0 && device.buffer_update(topology.pointRows, 64, bytes, topology.cornerRows) != OK) return false;
    bindTopologyBuild(device, pipelines, topology);
    topology.surfaceStale = false;
    return topology.uniforms[Build].is_valid();
}
}

auto setupTopologies(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const RID& particles,
    const RID& drawn, std::uint32_t capacity, const std::vector<GpuTopologyDraw>& draws, std::vector<GpuTopologyResources>& out,
    String& error) -> Result
{
    if (draws.empty()) return Result::Ok;
    if (!pipelines.ready() || !particles.is_valid() || !drawn.is_valid()) return fail(error, "GPU topology pipelines are not ready", Result::NotReady);
    // Copy-from lets verification read the published image back; playback never does.
    const auto usage = RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT;
    if (!device.texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, usage))
        return fail(error, "GPU topologies require RGBA32Float storage and sampling", Result::UnsupportedBinary);
    const auto maxSize = static_cast<std::uint64_t>(device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D));
    out.resize(draws.size());
    for (auto index = std::size_t{}; index < draws.size(); ++index)
    {
        const auto& draw = draws[index];
        auto& topology = out[index];
        const auto trail = draw.rule == 1;
        const auto neighbours = draw.neighbours();
        const auto& shown = draw.publishOnly ? particles : drawn; // #277: published points are the last step's
        const auto interpolate = draw.subdivisions > 1u; // #409
        topology.pointCapacity = draw.pointCapacity(capacity);
        topology.curvePieces = draw.curvePieces();
        topology.pointTriples = topology.pointCapacity + (topology.pointCapacity * draw.valueRows + 2u) / 3u;
        topology.texels = 2u + topology.pointTriples * 3u + (topology.pointCapacity + 3u) / 4u;
        topology.width = std::min(topology.texels, maxImageWidth);
        const auto height = (topology.texels + topology.width - 1u) / topology.width;
        if (height > maxSize) return fail(error, "GPU topology points exceed this device's texture limits", Result::InsufficientWork);
        // Trail: TrailPoints x 3 vectors (and the value rows, #341) per slot. Neighbour rules: 16 vectors of neighbour slots and 2 colours.
        topology.history = buffer(device, std::uint64_t{16} * (trail ? std::uint64_t{capacity} * draw.trailPoints * (3u + draw.valueRows) :
            neighbours ? std::uint64_t{capacity} * 18u : 1u));
        topology.meta = buffer(device, std::uint64_t{16} * (trail || neighbours ? capacity : 1u));
        topology.points = buffer(device, topology.pointBytes());
        topology.segments = buffer(device, std::uint64_t{4} * topology.pointCapacity);
        // Neighbour rules add the per-slot reached distances (Shortest Path) after 16 shared counters.
        topology.counterWords = neighbours ? 16u + capacity : 8u;
        topology.counters = buffer(device, std::uint64_t{interpolate ? 8u : topology.counterWords} * 4u);
        topology.built = {topology.points, topology.segments, topology.counters, topology.pointCapacity};
        if (interpolate)
        {
            const auto built = draw.builtCapacity(capacity);
            topology.built = {buffer(device, std::uint64_t{16} * built * (3u + draw.valueRows)), buffer(device, std::uint64_t{4} * built),
                buffer(device, std::uint64_t{topology.counterWords} * 4u), built};
        }
        topology.pointRows = buffer(device, 48u);
        auto format = Ref<RDTextureFormat>{};
        format.instantiate();
        format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
        format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
        format->set_width(topology.width);
        format->set_height(height);
        format->set_depth(1);
        format->set_array_layers(1);
        format->set_mipmaps(1);
        format->set_usage_bits(usage);
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        topology.output = device.texture_create(format, view);
        if (!topology.history.is_valid() || !topology.meta.is_valid() || !topology.points.is_valid() ||
            !topology.segments.is_valid() || !topology.counters.is_valid() || !topology.output.is_valid() ||
            !topology.pointRows.is_valid() || !topology.built.points.is_valid() || !topology.built.segments.is_valid() ||
            !topology.built.counters.is_valid())
            return fail(error, "Could not allocate GPU topology buffers", Result::InsufficientWork);
        if (interpolate)
        {
            const auto result = setupInterpolate(device, pipelines, topology, error);
            if (result != Result::Ok) return result;
        }
        topology.sources = {particles, shown};
        gpu_topology_detail::bindTopologyBuild(device, pipelines, topology);
        auto publish = TypedArray<RDUniform>{};
        publish.append(gpu_runtime_detail::storageUniform(0, topology.points));
        publish.append(gpu_runtime_detail::storageUniform(1, topology.segments));
        publish.append(gpu_runtime_detail::storageUniform(2, topology.counters));
        publish.append(gpu_runtime_detail::imageUniform(3, topology.output));
        topology.uniforms[Publish] = device.uniform_set_create(publish, pipelines.shaders[Publish], 0);
        for (const auto& uniforms : topology.uniforms)
            if (!uniforms.is_valid()) return fail(error, "Could not bind GPU topology buffers", Result::NotReady);
        if (draw.custom())
        {
            const auto result = setupCustom(device, pipelines, particles, shown, capacity, draw, topology, error);
            if (result != Result::Ok) return result;
        }
        if (draw.rendered())
        {
            const auto result = setupTopologyRender(device, pipelines, draw, topology, error);
            if (result != Result::Ok) return result;
        }
        if (draw.surface() && !draw.publishOnly)
        {
            const auto result = setupTopologySurface(device, pipelines, draw, topology, error);
            if (result != Result::Ok) return result;
        }
        topology.reset = true;
    }
    return Result::Ok;
}

auto recordTopologies(RenderingDevice& device, const GpuTopologyPipelines& pipelines, std::uint32_t capacity,
    float time, const GpuTopologyRenderFrame& frame, const std::vector<GpuTopologyDraw>& draws,
    std::vector<GpuTopologyResources>& resources, TopologyStage requested, int linkGroup) -> bool
{
    if (resources.empty()) return true;
    if (resources.size() != draws.size() || !pipelines.ready()) return false;
    auto push = PackedByteArray{};
    auto publishPush = PackedByteArray{};
    if (push.resize(topologyPushBytes) != OK || publishPush.resize(publishPushBytes) != OK) return false;
    for (auto index = std::size_t{}; index < draws.size(); ++index)
    {
        const auto& draw = draws[index];
        auto& topology = resources[index];
        if ((draw.links != 0 ? static_cast<int>(draw.group) : -1) != linkGroup) continue; // #469
        // #277: a publish-only topology is whole after its step; nothing of it is drawn.
        if (draw.publishOnly && requested == TopologyStage::Frame) continue;
        const auto stage = draw.publishOnly ? TopologyStage::All : requested;
        const auto step = stage != TopologyStage::Frame, build = stage != TopologyStage::Step;
        const auto skipped = topology.drawSkipped && !draw.publishOnly; // #254
        if (stage == TopologyStage::Frame && (skipped || topology.reset)) continue; // reset: no step has run yet
        // #285: a ribbon split per camera evaluates its own node's points with its first camera.
        auto own = frame;
        if (!topology.viewGroupRows.empty()) useTopologyView(own, topology.viewGroupRows.front());
        // #277: a frame's build starts from no points and segments; the step's reached distances stay.
        if (device.buffer_clear(topology.built.counters, 0, step ? topology.counterWords * 4u : 8u) != OK) return false;
        auto rows = PackedByteArray{};
        if (rows.resize(48) != OK) return false;
        for (auto lane = 0u; lane < 12u; ++lane) putFloat(rows.ptrw() + lane * 4u, topology.pointsToEffect[lane]);
        if (draw.surfaceSet >= 0)
        {
            if (topology.surfaceStale && !gpu_topology_detail::replaceSurface(device, pipelines, topology)) return false;
            if (!topology.surfaceEdges || rows.resize(64) != OK) return false;
            putFloats(rows.ptrw() + 48, {static_cast<float>(topology.surfaceEdges->points), static_cast<float>(topology.born >> 16u),
                static_cast<float>(topology.born & 0xffffu), 0.0f});
        }
        if (device.buffer_update(topology.pointRows, 0, static_cast<std::uint32_t>(rows.size()), rows) != OK) return false;
        if (draw.custom() && !updateCustom(device, capacity, time, draw, topology, step)) return false;
        push.fill(0);
        auto* bytes = push.ptrw();
        const auto trail = draw.rule == 1;
        const auto neighbours = draw.neighbours();
        putWords(bytes, {capacity, draw.packedRule(0), trail ? draw.trailPoints : neighbours ? draw.maxNeighbors : 1u,
            topology.built.capacity, topology.built.capacity, draw.buildPlanes(), draw.uvMode, topology.reset ? 1u : 0u});
        putFloats(bytes + 32, {time, draw.maxAge, draw.minDistance, draw.maxSegment, draw.tailWidth, draw.tailAlpha,
            draw.width});
        putFloats(bytes + 64, {draw.uv[0], draw.uv[1], draw.uv[2], draw.uv[3]});
        putFloats(bytes + 80, {draw.tint[0], draw.tint[1], draw.tint[2], draw.tint[3], draw.center[0], draw.center[1], draw.center[2], draw.maxLength,
            draw.radius, draw.maxDistance, draw.blendWeight, draw.filterLength});
        publishPush.fill(0);
        putWords(publishPush.ptrw(), {topology.width, topology.texels, topology.pointTriples, topology.pointCapacity});
        if (build && !prepareTopologyViewVariants(device, pipelines, draw, topology)) return false;
        const auto views = build && !skipped && draw.rendered() && !topology.viewVariants.empty();
        auto list = device.compute_list_begin();
        if (list < 0) return false;
        const auto groups = (capacity + 63u) / 64u;
        const auto dispatch = [&](TopologyKernel kernel, std::uint32_t pass)
        {
            gpu_detail::putWord(push.ptrw() + 4, draw.packedRule(pass));
            device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[kernel]);
            device.compute_list_bind_uniform_set(list, topology.uniforms[kernel], 0);
            device.compute_list_set_push_constant(list, push, topologyPushBytes);
            device.compute_list_dispatch(list, kernel == Args ? 1u : groups, 1, 1);
            device.compute_list_add_barrier(list);
        };
        if (step)
        {
            if (trail) dispatch(Trail, 0);
            if (neighbours) dispatch(Neighbors, 0);
            if (draw.rule == 4) dispatch(Seed, 0);
            if (draw.rule == 4 || draw.rule == 5)
                for (auto relax = 0u; relax < draw.passes; ++relax) dispatch(Relax, relax);
            topology.reset = false;
        }
        if (draw.custom()) recordCustom(device, list, pipelines, capacity, topology, stage);
        if (!build)
        {
            device.compute_list_end();
            continue;
        }
        if (!draw.custom()) dispatch(Build, 0);
        if (draw.subdivisions > 1u) recordInterpolate(device, list, pipelines, draw, topology);
        if (views) // #285: each further camera's copy starts from the built points and is evaluated and published
                   // (each in a list of its own) before the ribbon's own Render Graph rewrites them
        {
            device.compute_list_end();
            for (auto& variant : topology.viewVariants)
                if (!variant.shared && device.buffer_copy(topology.points, variant.points, 0, 0, topology.pointBytes()) != OK)
                    return false;
            if (!recordTopologyViewVariants(device, pipelines, own, topology, publishPush, publishPushBytes)) return false;
            list = device.compute_list_begin();
            if (list < 0) return false;
        }
        // #128: the Ribbon renderer's Render Graph rewrites the built points before the arguments and the image.
        if (draw.rendered() && !(skipped && topology.renderSkipped)) recordTopologyRender(device, list, pipelines, own, topology);
        if (!skipped && draw.subdivisions <= 1u) dispatch(Args, 0); // else Interpolate wrote them
        if (!draw.publishOnly && !skipped) // #140: a publish-only topology is never drawn, so its image is never read
        {
            device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[Publish]);
            device.compute_list_bind_uniform_set(list, topology.uniforms[Publish], 0);
            device.compute_list_set_push_constant(list, publishPush, publishPushBytes);
            device.compute_list_dispatch(list, (topology.texels + 63u) / 64u, 1, 1);
        }
        device.compute_list_end();
    }
    return true;
}

void attachTopologies(Node3D& root, bool topLevel, const std::vector<GpuTopologyDraw>& draws,
    std::vector<GpuTopologyResources>& resources)
{
    for (auto index = std::size_t{}; index < resources.size() && index < draws.size(); ++index)
    {
        const auto& draw = draws[index];
        auto& topology = resources[index];
        if (draw.publishOnly) continue; // #140: built only to publish GPU Topology Points, never drawn
        if (draw.surface())
        {
            topology.visualId = attachTopologySurface(root, draw, topology);
            continue;
        }
        topology.texture.instantiate();
        topology.texture->set_texture_rd_rid(topology.output);
        topology.material.instantiate();
        topology.material->set_shader(topologyShader(draw.target.adds)); // a Procedural Material's shader: bindProceduralMaterials
        topology.material->set_shader_parameter("topology_state", topology.texture);
        topology.material->set_shader_parameter("topology_width", static_cast<int>(topology.width));
        topology.material->set_shader_parameter("topology_points", static_cast<int>(topology.pointTriples));
        topology.material->set_shader_parameter("topology_segment_capacity", static_cast<int>(topology.pointCapacity));
        topology.material->set_shader_parameter("topology_planes", static_cast<int>(draw.planes()));
        topology.material->set_shader_parameter("topology_curve_pieces", static_cast<int>(topology.curvePieces));
        topology.material->set_shader_parameter("topology_chunk_vertices", static_cast<int>(kLbChunkVertices));
        topology.material->set_shader_parameter("topology_facing", draw.cameraFacing && !draw.crossRibbon);
        topology.material->set_shader_parameter("topology_up", Vector3(draw.up[0], draw.up[1], draw.up[2]));
        if (draw.materialChoice.kind == sprites::MaterialKind::Procedural)
        {
            ribbon_material::bindRepeat(*topology.material.ptr(), draw.uvMode);
            if (draw.valueRows != 0) // behind the points, in the same image
                ribbon_material::bindValues(*topology.material.ptr(), topology.texture, topology.width,
                    2u + topology.pointCapacity * 3u, draw.valueRows, 1, draw.valueRows - 1u);
        }
        // Point widths are Size.x x Width in simulation units, the whole width (#378): x SizeScale a strip is as wide as
        // a sprite of the same particle and as a CPU ribbon, as in Unreal and Unity.
        topology.widthScale = draw.sizeScale;
        topology.material->set_shader_parameter("topology_width_to_host", topology.widthScale);
        auto vertices = PackedVector3Array{};
        vertices.resize(kLbChunkVertices);
        for (auto vertex = 0u; vertex < kLbChunkVertices; ++vertex) vertices.set(vertex, Vector3(static_cast<float>(vertex), 0, 0));
        auto arrays = Array{};
        arrays.resize(Mesh::ARRAY_MAX);
        arrays[Mesh::ARRAY_VERTEX] = vertices;
        auto mesh = Ref<ArrayMesh>{};
        mesh.instantiate();
        mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
        const auto quads = std::uint64_t{topology.pointCapacity} * draw.planes();
        const auto instances = static_cast<std::int32_t>((quads + chunkQuads - 1u) / chunkQuads);
        topology.multiMesh.instantiate();
        topology.multiMesh->set_transform_format(MultiMesh::TRANSFORM_3D);
        topology.multiMesh->set_mesh(mesh);
        topology.multiMesh->set_instance_count(instances);
        // Identity instance transforms (MODEL_MATRIX is the node's); the vertex shader places everything.
        auto identity = PackedFloat32Array{};
        identity.resize(static_cast<std::int64_t>(instances) * 12);
        auto* rows = identity.ptrw();
        for (auto instance = 0; instance < instances; ++instance)
        {
            const float values[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
            std::copy(std::begin(values), std::end(values), rows + instance * 12);
        }
        topology.multiMesh->set_buffer(identity);
        auto* node = memnew(MultiMeshInstance3D);
        node->set_name("LiberaFxGpuTopology");
        node->set_as_top_level(topLevel);
        node->set_multimesh(topology.multiMesh);
        node->set_material_override(topology.material);
        if (auto* server = RenderingServer::get_singleton()) server->instance_set_ignore_culling(node->get_instance(), true);
        // Under a Render Texture target the strip draws only into the slot's layer view (#132).
        if (draw.target.renderTexture) node->set_layer_mask(render_targets::layerMask(draw.target.slot));
        topology.visualId = node->get_instance_id();
        root.add_child(node);
    }
}

void setTopologyTransform(std::vector<GpuTopologyResources>& resources, const Transform3D& effectToHost)
{
    for (auto& topology : resources)
        if (topology.material.is_valid())
        {
            topology.material->set_shader_parameter("topology_sim_to_host", effectToHost);
            topology.material->set_shader_parameter("topology_width_to_host",
                topology.widthScale * static_cast<float>(effectToHost.basis.get_column(0).length()));
        }
}

void detachTopologies(std::vector<GpuTopologyResources>& resources)
{
    for (auto& topology : resources)
    {
        if (auto* node = Object::cast_to<Node3D>(ObjectDB::get_instance(topology.visualId)))
        {
            node->hide();
            node->queue_free();
        }
        topology.visualId = 0;
        detachTopologyViewVariants(topology);
        if (topology.texture.is_valid()) topology.texture->set_texture_rd_rid(RID{});
        detachMetaball(topology.surface);
    }
}

void releaseTopologies(RenderingDevice& device, std::vector<GpuTopologyResources>& resources)
{
    for (auto& topology : resources)
    {
        releaseCustom(device, topology);
        releaseInterpolate(device, topology);
        releaseTopologyViewVariants(device, topology, true);
        releaseTopologyRender(device, topology);
        releaseTopologySurface(device, topology);
        // Godot frees a uniform set with any resource it references: free only live sets.
        for (auto& uniforms : topology.uniforms)
        {
            if (uniforms.is_valid() && device.uniform_set_is_valid(uniforms)) device.free_rid(uniforms);
            uniforms = RID{};
        }
        for (auto* resource : {&topology.history, &topology.meta, &topology.points, &topology.segments, &topology.counters,
                 &topology.output, &topology.pointRows})
        {
            if (resource->is_valid()) device.free_rid(*resource);
            *resource = RID{};
        }
    }
}

} // namespace liberafx::godot_adapter::gpu_detail
