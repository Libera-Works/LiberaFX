// GPU constraint solver in Godot. See LiberaFxGodotGpuConstraints.h.
#include "LiberaFxGodotGpuConstraints.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuTopology.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <godot_cpp/variant/packed_byte_array.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

// One Constraint in a step, as Core takes it, and the buffers in the order of ConstraintBuffers.
struct Pass {
    gpu_work::ConstraintSettings settings;
    gpu_work::ConstraintStep step;
    gpu_work::ConstraintBuffers buffers{0, 1, 2, 3, 4, 5, 6, 7};

    Pass(const std::vector<GpuConstraintConfig>& constraints, std::size_t index, const GpuConstraintResources& resources, const GpuConstraintStep& from)
    {
        const auto& c = constraints[index];
        settings.iterations = c.iterations;
        settings.substeps = c.substeps;
        settings.idOffset = c.idOffset;
        settings.prevOffset = c.prevOffset;
        settings.restOffset = c.restOffset;
        settings.invMassOffset = c.invMassOffset;
        settings.linkOffset = c.linkOffset;
        settings.restScaleOffset = c.restScaleOffset;
        settings.tensionOffset = c.tensionOffset;
        settings.shapeCount = static_cast<std::uint32_t>(c.shapes.size() / 8);
        settings.compliance = c.compliance;
        settings.bendCompliance = c.bendCompliance;
        settings.damping = c.damping;
        settings.breakStretch = c.breakStretch;
        settings.collideRadius = c.collideRadius;
        settings.collideFriction = c.collideFriction;
        step.capacity = from.capacity;
        step.particleLayout = from.particleLayout;
        step.customStride = from.customStride;
        step.spawnTotal = from.spawnTotal;
        step.spawnCount = from.spawnCount;
        step.constraint = static_cast<std::uint32_t>(index);
        step.breakEvents = resources.breakEvents;
        step.deltaTime = from.deltaTime;
        if (!resources.shapes[index].is_valid()) buffers.shapes = gpu_work::kLbUnbound;
    }
};

auto madeBuilder() -> gpu_work::Builder&
{
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    return builder;
}

// topologies: points, segments and counters of each gathered one, behind the buffers of the solver.
auto record(RenderingDevice& device, std::int64_t list, const GpuWorkPrograms& programs, const gpu_work::Builder& builder, std::size_t index,
    GpuConstraintResources& resources, const std::vector<RID>& topologies = {}) -> bool
{
    if (builder.dispatches.empty()) return true;
    static thread_local auto given = std::vector<RID>{};
    given.assign({resources.particles, resources.customData, resources.positions, resources.links, resources.emptyPoints, resources.emptyWords,
        resources.events, resources.shapes[index]});
    given.insert(given.end(), topologies.begin(), topologies.end());
    auto unused = RID{};
    return recordGpuWork(device, programs, builder.view(), given.data(), static_cast<std::uint32_t>(given.size()), resources.kept, gpu_work::kLbUnbound,
        unused, nullptr, list);
}

} // namespace

auto setupConstraints(RenderingDevice& device, const GpuWorkPrograms& programs, const RID& particles,
    const RID& customData, const RID& events, std::uint32_t eventCopies, std::uint32_t capacity,
    const std::vector<GpuConstraintConfig>& constraints,
    GpuConstraintResources& out, String& error) -> Result
{
    if (!programs.ready() || !particles.is_valid() || !customData.is_valid() || !events.is_valid())
        return fail(error, "GPU constraint pipelines or particle storage are not ready", Result::NotReady);
    out.particles = particles;
    out.customData = customData;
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
    out.shapes.assign(constraints.size(), RID{});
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
    }
    return Result::Ok;
}

auto recordConstraintBegin(RenderingDevice& device, std::int64_t list, const GpuWorkPrograms& programs,
    const std::vector<GpuConstraintConfig>& constraints, GpuConstraintResources& resources, const GpuConstraintStep& step) -> bool
{
    if (constraints.empty()) return true;
    const auto pass = Pass(constraints, 0, resources, step);
    auto& builder = madeBuilder();
    gpu_work::addConstraintBegin(builder, pass.settings, pass.step, pass.buffers);
    return record(device, list, programs, builder, 0, resources);
}

auto recordConstraintSolve(RenderingDevice& device, std::int64_t list, const GpuWorkPrograms& programs,
    const std::vector<GpuConstraintConfig>& constraints, std::size_t index, GpuConstraintResources& resources,
    const GpuConstraintStep& step) -> bool
{
    const auto pass = Pass(constraints, index, resources, step);
    auto& builder = madeBuilder();
    gpu_work::addConstraintSolve(builder, pass.settings, pass.step, pass.buffers);
    return record(device, list, programs, builder, index, resources);
}

auto recordConstraintLinks(RenderingDevice& device, std::int64_t& list, const GpuWorkPrograms& programs,
    const GpuTopologyPipelines& topologyPipelines, const std::vector<GpuConstraintConfig>& constraints, std::size_t index,
    GpuConstraintResources& resources, const GpuConstraintStep& step, float time, const std::vector<GpuTopologyDraw>& draws,
    std::vector<GpuTopologyResources>& topologies) -> bool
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
    auto gathers = std::vector<gpu_work::ConstraintGather>{};
    auto buffers = std::vector<RID>{};
    for (auto draw = std::size_t{}; draw < draws.size(); ++draw)
    {
        if (!feeds(draws[draw])) continue;
        const auto& topology = topologies[draw];
        const auto first = static_cast<std::uint32_t>(8 + buffers.size());
        gathers.push_back({first, first + 1, first + 2, topology.pointCapacity, topology.pointCapacity, draws[draw].links == 2 ? 1u : 0u});
        buffers.insert(buffers.end(), {topology.points, topology.segments, topology.counters});
    }
    const auto pass = Pass(constraints, index, resources, step);
    auto& builder = madeBuilder();
    gpu_work::addConstraintLinks(builder, pass.settings, pass.step, pass.buffers, gathers.data(), static_cast<std::uint32_t>(gathers.size()));
    return record(device, list, programs, builder, index, resources, buffers);
}

void releaseConstraints(RenderingDevice& device, GpuConstraintResources& resources)
{
    resources.kept.release(device);
    for (auto* buffer : {&resources.positions, &resources.links, &resources.emptyPoints, &resources.emptyWords})
    {
        if (buffer->is_valid()) device.free_rid(*buffer);
        *buffer = RID{};
    }
    for (auto& buffer : resources.shapes)
        if (buffer.is_valid()) device.free_rid(buffer);
    resources.shapes.clear();
    resources.particles = resources.customData = resources.events = RID{}; // the emitter frees them
}

} // namespace liberafx::godot_adapter::gpu_detail
