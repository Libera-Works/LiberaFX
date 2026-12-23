// #409 (docs/design/line-interpolation.md): a GPU ribbon whose Topology Graph has an Interpolate node, as Unreal's and
// Unity's. The build writes a set of points, segments and counters of its own, and the generated kernels
// (gpu-topology-interpolate: Begin, Place, Fill, Sides) make the drawn set of it, with subdivisions points a link. The
// Render Graph, the image, the draw and Topology Points read that one: they need not know of the node.
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuTopology.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaGpuTopologyInterpolate.h"

#include <godot_cpp/classes/rd_uniform.hpp>

#include <iterator>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

// gpu-topology-interpolate push constants (std430): BuiltCapacity, PointCapacity, Pieces, Curve, Planes, ValueRows,
// FilterLength. Godot requires the exact reflected size.
constexpr auto interpolatePushBytes = 28u;

} // namespace

auto createInterpolatePipelines(RenderingDevice& device, GpuTopologyPipelines& pipelines, String& error) -> Result
{
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuTopologyInterpolateBegin, kLbGpuTopologyInterpolatePlace, kLbGpuTopologyInterpolateFill,
        kLbGpuTopologyInterpolateSides};
    const char* names[] = {"LiberaFX GPU topology Interpolate Begin", "LiberaFX GPU topology Interpolate Place",
        "LiberaFX GPU topology Interpolate Fill", "LiberaFX GPU topology Interpolate Sides"};
    for (auto index = std::size_t{}; index < pipelines.interpolateShaders.size(); ++index)
        if (!liberafx::godot_adapter::sharedCompute(device, sources[index], names[index], pipelines.interpolateShaders[index],
                pipelines.interpolatePipelines[index], error))
            return Result::NotReady;
    return Result::Ok;
}

auto setupInterpolate(RenderingDevice& device, const GpuTopologyPipelines& pipelines, GpuTopologyResources& topology,
    String& error) -> Result
{
    topology.starts = device.storage_buffer_create(topology.built.capacity * 4u);
    if (!topology.starts.is_valid()) return fail(error, "Could not allocate GPU Interpolate buffers", Result::InsufficientWork);
    for (auto kernel = std::size_t{}; kernel < topology.interpolateUniforms.size(); ++kernel)
    {
        auto bindings = TypedArray<RDUniform>{};
        for (const auto& [binding, resource] : std::initializer_list<std::pair<std::int32_t, RID>>{{0, topology.built.points},
                 {1, topology.built.segments}, {2, topology.built.counters}, {3, topology.points}, {4, topology.segments},
                 {5, topology.counters}, {6, topology.starts}})
            bindings.append(gpu_runtime_detail::storageUniform(binding, resource));
        topology.interpolateUniforms[kernel] = device.uniform_set_create(bindings, pipelines.interpolateShaders[kernel], 0);
        if (!topology.interpolateUniforms[kernel].is_valid())
            return fail(error, "Could not bind GPU Interpolate buffers", Result::NotReady);
    }
    return Result::Ok;
}

void recordInterpolate(RenderingDevice& device, std::int64_t list, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    const GpuTopologyResources& topology)
{
    auto push = PackedByteArray{};
    if (push.resize(interpolatePushBytes) != OK) return;
    const std::uint32_t words[] = {topology.built.capacity, topology.pointCapacity, draw.subdivisions, draw.curve, draw.planes(),
        draw.valueRows};
    for (auto index = 0u; index < std::size(words); ++index) putWord(push.ptrw() + index * 4u, words[index]);
    putFloat(push.ptrw() + 24u, draw.filterLength);
    for (auto kernel = std::size_t{}; kernel < pipelines.interpolatePipelines.size(); ++kernel)
    {
        device.compute_list_bind_compute_pipeline(list, pipelines.interpolatePipelines[kernel]);
        device.compute_list_bind_uniform_set(list, topology.interpolateUniforms[kernel], 0);
        device.compute_list_set_push_constant(list, push, interpolatePushBytes);
        device.compute_list_dispatch(list, kernel == 0 ? 1u : (topology.built.capacity + 63u) / 64u, 1, 1);
        device.compute_list_add_barrier(list);
    }
}

void releaseInterpolate(RenderingDevice& device, GpuTopologyResources& topology)
{
    for (auto& uniforms : topology.interpolateUniforms)
    {
        if (uniforms.is_valid() && device.uniform_set_is_valid(uniforms)) device.free_rid(uniforms);
        uniforms = RID{};
    }
    // Without Interpolate the built set is the drawn one, which releaseTopologies frees.
    if (topology.built.points != topology.points)
        for (const auto& resource : {topology.built.points, topology.built.segments, topology.built.counters, topology.starts})
            if (resource.is_valid()) device.free_rid(resource);
    topology.starts = RID{};
    topology.built = {};
}

} // namespace liberafx::godot_adapter::gpu_detail
