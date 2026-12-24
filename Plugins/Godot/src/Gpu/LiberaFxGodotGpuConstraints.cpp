// GPU constraint solver in Godot. See LiberaFxGodotGpuConstraints.h.
#include "LiberaFxGodotGpuConstraints.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuTopology.h"
#include "Shaders/LiberaGpuConstraint.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

// The gpu-constraint push constant block (std430, 32 x 4 bytes): Capacity, SpawnTotal, CustomStride, IdOffset,
// PrevOffset, RestOffset, InvMassOffset, LinkOffset, RestScaleOffset, TensionOffset, Pass, Iterations, Substeps,
// LinkClass, SegmentCapacity, PointCapacity (uint), DeltaTime, SubstepTime, Compliance, BendCompliance, Damping,
// BreakStretch, Relaxation (float), ShapeCount (uint), CollideRadius, CollideFriction (float), BreakEvents, FirstNew, Further
// (uint), three reserved words. Godot requires the size to equal the reflected block exactly.
constexpr auto constraintPushBytes = 128u;

// Gather's draw: its class and capacities (zero for every other kernel).
struct GatherDraw {
    std::uint32_t linkClass = 0, segmentCapacity = 0, pointCapacity = 0;
};

auto compile(RenderingDevice& device, const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> Result
{
    return liberafx::godot_adapter::sharedCompute(device, source, name, shader, pipeline, error) ? Result::Ok : Result::NotReady;
}

auto constants(const std::vector<GpuConstraintConfig>& constraints, std::size_t index, const GpuConstraintStep& step,
    float deltaTime, std::uint32_t pass, std::uint32_t breakEvents = 0, const GatherDraw& gather = {}) -> PackedByteArray
{
    const auto& c = constraints[index];
    auto bytes = PackedByteArray{};
    if (bytes.resize(constraintPushBytes) != OK) return bytes;
    bytes.fill(0);
    auto* data = bytes.ptrw();
    const std::uint32_t words[] = {step.capacity, step.spawnTotal, step.customStride, c.idOffset, c.prevOffset, c.restOffset,
        c.invMassOffset, c.linkOffset, c.restScaleOffset, c.tensionOffset, pass, c.iterations, c.substeps, gather.linkClass,
        gather.segmentCapacity, gather.pointCapacity};
    for (auto word = 0u; word < 16u; ++word) putWord(data + word * 4, words[word]);
    const float reals[] = {deltaTime, c.substeps ? deltaTime / static_cast<float>(c.substeps) : deltaTime, c.compliance,
        c.bendCompliance, c.damping, c.breakStretch, 1.5f}; // Relaxation = GpuConstraints.Relaxation
    for (auto lane = 0u; lane < 7u; ++lane) putFloat(data + 64 + lane * 4, reals[lane]);
    putWord(data + 92, static_cast<std::uint32_t>(c.shapes.size() / 8));
    putFloat(data + 96, c.collideRadius);
    putFloat(data + 100, c.collideFriction);
    putWord(data + 104, breakEvents);
    putWord(data + 108, step.spawnTotal - step.spawnCount + 1u); // FirstNew
    putWord(data + 112, static_cast<std::uint32_t>(index)); // Further
    return bytes;
}

void dispatch(RenderingDevice& device, std::int64_t list, const GpuConstraintPipelines& pipelines, const RID& uniforms,
    GpuConstraintPipelines::Kernel kernel, const PackedByteArray& push, std::uint32_t threads)
{
    device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[kernel]);
    device.compute_list_bind_uniform_set(list, uniforms, 0);
    device.compute_list_set_push_constant(list, push, constraintPushBytes);
    device.compute_list_dispatch(list, (std::max(threads, 1u) + 63u) / 64u, 1, 1);
    device.compute_list_add_barrier(list);
}

