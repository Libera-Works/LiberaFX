// GPU particles as Topology sources in Godot (#82 W8-4). See LiberaFxGodotGpuTopology.h.
#include "LiberaFxGodotGpuTopology.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotRibbonMaterial.h"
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

constexpr auto publishPushBytes = 16u;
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

// The buffers that a topology's list names, in the order of `given`.
enum Given : std::uint32_t { Particles, Drawn, PointRows, History, Meta, Points, Segments, Counters, DrawnPoints, DrawnSegments, DrawnCounters, Starts, Ranks,
    Outputs, CustomProgram, CustomData, GivenCount };
constexpr auto kLbMostRegisterBytes = std::uint64_t{512} * 1024 * 1024;
constexpr auto kLbCustomRegistersSlot = 2u; // GpuTopologyCustom.shader.json: Registers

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
    if (ready()) return Result::Ok;
    constexpr gpu_work::Module modules[]{gpu_work::Module::Topology, gpu_work::Module::TopologyCustom, gpu_work::Module::TopologyInterpolate,
        gpu_work::Module::TopologyRender, gpu_work::Module::TopologySurface};
    for (auto index = std::size_t{}; index < programs.size(); ++index)
        if (const auto made = programs[index].create(device, modules[index], error); made != Result::Ok) return made;
    if (const auto made = compile(device, liberafx::gpu::shaders::kLbGpuTopologyPublish, "LiberaFX GPU topology Publish", publishShader, publishPipeline, error);
        made != Result::Ok)
        return made;
    return compile(device, kLbGpuSurfacePublishSource, "LiberaFX GPU ribbon surface publish", surfacePublishShader, surfacePublishPipeline, error);
}

namespace {
// #479: PointRows with another surface behind its rows.
auto replaceSurface(RenderingDevice& device, GpuTopologyResources& topology) -> bool
{
    if (topology.pointRows.is_valid()) device.free_rid(topology.pointRows); // and the sets that name it
    const auto bytes = static_cast<std::uint32_t>(topology.cornerRows.size());
    topology.pointRows = buffer(device, 64u + std::uint64_t{bytes});
    if (!topology.pointRows.is_valid()) return false;
    if (bytes != 0 && device.buffer_update(topology.pointRows, 64, bytes, topology.cornerRows) != OK) return false;
    topology.surfaceStale = false;
    return true;
}

// The draw's settings and the values of this step.
auto topologyInput(const GpuTopologyDraw& draw, const GpuTopologyResources& topology, std::uint32_t capacity, float time, TopologyStage stage) -> gpu_work::TopologyInput
{
    auto input = gpu_work::TopologyInput{};
    input.stage = stage == TopologyStage::All ? gpu_work::TopologyStage::All : stage == TopologyStage::Step ? gpu_work::TopologyStage::Step : gpu_work::TopologyStage::Frame;
    input.capacity = capacity;
    input.builtCapacity = draw.builtCapacity(capacity);
    input.reset = topology.reset ? 1u : 0u;
    input.rule = draw.rule;
    input.metric = draw.metric;
    input.falloff = draw.falloff;
    input.aggregate = draw.aggregate;
    input.passes = draw.passes;
    input.includeSelf = draw.includeSelf;
    input.trailPoints = draw.trailPoints;
    input.maxNeighbors = draw.maxNeighbors;
    input.subdivisions = draw.subdivisions;
    input.curve = draw.curve;
    input.crossRibbon = draw.crossRibbon;
    input.loop = draw.loop;
    input.valueRows = draw.valueRows;
    input.pointValues = draw.pointValues.data();
    input.pointValueCount = static_cast<std::uint32_t>(draw.pointValues.size());
    input.particleLayout = topology.particleLayout;
    input.customStride = topology.customStride;
    input.uvMode = draw.uvMode;
    input.maxAge = draw.maxAge;
    input.minDistance = draw.minDistance;
    input.maxSegment = draw.maxSegment;
    input.maxLength = draw.maxLength;
    input.tailWidth = draw.tailWidth;
    input.tailAlpha = draw.tailAlpha;
    input.width = draw.width;
    input.radius = draw.radius;
    input.maxDistance = draw.maxDistance;
    input.blendWeight = draw.blendWeight;
    input.filterLength = draw.filterLength;
    input.links = draw.links;
    input.time = time;
    std::copy(draw.uv.begin(), draw.uv.end(), input.uv);
    std::copy(draw.tint.begin(), draw.tint.end(), input.tint);
    std::copy(draw.center.begin(), draw.center.end(), input.center);
    std::copy(topology.pointsToEffect.begin(), topology.pointsToEffect.end(), &input.pointRows[0][0]);
    if (!draw.custom()) return input;
    input.custom.program = CustomProgram;
    input.custom.registers = draw.customRegisters;
    input.custom.outputStride = draw.customStride;
    input.custom.linkTo = draw.customLinkTo;
    input.custom.width = draw.customWidth;
    input.custom.color = draw.customColor;
    input.custom.wrap = draw.customWrap;
    input.custom.inputCount = static_cast<std::uint32_t>(draw.customInputs.size());
    input.custom.inputs = draw.customInputs.empty() ? nullptr : draw.customInputs.front().data();
    return input;
}
} // namespace

