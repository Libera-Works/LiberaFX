// GPU Metaball Renderer in Godot. See LiberaFxGodotGpuMetaball.h.
#include "LiberaFxGodotGpuMetaball.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "Shaders/LiberaGpuMetaball.h"
#include "liberafx/LbMetaballMesher.h"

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

// The gpu-metaball push constant block (std430): Capacity, OutputStride, pad, Slots (uvec4),
// IsoLevel, VoxelSize, MaxGridResolution, MaxVertices, Rows[3] (vec4).
constexpr auto metaballPushBytes = 96u;
constexpr auto publishPushBytes = 16u;
enum MetaballKernel : std::uint32_t { Clear, ReduceBounds, FinalizeBounds, ClearGrid, Splat, March, FinalizeDraw, Publish };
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
    auto object = Ref<RDShaderSource>{};
    object.instantiate();
    object->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, source);
    const auto spirv = liberafx::godot_adapter::cachedSpirv(device, object);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
    {
        return fail(error, String("Godot could not compile ") + name + (spirv.is_null() ? String{} :
            ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
    }
    shader = device.shader_create_from_spirv(spirv, name);
    pipeline = shader.is_valid() ? device.compute_pipeline_create(shader) : RID{};
    return pipeline.is_valid() ? Result::Ok : fail(error, String("Godot could not create ") + name, Result::NotReady);
}

auto buffer(RenderingDevice& device, std::uint64_t bytes, const PackedByteArray* data = nullptr) -> RID
{
    if (data) return device.storage_buffer_create(static_cast<std::uint32_t>(bytes), *data);
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(bytes)) != OK) return {};
    zero.fill(0);
    return device.storage_buffer_create(static_cast<std::uint32_t>(bytes), zero);
}

// The kernels' resolution clamp (GpuMetaball.lsl FinalizeBounds).
auto clampResolution(std::int32_t resolution) -> std::uint32_t
{
    return static_cast<std::uint32_t>(std::clamp(resolution, 8, 96));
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
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuMetaballClear, kLbGpuMetaballReduceBounds, kLbGpuMetaballFinalizeBounds, kLbGpuMetaballClearGrid,
        kLbGpuMetaballSplat, kLbGpuMetaballMarch, kLbGpuMetaballFinalizeDraw, kLbGpuSurfacePublishSource};
    const char* names[] = {"GPU metaball Clear", "GPU metaball ReduceBounds", "GPU metaball FinalizeBounds",
        "GPU metaball ClearGrid", "GPU metaball Splat", "GPU metaball March", "GPU metaball FinalizeDraw",
        "GPU metaball publish"};
    for (auto index = 0u; index <= publish; ++index)
    {
        const auto result = compile(device, sources[index], names[index], shaders[index], pipelines[index], error);
        if (result != Result::Ok) return result;
    }
    return Result::Ok;
}

void GpuMetaballPipelines::release(RenderingDevice& device)
{
    for (auto index = 0u; index <= publish; ++index)
    {
        if (pipelines[index].is_valid()) device.free_rid(pipelines[index]);
        if (shaders[index].is_valid()) device.free_rid(shaders[index]);
        pipelines[index] = shaders[index] = RID{};
    }
}