auto bind(RenderingDevice& device, const GpuConstraintPipelines& pipelines, GpuConstraintPipelines::Kernel kernel,
    const RID& particles, const RID& customData, const GpuConstraintResources& resources, const RID& points, const RID& segments,
    const RID& counters) -> RID
{
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(gpu_runtime_detail::storageUniform(0, particles));
    bindings.append(gpu_runtime_detail::storageUniform(1, customData));
    bindings.append(gpu_runtime_detail::storageUniform(2, resources.positions));
    bindings.append(gpu_runtime_detail::storageUniform(3, resources.links));
    bindings.append(gpu_runtime_detail::storageUniform(4, points));
    bindings.append(gpu_runtime_detail::storageUniform(5, segments));
    bindings.append(gpu_runtime_detail::storageUniform(6, counters));
    bindings.append(gpu_runtime_detail::storageUniform(7, resources.events));
    return device.uniform_set_create(bindings, pipelines.shaders[kernel], 0);
}

} // namespace

auto gpuConstraintSpawnTotal(std::uint32_t previousTotal, std::uint32_t spawnStart, std::uint32_t spawnCount,
    std::uint32_t capacity) -> std::uint32_t
{
    if (capacity == 0) return previousTotal;
    auto total = previousTotal + spawnCount;
    const auto cursor = (spawnStart % capacity + spawnCount) % capacity;
    if (total % capacity != cursor) total += (cursor + capacity - total % capacity) % capacity;
    return total;
}

auto GpuConstraintPipelines::create(RenderingDevice& device, String& error) -> Result
{
    if (ready()) return Result::Ok;
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuConstraintBegin, kLbGpuConstraintSolve, kLbGpuConstraintFinish, kLbGpuConstraintReset,
        kLbGpuConstraintGather, kLbGpuConstraintLink};
    const char* names[] = {"GPU constraint Begin", "GPU constraint Solve", "GPU constraint Finish", "GPU constraint Reset",
        "GPU constraint Gather", "GPU constraint Link"};
    for (auto index = 0u; index < Count; ++index)
    {
        const auto result = compile(device, sources[index], names[index], shaders[index], pipelines[index], error);
        if (result != Result::Ok) return result;
    }
    return Result::Ok;
}