auto setupTopologies(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const RID& particles,
    const RID& drawn, std::uint32_t particleLayout, const RID& customData, std::uint32_t customStride, std::uint32_t capacity, const std::vector<GpuTopologyDraw>& draws, std::vector<GpuTopologyResources>& out,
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
        topology.particleLayout = particleLayout;
        const auto& shown = draw.publishOnly ? particles : drawn; // #277: published points are the last step's
        const auto interpolate = draw.subdivisions > 1u; // #409
        if (draw.custom() && (draw.customRegisters == 0 || std::uint64_t{capacity} * draw.customRegisters * 4u > kLbMostRegisterBytes)) // #225: register words
            return fail(error, "GPU Custom Topology register budget exceeded", Result::InsufficientWork);
        const auto sizes = gpu_work::topologySizes(topologyInput(draw, topology, capacity, 0.0f, TopologyStage::All));
        topology.pointCapacity = draw.pointCapacity(capacity);
        topology.curvePieces = draw.curvePieces();
        topology.pointTriples = topology.pointCapacity + (topology.pointCapacity * draw.valueRows + 2u) / 3u;
        topology.texels = 2u + topology.pointTriples * 3u + (topology.pointCapacity + 3u) / 4u;
        topology.width = std::min(topology.texels, maxImageWidth);
        const auto height = (topology.texels + topology.width - 1u) / topology.width;
        if (height > maxSize) return fail(error, "GPU topology points exceed this device's texture limits", Result::InsufficientWork);
        topology.history = buffer(device, std::uint64_t{16} * sizes.history);
        topology.meta = buffer(device, std::uint64_t{16} * sizes.meta);
        topology.points = buffer(device, topology.pointBytes());
        topology.segments = buffer(device, std::uint64_t{4} * topology.pointCapacity);
        topology.counterWords = sizes.counters;
        topology.counters = buffer(device, std::uint64_t{4} * (interpolate ? sizes.drawnCounters : sizes.counters));
        topology.built = {topology.points, topology.segments, topology.counters, topology.pointCapacity};
        if (interpolate)
        {
            topology.built = {buffer(device, std::uint64_t{16} * sizes.points), buffer(device, std::uint64_t{4} * sizes.segments),
                buffer(device, std::uint64_t{4} * sizes.counters), draw.builtCapacity(capacity)};
            topology.starts = buffer(device, std::uint64_t{4} * sizes.starts);
        }
        if (draw.custom())
        {
            topology.customProgram = device.storage_buffer_create(static_cast<std::uint32_t>(draw.customPacket.size()), draw.customPacket);
            topology.customRanks = buffer(device, std::uint64_t{4} * sizes.ranks);
            topology.customOutputs = buffer(device, std::uint64_t{4} * sizes.outputs);
            const auto registers = topology.work.get(device, static_cast<std::uint32_t>(gpu_work::Module::TopologyCustom), kLbCustomRegistersSlot, 4,
                capacity * draw.customRegisters);
            if (!topology.customProgram.is_valid() || !topology.customRanks.is_valid() || !topology.customOutputs.is_valid() || !registers.is_valid())
                return fail(error, "Could not allocate GPU Custom Topology buffers", Result::InsufficientWork);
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
            !topology.built.counters.is_valid() || (interpolate && !topology.starts.is_valid()))
            return fail(error, "Could not allocate GPU topology buffers", Result::InsufficientWork);
        topology.sources = {particles, shown};
        topology.customData = customData;
        topology.customStride = customData.is_valid() ? customStride : 0u;
        topology.valueRows = draw.valueRows;
        auto publish = TypedArray<RDUniform>{};
        publish.append(gpu_runtime_detail::storageUniform(0, topology.points));
        publish.append(gpu_runtime_detail::storageUniform(1, topology.segments));
        publish.append(gpu_runtime_detail::storageUniform(2, topology.counters));
        publish.append(gpu_runtime_detail::imageUniform(3, topology.output));
        topology.publish = device.uniform_set_create(publish, pipelines.publishShader, 0);
        if (!topology.publish.is_valid()) return fail(error, "Could not bind GPU topology buffers", Result::NotReady);
        if (draw.rendered())
        {
            const auto result = setupTopologyRender(device, draw, topology, error);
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
    static thread_local auto builder = gpu_work::Builder{};
    auto publishPush = PackedByteArray{};
    if (publishPush.resize(publishPushBytes) != OK) return false;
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
            if (topology.surfaceStale && !replaceSurface(device, topology)) return false;
            if (!topology.surfaceEdges || rows.resize(64) != OK) return false;
            putFloats(rows.ptrw() + 48, {static_cast<float>(topology.surfaceEdges->points), static_cast<float>(topology.born >> 16u),
                static_cast<float>(topology.born & 0xffffu), 0.0f});
        }
        if (device.buffer_update(topology.pointRows, 0, static_cast<std::uint32_t>(rows.size()), rows) != OK) return false;
        // The ranks stay for the frames that build again between two steps (#277).
        if (draw.custom() && step && device.buffer_clear(topology.customRanks, 0, (2u * capacity + 1u) * 4u) != OK) return false;
        publishPush.fill(0);
        putWords(publishPush.ptrw(), {topology.width, topology.texels, topology.pointTriples, topology.pointCapacity});
        const auto several = draw.subdivisions > 1u;
        const auto unbound = gpu_work::kLbUnbound;
        auto buffers = gpu_work::TopologyBuffers{};
        buffers.particles = Particles;
        buffers.drawn = Drawn;
        buffers.pointRows = PointRows;
        buffers.history = History;
        buffers.meta = Meta;
        buffers.points = Points;
        buffers.segments = Segments;
        buffers.counters = Counters;
        buffers.drawnPoints = several ? DrawnPoints : unbound;
        buffers.drawnSegments = several ? DrawnSegments : unbound;
        buffers.drawnCounters = several ? DrawnCounters : unbound;
        buffers.starts = several ? Starts : unbound;
        buffers.ranks = draw.custom() ? Ranks : unbound;
        buffers.outputs = draw.custom() ? Outputs : unbound;
        buffers.customData = topology.customStride != 0 ? CustomData : unbound;
        const RID given[GivenCount]{topology.sources[0], topology.sources[1], topology.pointRows, topology.history, topology.meta, topology.built.points,
            topology.built.segments, topology.built.counters, topology.points, topology.segments, topology.counters, topology.starts, topology.customRanks,
            topology.customOutputs, topology.customProgram, topology.customData};
        builder.reset();
        gpu_work::addTopology(builder, topologyInput(draw, topology, capacity, time, stage), buffers);
        const auto work = builder.view();
        auto unused = RID{};
        // A rule without passes in the step (a chain's) has an empty list.
        if (work.dispatchCount != 0 && !recordGpuWork(device, pipelines.programs, work, given, GivenCount, topology.work, unbound, unused)) return false;
        if (step) topology.reset = false;
        if (!build) continue;
        // #285: each further camera's copy starts from the built points and is evaluated and published before the ribbon's own Render Graph
        // rewrites them.
        if (!prepareTopologyViewVariants(device, pipelines, draw, topology)) return false;
        if (!skipped && draw.rendered() && !topology.viewVariants.empty())
        {
            for (auto& variant : topology.viewVariants)
                if (!variant.shared && device.buffer_copy(topology.points, variant.points, 0, 0, topology.pointBytes()) != OK)
                    return false;
            if (!recordTopologyViewVariants(device, pipelines, own, topology, publishPush, publishPushBytes)) return false;
        }
        // #128: the Ribbon renderer's Render Graph rewrites the built points before the image.
        if (draw.rendered() && !(skipped && topology.renderSkipped) &&
            !recordTopologyRender(device, pipelines, own, topology, topology.points, topology.work))
            return false;
        if (draw.publishOnly || skipped) continue; // #140: a publish-only topology is never drawn, so its image is never read
        const auto list = device.compute_list_begin();
        if (list < 0) return false;
        device.compute_list_bind_compute_pipeline(list, pipelines.publishPipeline);
        device.compute_list_bind_uniform_set(list, topology.publish, 0);
        device.compute_list_set_push_constant(list, publishPush, publishPushBytes);
        device.compute_list_dispatch(list, (topology.texels + 63u) / 64u, 1, 1);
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
        releaseTopologyViewVariants(device, topology, true);
        releaseTopologySurface(device, topology);
        topology.work.release(device);
        // Godot frees a uniform set with any resource it references: free only live sets.
        if (topology.publish.is_valid() && device.uniform_set_is_valid(topology.publish)) device.free_rid(topology.publish);
        topology.publish = RID{};
        // Without Interpolate the built set is the drawn one.
        if (topology.built.points != topology.points)
            for (const auto& resource : {topology.built.points, topology.built.segments, topology.built.counters})
                if (resource.is_valid()) device.free_rid(resource);
        topology.built = {};
        for (auto* resource : {&topology.history, &topology.meta, &topology.points, &topology.segments, &topology.counters,
                 &topology.output, &topology.pointRows, &topology.starts, &topology.customProgram, &topology.customRanks, &topology.customOutputs,
                 &topology.renderProgram})
        {
            if (resource->is_valid()) device.free_rid(*resource);
            *resource = RID{};
        }
    }
}

} // namespace liberafx::godot_adapter::gpu_detail
