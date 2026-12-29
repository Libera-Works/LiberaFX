// GPU Metaball Renderer in Godot. See LiberaFxGodotGpuMetaball.h.
#include "LiberaFxGodotGpuMetaball.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

constexpr auto publishPushBytes = 16u;
constexpr auto kLbDrawArgsSlot = 5u, kLbVerticesSlot = 6u; // GpuMetaball.shader.json
constexpr auto imageWidth = metaball_shaders::kLbVerticesPerRow * metaball_shaders::kLbTexelsPerVertex;
static_assert(metaball_shaders::kLbChunkVertices % 3u == 0u, "Mesh chunks hold whole triangles");

// Godot glue (not portable Libera shader code): copies the written triangles into the RGBA32F image
// the surface's vertex shader reads, four texels per vertex (position, normal, colour, uv), wound as
// Godot front faces seen from outside (clockwise: (b - a) x (c - a) against the outward normals), and
// writes the clamped vertex count to texel (0, CountRow). Vertices past the count are never read.
constexpr auto kLbPublishText = R"(
#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
struct MetaballVertex { vec4 position; vec4 normal; vec4 color; vec4 uv0; };
layout(set = 0, binding = 0, std430) readonly buffer VerticesBlock { MetaballVertex vertices[]; };
layout(set = 0, binding = 1, std430) readonly buffer DrawArgsBlock { uint drawArgs[]; };
layout(set = 0, binding = 2, rgba32f) uniform restrict writeonly image2D published;
layout(push_constant, std430) uniform Parameters { uint MaxTriangles; uint CountRow; uint Pad0; uint Pad1; } pc;
void store(uint index, MetaballVertex value) {
    ivec2 base = ivec2(int(index % 1024u) * 4, int(index / 1024u));
    imageStore(published, base, vec4(value.position.xyz, 1.0));
    imageStore(published, base + ivec2(1, 0), vec4(value.normal.xyz, 0.0));
    imageStore(published, base + ivec2(2, 0), value.color);
    imageStore(published, base + ivec2(3, 0), value.uv0);
}
void main() {
    uint triangle = gl_GlobalInvocationID.x;
    uint count = min(drawArgs[0], pc.MaxTriangles * 3u);
    count -= count % 3u;
    if (triangle == 0u) imageStore(published, ivec2(0, int(pc.CountRow)), vec4(float(count), 0.0, 0.0, 0.0));
    if (triangle >= pc.MaxTriangles || triangle * 3u + 3u > count) return;
    MetaballVertex a = vertices[triangle * 3u];
    MetaballVertex b = vertices[triangle * 3u + 1u];
    MetaballVertex c = vertices[triangle * 3u + 2u];
    vec3 outward = a.normal.xyz + b.normal.xyz + c.normal.xyz;
    if (dot(cross(b.position.xyz - a.position.xyz, c.position.xyz - a.position.xyz), outward) > 0.0) {
        MetaballVertex swap = b;
        b = c;
        c = swap;
    }
    store(triangle * 3u, a);
    store(triangle * 3u + 1u, b);
    store(triangle * 3u + 2u, c);
}
)";

auto compile(RenderingDevice& device, const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> Result
{
    return liberafx::godot_adapter::sharedCompute(device, source, name, shader, pipeline, error) ? Result::Ok : Result::NotReady;
}

auto buffer(RenderingDevice& device, std::uint64_t bytes, const PackedByteArray* data = nullptr) -> RID
{
    if (data) return device.storage_buffer_create(static_cast<std::uint32_t>(bytes), *data);
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(bytes)) != OK) return {};
    zero.fill(0);
    return device.storage_buffer_create(static_cast<std::uint32_t>(bytes), zero);
}

} // namespace

const char* const kLbGpuSurfacePublishSource = kLbPublishText;

auto setupSurfaceBuffers(RenderingDevice& device, std::uint32_t maxVertices, GpuMetaballResources& out, String& error) -> Result
{
    const auto usage = RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT;
    if (!device.texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, usage))
        return fail(error, "GPU surfaces require RGBA32Float storage and sampling", Result::UnsupportedBinary);
    out.maxVertices = maxVertices - maxVertices % 3u;
    out.rows = (out.maxVertices + metaball_shaders::kLbVerticesPerRow - 1u) / metaball_shaders::kLbVerticesPerRow;
    if (out.maxVertices == 0 || out.rows + 1u > static_cast<std::uint64_t>(device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)) ||
        imageWidth > static_cast<std::uint64_t>(device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)))
        return fail(error, "The GPU surface vertex budget exceeds this device's texture limits", Result::InsufficientWork);
    out.drawArgs = buffer(device, 4u * 4u);
    out.vertices = buffer(device, std::uint64_t{out.maxVertices} * 64u);
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
    format->set_width(imageWidth);
    format->set_height(out.rows + 1u);
    format->set_depth(1);
    format->set_array_layers(1);
    format->set_mipmaps(1);
    format->set_usage_bits(usage);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    out.output = device.texture_create(format, view);
    if (!out.drawArgs.is_valid() || !out.vertices.is_valid() || !out.output.is_valid())
        return fail(error, "Could not allocate GPU surface buffers", Result::InsufficientWork);
    // Nothing is drawn until the first step publishes: the count texel starts at zero.
    if (device.texture_clear(out.output, Color(0, 0, 0, 0), 0, 1, 0, 1) != OK)
        return fail(error, "Could not clear the GPU surface image", Result::NotReady);
    return Result::Ok;
}