auto setupConstraints(RenderingDevice& device, const GpuConstraintPipelines& pipelines, const RID& particles,
    const RID& customData, const RID& events, std::uint32_t eventCopies, std::uint32_t capacity,
    const std::vector<GpuConstraintConfig>& constraints,
    GpuConstraintResources& out, String& error) -> Result
{
    if (!pipelines.ready() || !particles.is_valid() || !customData.is_valid() || !events.is_valid())
        return fail(error, "GPU constraint pipelines or particle storage are not ready", Result::NotReady);
    out.events = events;
    out.breakEvents = eventCopies == gpu_point_set::kLbLinkEventCopies ? capacity * gpu_point_set::kLbEventCopies : 0u;
    const auto bytes = std::uint64_t{std::max(capacity, 1u)} * 5u * 16u;
    const auto linkBytes = (4u + 9u * std::uint64_t{std::max(capacity, 1u)}) * 4u;
    if (bytes > std::numeric_limits<std::uint32_t>::max() || linkBytes > std::numeric_limits<std::uint32_t>::max())
        return fail(error, "GPU constraint scratch exceeds the storage limit", Result::InsufficientWork);
    out.positions = device.storage_buffer_create(static_cast<std::uint32_t>(bytes));
    out.links = device.storage_buffer_create(static_cast<std::uint32_t>(linkBytes));
    out.emptyPoints = device.storage_buffer_create(16u);
    out.emptyWords = device.storage_buffer_create(8u);
    if (!out.positions.is_valid() || !out.links.is_valid() || !out.emptyPoints.is_valid() || !out.emptyWords.is_valid())
        return fail(error, "Could not allocate GPU constraint scratch", Result::InsufficientWork);
    // No links until the first step's topologies are gathered; the stand-ins read as empty.
    if (device.buffer_clear(out.links, 0, static_cast<std::uint32_t>(linkBytes)) != OK || device.buffer_clear(out.emptyPoints, 0, 16u) != OK ||
        device.buffer_clear(out.emptyWords, 0, 8u) != OK)
        return fail(error, "Could not clear GPU constraint links", Result::NotReady);
    for (auto kernel = 0u; kernel < GpuConstraintPipelines::Count; ++kernel)
    {
        out.uniforms[kernel] = bind(device, pipelines, static_cast<GpuConstraintPipelines::Kernel>(kernel), particles, customData, out,
            out.emptyPoints, out.emptyWords, out.emptyWords);
        if (!out.uniforms[kernel].is_valid()) return fail(error, "Could not bind GPU constraint buffers", Result::NotReady);
    }
    out.shapes.assign(constraints.size(), RID{});
    out.solves.assign(constraints.size(), RID{});
    for (auto index = std::size_t{}; index < constraints.size(); ++index)
    {
        const auto& shapes = constraints[index].shapes;
        if (shapes.empty()) continue;
        auto data = PackedByteArray{};
        const auto shapeBytes = static_cast<std::uint32_t>(shapes.size() * sizeof(float));
        if (data.resize(shapeBytes) != OK) return fail(error, "Could not allocate GPU constraint shapes", Result::InsufficientWork);
        std::memcpy(data.ptrw(), shapes.data(), shapeBytes);
        out.shapes[index] = device.storage_buffer_create(shapeBytes, data);
        if (!out.shapes[index].is_valid()) return fail(error, "Could not allocate GPU constraint shapes", Result::InsufficientWork);
        out.solves[index] = bind(device, pipelines, GpuConstraintPipelines::Solve, particles, customData, out, out.shapes[index],
            out.emptyWords, out.emptyWords);
        if (!out.solves[index].is_valid()) return fail(error, "Could not bind GPU constraint shapes", Result::NotReady);
    }
    return Result::Ok;
}

void recordConstraintBegin(RenderingDevice& device, std::int64_t list, const GpuConstraintPipelines& pipelines,
    const std::vector<GpuConstraintConfig>& constraints, const GpuConstraintResources& resources, const GpuConstraintStep& step)
{
    if (constraints.empty() || step.capacity == 0 || step.customStride == 0) return;
    const auto push = constants(constraints, 0, step, 0.0f, 0u);
    if (push.size() != constraintPushBytes) return;
    dispatch(device, list, pipelines, resources.uniforms[GpuConstraintPipelines::Begin], GpuConstraintPipelines::Begin, push, step.capacity);
}

void recordConstraintSolve(RenderingDevice& device, std::int64_t list, const GpuConstraintPipelines& pipelines,
    const std::vector<GpuConstraintConfig>& constraints, std::size_t index, const GpuConstraintResources& resources,
    const GpuConstraintStep& step)
{
    const auto passes = constraints[index].passes();
    if (passes == 0 || step.capacity == 0 || step.customStride == 0) return;
    const auto& solve = resources.solves[index].is_valid() ? resources.solves[index] : resources.uniforms[GpuConstraintPipelines::Solve];
    for (auto pass = 0u; pass <= passes; ++pass)
    {
        const auto push = constants(constraints, index, step, step.deltaTime, pass, resources.breakEvents);
        if (push.size() != constraintPushBytes) return;
        if (pass < passes) dispatch(device, list, pipelines, solve, GpuConstraintPipelines::Solve, push, step.capacity);
        else dispatch(device, list, pipelines, resources.uniforms[GpuConstraintPipelines::Finish], GpuConstraintPipelines::Finish, push,
            step.capacity);
    }
}