auto setupMetaball(RenderingDevice& device, const GpuMetaballPipelines& pipelines, const RID& particles,
    const RID& renderOutputs, std::int32_t maxGridResolution, GpuMetaballResources& out, String& error) -> Result
{
    if (!pipelines.ready() || !particles.is_valid() || !renderOutputs.is_valid())
        return fail(error, "GPU metaball pipelines or Render Graph outputs are not ready", Result::NotReady);
    const auto surface = setupSurfaceBuffers(device, liberafx::metaball::GpuVertexBudget(maxGridResolution), out, error);
    if (surface != Result::Ok) return surface;
    out.gridResolution = clampResolution(maxGridResolution);
    out.gridWords = out.gridResolution * out.gridResolution * out.gridResolution * 5u;
    auto table = PackedByteArray{};
    if (table.resize(static_cast<std::int64_t>(liberafx::metaball::kLbTriTableSize * 4u)) != OK)
        return fail(error, "Could not stage the Marching Cubes table", Result::InsufficientWork);
    std::memcpy(table.ptrw(), liberafx::metaball::TriTable(), liberafx::metaball::kLbTriTableSize * 4u);
    out.triTable = buffer(device, liberafx::metaball::kLbTriTableSize * 4u, &table);
    out.bounds = buffer(device, 16u * 4u);
    out.grid = buffer(device, std::uint64_t{out.gridWords} * 4u);
    if (!out.triTable.is_valid() || !out.bounds.is_valid() || !out.grid.is_valid())
        return fail(error, "Could not allocate GPU metaball buffers", Result::InsufficientWork);
    for (auto kernel = 0u; kernel < GpuMetaballPipelines::kernels; ++kernel)
    {
        auto bindings = TypedArray<RDUniform>{};
        for (const auto& [binding, resource] : std::initializer_list<std::pair<std::int32_t, RID>>{{0, particles},
                 {1, renderOutputs}, {2, out.triTable}, {3, out.bounds}, {4, out.grid}, {5, out.drawArgs}, {6, out.vertices}})
            bindings.append(gpu_runtime_detail::storageUniform(binding, resource));
        out.uniforms[kernel] = device.uniform_set_create(bindings, pipelines.shaders[kernel], 0);
    }
    out.uniforms[Publish] = bindSurfacePublish(device, pipelines.shaders[Publish], out);
    for (const auto& uniforms : out.uniforms)
        if (!uniforms.is_valid()) return fail(error, "Could not bind GPU metaball buffers", Result::NotReady);
    return Result::Ok;
}

auto recordMetaball(RenderingDevice& device, const GpuMetaballPipelines& pipelines, const GpuMetaballFrame& frame,
    const GpuMetaballResources& resources) -> bool
{
    if (!pipelines.ready() || !resources.uniforms[Publish].is_valid() || resources.maxVertices == 0) return false;
    auto push = PackedByteArray{};
    if (push.resize(metaballPushBytes) != OK) return false;
    push.fill(0);
    auto* bytes = push.ptrw();
    putWord(bytes, frame.capacity);
    putWord(bytes + 4, frame.outputStride);
    putWord(bytes + 8, frame.particleBase);
    for (auto slot = 0u; slot < 4u; ++slot) putWord(bytes + 16 + slot * 4, frame.slots[slot]);
    putFloat(bytes + 32, frame.isoLevel);
    putFloat(bytes + 36, frame.voxelSize);
    putWord(bytes + 40, frame.maxGridResolution);
    putWord(bytes + 44, resources.maxVertices);
    for (auto lane = 0u; lane < 12u; ++lane) putFloat(bytes + 48 + lane * 4, frame.rows[lane]);
    const auto particleGroups = std::max(1u, (frame.capacity + 63u) / 64u);
    const auto cells = (resources.gridResolution - 1u + 3u) / 4u;
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    const auto dispatch = [&](MetaballKernel kernel, std::uint32_t x, std::uint32_t y, std::uint32_t z)
    {
        device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[kernel]);
        device.compute_list_bind_uniform_set(list, resources.uniforms[kernel], 0);
        device.compute_list_set_push_constant(list, push, metaballPushBytes);
        device.compute_list_dispatch(list, x, y, z);
        device.compute_list_add_barrier(list);
    };
    dispatch(Clear, 1, 1, 1);
    dispatch(ReduceBounds, particleGroups, 1, 1);
    dispatch(FinalizeBounds, 1, 1, 1);
    // One thread per grid cell (it clears the cell's five words): 96^3 cells fit the 65535-group limit.
    dispatch(ClearGrid, (resources.gridWords / 5u + 63u) / 64u, 1, 1);
    dispatch(Splat, particleGroups, 1, 1);
    dispatch(March, cells, cells, cells);
    dispatch(FinalizeDraw, 1, 1, 1);
    recordSurfacePublish(device, list, pipelines.pipelines[Publish], resources.uniforms[Publish], resources);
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
    for (auto& uniforms : resources.uniforms)
    {
        if (uniforms.is_valid() && device.uniform_set_is_valid(uniforms)) device.free_rid(uniforms);
        uniforms = RID{};
    }
    for (auto* resource : {&resources.triTable, &resources.bounds, &resources.grid, &resources.drawArgs,
             &resources.vertices, &resources.output})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
    resources.maxVertices = 0;
}

} // namespace liberafx::godot_adapter::gpu_detail