auto bindSurfacePublish(RenderingDevice& device, const RID& shader, GpuMetaballResources& out) -> RID
{
    auto publish = TypedArray<RDUniform>{};
    publish.append(gpu_runtime_detail::storageUniform(0, out.vertices));
    publish.append(gpu_runtime_detail::storageUniform(1, out.drawArgs));
    publish.append(gpu_runtime_detail::imageUniform(2, out.output));
    return device.uniform_set_create(publish, shader, 0);
}

void recordSurfacePublish(RenderingDevice& device, std::int64_t list, const RID& pipeline, const RID& uniforms,
    const GpuMetaballResources& resources)
{
    auto publishPush = PackedByteArray{};
    if (publishPush.resize(publishPushBytes) != OK) return;
    publishPush.fill(0);
    const auto maxTriangles = resources.maxVertices / 3u;
    putWord(publishPush.ptrw(), maxTriangles);
    putWord(publishPush.ptrw() + 4, resources.rows);
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, uniforms, 0);
    device.compute_list_set_push_constant(list, publishPush, publishPushBytes);
    device.compute_list_dispatch(list, (maxTriangles + 63u) / 64u, 1, 1);
}

auto GpuMetaballPipelines::create(RenderingDevice& device, String& error) -> Result
{
    if (ready()) return Result::Ok;
    if (const auto made = surface.create(device, gpu_work::Module::Metaball, error); made != Result::Ok) return made;
    if (const auto made = compile(device, kLbGpuSurfacePublishSource, "GPU metaball publish", publishShader, publishPipeline, error); made != Result::Ok)
        return made;
    return Result::Ok;
}

auto setupMetaball(RenderingDevice& device, const GpuMetaballPipelines& pipelines, std::int32_t maxGridResolution,
    GpuMetaballResources& out, String& error) -> Result
{
    if (!pipelines.ready()) return fail(error, "The GPU metaball pipelines are not ready", Result::NotReady);
    const auto surface = setupSurfaceBuffers(device, liberafx::metaball::GpuVertexBudget(maxGridResolution), out, error);
    if (surface != Result::Ok) return surface;
    auto table = PackedByteArray{};
    if (table.resize(static_cast<std::int64_t>(liberafx::metaball::kLbTriTableSize * 4u)) != OK)
        return fail(error, "Could not stage the Marching Cubes table", Result::InsufficientWork);
    std::memcpy(table.ptrw(), liberafx::metaball::TriTable(), liberafx::metaball::kLbTriTableSize * 4u);
    out.triTable = buffer(device, liberafx::metaball::kLbTriTableSize * 4u, &table);
    if (!out.triTable.is_valid()) return fail(error, "Could not allocate GPU metaball buffers", Result::InsufficientWork);
    out.publishSet = bindSurfacePublish(device, pipelines.publishShader, out);
    if (!out.publishSet.is_valid()) return fail(error, "Could not bind GPU metaball buffers", Result::NotReady);
    return Result::Ok;
}

