#include "liberafx/LbCpuTopologyAttributes.h"
#include "liberafx/internal/LbCpuSpriteTopologyFrameInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::topology {
namespace cpu_topology_attributes_detail {

struct Span final {
    const void* pointer;
    std::size_t count;
    std::size_t size;
};

auto disjoint(const std::array<Span, 11>& spans) noexcept -> bool
{
    auto starts = std::array<std::uintptr_t, 11>{};
    auto ends = std::array<std::uintptr_t, 11>{};
    for (auto index = std::size_t{}; index < spans.size(); ++index)
    {
        const auto& span = spans[index];
        if (span.count && !span.pointer)
        {
            return false;
        }
        starts[index] = reinterpret_cast<std::uintptr_t>(span.pointer);
        if (span.count > (std::numeric_limits<std::size_t>::max)() / span.size)
        {
            return false;
        }
        const auto bytes = span.count * span.size;
        if (bytes > (std::numeric_limits<std::uintptr_t>::max)() - starts[index])
        {
            return false;
        }
        ends[index] = starts[index] + bytes;
        for (auto prior = std::size_t{}; prior < index; ++prior)
        {
            if (span.count && spans[prior].count && starts[index] < ends[prior] &&
                starts[prior] < ends[index])
            {
                return false;
            }
        }
    }
    return true;
}
}

Result evaluateCpuTopologyAlpha(const CpuTopologyChainFrame& frame,
    const CpuTopologyAlphaOperation& operation, CpuTopologyAlphaWorkspace workspace,
    CpuParticleSnapshot* output, std::size_t capacity, std::size_t& written) noexcept
{
    const auto count = frame.chain.nodeCount;
    if (count > cpuTopologyAlphaMaxParticles || frame.chain.edgeCount > cpuTopologyAlphaMaxEdges ||
        workspace.neighborCapacity > cpuTopologyAlphaMaxEdges + 1)
    {
        return Result::InsufficientWork;
    }
    if (frame.particleCount != count)
    {
        return Result::InvalidHandle;
    }
    if (capacity < count || workspace.alignmentCapacity < count || workspace.valueCapacity < count)
    {
        return Result::InsufficientWork;
    }
    const auto spans = std::array<cpu_topology_attributes_detail::Span, 11>{{
        {frame.chain.nodes, count, sizeof(Node)},
        {frame.chain.edges, frame.chain.edgeCount, sizeof(Edge)},
        {frame.particles, count, sizeof(CpuParticleSnapshot)},
        {workspace.alignment, count, sizeof(std::size_t)},
        {workspace.neighbors, workspace.neighborCapacity, sizeof(std::size_t)},
        {workspace.input, count, sizeof(double)},
        {workspace.result, count, sizeof(double)},
        {output, count, sizeof(CpuParticleSnapshot)},
        {&frame, 1, sizeof(frame)},
        {&operation, 1, sizeof(operation)},
        {&written, 1, sizeof(written)}
    }};
    if (!cpu_topology_attributes_detail::disjoint(spans))
    {
        return Result::InvalidArgument;
    }
    const auto config = operation;
    if (config.source != CpuTopologyScalarSource::ParticleAlpha ||
        config.destination != CpuTopologyScalarDestination::SpriteAlpha ||
        config.relation != 1 || config.relation != frame.relation ||
        config.budget == 0 || config.budget > cpuTopologyAlphaMaxBudget ||
        (config.self != CpuTopologySelf::Exclude && config.self != CpuTopologySelf::Include) ||
        !frame.domain.scope || !frame.domain.generation || frame.domain.particle || !frame.epoch)
    {
        return Result::InvalidArgument;
    }
    auto result = validate(frame.chain);
    if (result != Result::Ok)
    {
        return result;
    }
    for (auto index = std::size_t{}; index < count; ++index)
    {
        workspace.alignment[index] = index;
    }
    if (count)
    {
        std::sort(workspace.alignment, workspace.alignment + count,
            [&frame](auto a, auto b) { return frame.particles[a].id < frame.particles[b].id; });
    }
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& particle = frame.particles[workspace.alignment[index]];
        auto expected = frame.domain;
        expected.particle = particle.id;
        if (!particle.id || compare(expected, frame.chain.nodes[index].ref) != 0 ||
            (index && frame.particles[workspace.alignment[index - 1]].id == particle.id))
        {
            return Result::InvalidHandle;
        }
        for (auto axis = 0u; axis < 3; ++axis)
        {
            if (!std::isfinite(particle.position[axis]))
            {
                return Result::NonFinite;
            }
            if (particle.position[axis] != frame.chain.nodes[index].position[axis])
            {
                return Result::InvalidHandle;
            }
        }
        const auto alpha = particle.color[3];
        if (!std::isfinite(alpha))
        {
            return Result::NonFinite;
        }
        if (alpha < 0 || alpha > 1)
        {
            return Result::InvalidArgument;
        }
        workspace.input[index] = alpha;
    }
    auto computed = std::size_t{};
    result = propagateNeighbors(frame.chain, workspace.input, count, config.direction, true,
        config.relation, config.aggregate, config.self == CpuTopologySelf::Include, config.empty, config.budget,
        workspace.neighbors, workspace.neighborCapacity, workspace.result, count, computed);
    if (result != Result::Ok)
    {
        return result;
    }
    for (auto index = std::size_t{}; index < computed; ++index)
    {
        if (workspace.result[index] < 0 || workspace.result[index] > 1)
        {
            return Result::InvalidArgument;
        }
    }
    for (auto index = std::size_t{}; index < computed; ++index)
    {
        const auto activeIndex = workspace.alignment[index];
        output[activeIndex] = frame.particles[activeIndex];
        output[activeIndex].color[3] = workspace.result[index];
    }
    written = computed;
    return Result::Ok;
}