auto recordConstraintLinks(RenderingDevice& device, std::int64_t& list, const GpuConstraintPipelines& pipelines,
    const GpuTopologyPipelines& topologyPipelines, const std::vector<GpuConstraintConfig>& constraints, std::size_t index,
    GpuConstraintResources& resources, const GpuConstraintStep& step, float time, const RID& particles, const RID& customData,
    const std::vector<GpuTopologyDraw>& draws, std::vector<GpuTopologyResources>& topologies) -> bool
{
    if (step.capacity == 0 || step.customStride == 0) return true;
    if (draws.size() != topologies.size()) return false;
    const auto group = static_cast<int>(index);
    const auto feeds = [&](const GpuTopologyDraw& draw) { return draw.links != 0 && draw.constraint == index; };
    if (std::any_of(draws.begin(), draws.end(), [&](const auto& draw) { return draw.links != 0 && static_cast<int>(draw.group) == group; }))
    {
        // The builds clear and update buffers, which Godot allows only outside a compute list.
        device.compute_list_end();
        list = -1;
        if (!recordTopologies(device, topologyPipelines, step.capacity, time, GpuTopologyRenderFrame{}, draws, topologies,
                TopologyStage::All, group))
            return false;
        list = device.compute_list_begin();
        if (list < 0) return false;
    }
    resources.gathers.resize(draws.size());
    // A Gather set reads one draw's buffers; Godot frees a set with any buffer it uses, so a rebuilt topology makes a new one.
    for (auto draw = std::size_t{}; draw < draws.size(); ++draw)
    {
        if (!feeds(draws[draw])) continue;
        auto& set = resources.gathers[draw];
        if (set.is_valid() && device.uniform_set_is_valid(set)) continue;
        const auto& topology = topologies[draw];
        if (!topology.points.is_valid() || !topology.segments.is_valid() || !topology.counters.is_valid()) return false;
        set = bind(device, pipelines, GpuConstraintPipelines::Gather, particles, customData, resources, topology.points, topology.segments,
            topology.counters);
        if (!set.is_valid()) return false;
    }
    const auto reset = constants(constraints, index, step, 0.0f, 0u);
    if (reset.size() != constraintPushBytes) return false;
    dispatch(device, list, pipelines, resources.uniforms[GpuConstraintPipelines::Reset], GpuConstraintPipelines::Reset, reset, step.capacity);
    for (auto draw = std::size_t{}; draw < draws.size(); ++draw)
    {
        if (!feeds(draws[draw])) continue;
        const auto capacity = topologies[draw].pointCapacity;
        const auto push = constants(constraints, index, step, 0.0f, 0u, 0u, GatherDraw{draws[draw].links == 2 ? 1u : 0u, capacity, capacity});
        if (push.size() != constraintPushBytes) return false;
        dispatch(device, list, pipelines, resources.gathers[draw], GpuConstraintPipelines::Gather, push, capacity);
    }
    dispatch(device, list, pipelines, resources.uniforms[GpuConstraintPipelines::Link], GpuConstraintPipelines::Link, reset, step.capacity);
    return true;
}

void releaseConstraints(RenderingDevice& device, GpuConstraintResources& resources)
{
    // Godot frees a uniform set with any resource it references: free only live sets.
    const auto freeSet = [&](RID& uniforms)
    {
        if (uniforms.is_valid() && device.uniform_set_is_valid(uniforms)) device.free_rid(uniforms);
        uniforms = RID{};
    };
    for (auto& uniforms : resources.uniforms) freeSet(uniforms);
    for (auto& uniforms : resources.solves) freeSet(uniforms);
    for (auto& uniforms : resources.gathers) freeSet(uniforms);
    resources.solves.clear();
    resources.gathers.clear();
    for (auto* buffer : {&resources.positions, &resources.links, &resources.emptyPoints, &resources.emptyWords})
    {
        if (buffer->is_valid()) device.free_rid(*buffer);
        *buffer = RID{};
    }
    for (auto& buffer : resources.shapes)
        if (buffer.is_valid()) device.free_rid(buffer);
    resources.shapes.clear();
    resources.events = RID{}; // the emitter frees it
}

} // namespace liberafx::godot_adapter::gpu_detail