auto recordMetaball(RenderingDevice& device, const GpuMetaballPipelines& pipelines, Emitter& emitter, GpuMetaballResources& resources) -> bool
{
    if (!pipelines.ready() || !resources.publishSet.is_valid() || resources.maxVertices == 0) return false;
    auto& particles = emitter.particleResources();
    auto input = gpu_work::MetaballInput{};
    input.count = emitter.capacity;
    input.particleBase = particles.drawBase(); // #278
    input.particleLayout = emitter.particleLayout;
    input.outputStride = emitter.renderStride;
    input.positionSlot = emitter.renderSlots[0];
    input.rightSlot = emitter.renderSlots[1];
    input.upSlot = emitter.renderSlots[2];
    input.colorSlot = emitter.renderSlots[3];
    input.maxGridResolution = static_cast<std::uint32_t>(std::max(emitter.metaballMaxGridResolution, 0));
    input.maxVertices = resources.maxVertices;
    input.isoLevel = emitter.metaballIsoLevel;
    input.voxelSize = emitter.metaballVoxelSize;
    // Render Graph positions are in effect world (the Draw Matrix applied); the basis maps them to the host.
    const auto rows = anchoredRows(emitter); // relative to the sort anchor, where the node sits
    std::copy(rows.begin(), rows.end(), input.rows[0]);
    const auto module = static_cast<std::uint32_t>(gpu_work::Module::Metaball);
    resources.work.lend(module, kLbDrawArgsSlot, 4u * 4u, resources.drawArgs);
    resources.work.lend(module, kLbVerticesSlot, std::uint64_t{resources.maxVertices} * 64u, resources.vertices);
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    if (gpu_work::addMetaballs(builder, input, {0, 1, 2}).vertices == gpu_work::kLbUnbound) return true;
    const RID given[]{particles.drawParticles(), particles.renderOutputs, resources.triTable};
    auto unused = RID{};
    auto list = std::int64_t{-1};
    if (!recordGpuWork(device, pipelines.surface, builder.view(), given, 3, resources.work, gpu_work::kLbUnbound, unused, &list)) return false;
    device.compute_list_add_barrier(list);
    recordSurfacePublish(device, list, pipelines.publishPipeline, resources.publishSet, resources);
    device.compute_list_end();
    return true;
}

auto attachMetaball(Node3D& root, const Ref<ShaderMaterial>& material, GpuMetaballResources& resources) -> std::uint64_t
{
    resources.texture.instantiate();
    resources.texture->set_texture_rd_rid(resources.output);
    material->set_shader_parameter("metaball_vertices", resources.texture);
    material->set_shader_parameter("metaball_count_row", static_cast<int>(resources.rows));
    material->set_shader_parameter("metaball_chunk_vertices", static_cast<int>(metaball_shaders::kLbChunkVertices));
    material->set_shader_parameter("libera_metaball_gpu", true); // the include fetches the GPU vertices
    auto vertices = PackedVector3Array{};
    vertices.resize(metaball_shaders::kLbChunkVertices);
    for (auto vertex = 0u; vertex < metaball_shaders::kLbChunkVertices; ++vertex)
        vertices.set(vertex, Vector3(static_cast<float>(vertex), 0, 0));
    auto arrays = Array{};
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = vertices;
    auto mesh = Ref<ArrayMesh>{};
    mesh.instantiate();
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
    const auto instances = static_cast<std::int32_t>(
        (resources.maxVertices + metaball_shaders::kLbChunkVertices - 1u) / metaball_shaders::kLbChunkVertices);
    resources.multiMesh.instantiate();
    resources.multiMesh->set_transform_format(MultiMesh::TRANSFORM_3D);
    resources.multiMesh->set_mesh(mesh);
    resources.multiMesh->set_instance_count(instances);
    // Identity instance transforms: the vertex shader reads host-scene positions.
    auto identity = PackedFloat32Array{};
    identity.resize(static_cast<std::int64_t>(instances) * 12);
    auto* rows = identity.ptrw();
    for (auto instance = 0; instance < instances; ++instance)
    {
        const float values[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        std::copy(std::begin(values), std::end(values), rows + instance * 12);
    }
    resources.multiMesh->set_buffer(identity);
    // The GPU owns the surface; no readback recomputes bounds, so they cover any scene (placeSortedDraws then sets
    // the package box, or this box in the effect's units, #162).
    resources.multiMesh->set_custom_aabb(gpuDrawBounds(1.0));
    auto* node = memnew(MultiMeshInstance3D);
    node->set_name("LiberaFxGpuMetaball");
    node->set_as_top_level(true); // host scene: never the owner's transform
    node->set_multimesh(resources.multiMesh);
    node->set_material_override(material);
    if (auto* server = RenderingServer::get_singleton()) server->instance_set_ignore_culling(node->get_instance(), true);
    root.add_child(node);
    return node->get_instance_id();
}

void detachMetaball(GpuMetaballResources& resources)
{
    if (resources.texture.is_valid()) resources.texture->set_texture_rd_rid(RID{});
}

void releaseMetaball(RenderingDevice& device, GpuMetaballResources& resources)
{
    // Godot frees a uniform set with any resource it references: free only live sets.
    if (resources.publishSet.is_valid() && device.uniform_set_is_valid(resources.publishSet)) device.free_rid(resources.publishSet);
    resources.publishSet = RID{};
    resources.work.release(device);
    for (auto* resource : {&resources.triTable, &resources.drawArgs,
             &resources.vertices, &resources.output})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
    resources.maxVertices = 0;
}

} // namespace liberafx::godot_adapter::gpu_detail