namespace internal {
namespace cpu_sprite_frame_detail {
struct Context final {
    const SpawnableCpuTopologyStream& stream;
    const CpuTopologyAlphaOperation& operation;
    CpuSpriteTopologyFrame& storage;
};

auto capture(void* opaque, const SpawnableHost& host, const CpuTopologyChainFrame& frame) noexcept -> Result
{
    auto& context = *static_cast<Context*>(opaque);
    auto& storage = context.storage;
    const auto& stream = context.stream;
    if (frame.domain.scope != stream.target.hostGeneration || frame.domain.generation != 1 ||
        frame.domain.instance != 0 || frame.domain.particle != 0 ||
        std::memcmp(frame.domain.owner, stream.target.scope.containerId, 16) != 0 ||
        std::memcmp(frame.domain.system, stream.systemId, 16) != 0 ||
        frame.particleCount > cpuTopologyAlphaMaxParticles)
    {
        return Result::InvalidHandle;
    }
    const auto time = host.timeSnapshot();
    if (!std::isfinite(time.realTime) || !std::isfinite(time.effectTime) ||
        time.effectTime != frame.effectTime)
    {
        return Result::InvalidHandle;
    }
    auto hostCount = std::size_t{};
    auto status = host.cpuParticleCount(stream.target.scope, stream.systemId, hostCount);
    if (status != Result::Ok)
    {
        return status;
    }
    if (hostCount != frame.particleCount || (hostCount && !frame.particles))
    {
        return Result::InvalidHandle;
    }
    auto written = std::size_t{};
    status = host.cpuParticleRead(stream.target.scope, stream.systemId, 0,
        storage.hostParticles.data(), storage.hostTimings.data(),
        storage.hostParticles.size(), written);
    if (status != Result::Ok)
    {
        return status;
    }
    if (written != frame.particleCount)
    {
        return Result::InvalidHandle;
    }
    for (auto index = std::size_t{}; index < written; ++index)
    {
        const auto& source = storage.hostParticles[index];
        const auto& captured = frame.particles[index];
        if (source.id != captured.id ||
            !std::isfinite(storage.hostTimings[index].age) ||
            !std::isfinite(storage.hostTimings[index].life))
        {
            return Result::InvalidHandle;
        }
        for (auto axis = 0u; axis < 3; ++axis)
        {
            if (!std::isfinite(source.position[axis]))
            {
                return Result::NonFinite;
            }
            if (source.position[axis] != captured.position[axis])
            {
                return Result::InvalidHandle;
            }
        }
        for (auto lane = 0u; lane < 4; ++lane)
        {
            if (!std::isfinite(source.color[lane]))
            {
                return Result::NonFinite;
            }
            if (source.color[lane] != captured.color[lane])
            {
                return Result::InvalidHandle;
            }
        }
        for (auto lane = 0u; lane < 2; ++lane)
        {
            if (!std::isfinite(source.size[lane]))
            {
                return Result::NonFinite;
            }
            if (source.size[lane] != captured.size[lane])
            {
                return Result::InvalidHandle;
            }
        }
    }
    auto workspace = CpuTopologyAlphaWorkspace{storage.alignment.data(), storage.alignment.size(),
        storage.neighbors.data(), storage.neighbors.size(), storage.input.data(), storage.result.data(),
        storage.input.size()};
    auto evaluated = std::size_t{};
    status = evaluateCpuTopologyAlpha(frame, context.operation, workspace,
        storage.evaluated.data(), storage.evaluated.size(), evaluated);
    if (status != Result::Ok)
    {
        return status;
    }
    if (evaluated != written)
    {
        return Result::InvalidHandle;
    }
    std::copy_n(storage.evaluated.begin(), written, storage.particles.begin());
    std::copy_n(storage.hostTimings.begin(), written, storage.timings.begin());
    storage.count = written;
    storage.epoch = frame.epoch;
    storage.time = time;
    return Result::Ok;
}
}

auto captureCpuSpriteTopologyFrame(CpuRibbonPlayback& playback,
    const SpawnableCpuTopologyStream& stream, const CpuTopologyAlphaOperation& operation,
    CpuSpriteTopologyFrame& storage) noexcept -> Result
{
    storage.valid = false;
    const auto zero = std::array<std::uint8_t, 16>{};
    if (stream.target.scope.kind != SpawnableScopeKind::Effect ||
        stream.target.scope.instanceId != 0 || !stream.target.hostGeneration ||
        std::memcmp(stream.target.scope.containerId, zero.data(), 16) != 0 ||
        std::memcmp(stream.systemId, zero.data(), 16) == 0)
    {
        return Result::InvalidArgument;
    }
    auto onlyStream = SpawnableCpuTopologyStream{};
    auto written = std::size_t{};
    auto required = std::size_t{};
    const auto streamsStatus = playback.copyStreams(&onlyStream, 1, written, required);
    if (streamsStatus != Result::Ok)
    {
        return streamsStatus;
    }
    if (written != 1 || required != 1 ||
        onlyStream.target.hostGeneration != stream.target.hostGeneration ||
        onlyStream.target.scope.kind != stream.target.scope.kind ||
        onlyStream.target.scope.instanceId != stream.target.scope.instanceId ||
        std::memcmp(onlyStream.target.scope.containerId, stream.target.scope.containerId, 16) != 0 ||
        std::memcmp(onlyStream.systemId, stream.systemId, 16) != 0)
    {
        return Result::InvalidHandle;
    }
    auto context = cpu_sprite_frame_detail::Context{stream, operation, storage};
    const auto status = playback.visitSharedFrame(stream, cpu_sprite_frame_detail::capture, &context);
    storage.valid = status == Result::Ok;
    return status;
}
}
}
