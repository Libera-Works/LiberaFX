#include "liberafx/LbCpuTopologyEvents.h"
#include <cmath>
#include <limits>

namespace liberafx::topology {

Result convertCpuTopologyEvents(NodeRef domain,
    const CpuParticleLifecycleEvent* events, std::size_t eventCount,
    SequentialEvent* output, std::size_t outputCapacity,
    std::size_t& written) noexcept
{
    written = 0;
    if (!domain.scope || !domain.generation || domain.particle ||
        (eventCount && !events) || (outputCapacity && !output))
    {
        return Result::InvalidArgument;
    }
    if (outputCapacity < eventCount)
    {
        return Result::InsufficientWork;
    }
    for (auto i = std::size_t{}; i < eventCount; ++i)
    {
        const auto& event = events[i];
        if (!event.particleId ||
            event.particleId > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)()))
        {
            return Result::InvalidHandle;
        }
        if (event.kind != CpuParticleLifecycleKind::Birth &&
            event.kind != CpuParticleLifecycleKind::Death)
        {
            return Result::InvalidArgument;
        }
        if (event.kind == CpuParticleLifecycleKind::Birth)
        {
            for (auto axis = 0u; axis < 3; ++axis)
            {
                if (!std::isfinite(event.position[axis]))
                {
                    return Result::NonFinite;
                }
            }
        }
    }
    for (auto i = std::size_t{}; i < eventCount; ++i)
    {
        const auto& event = events[i];
        auto converted = SequentialEvent{};
        converted.kind = event.kind == CpuParticleLifecycleKind::Birth
            ? SequentialEventKind::Spawn : SequentialEventKind::Death;
        converted.node.ref = domain;
        converted.node.ref.particle = event.particleId;
        if (event.kind == CpuParticleLifecycleKind::Birth)
        {
            converted.node.order = static_cast<std::int64_t>(event.particleId);
            for (auto axis = 0u; axis < 3; ++axis)
            {
                converted.node.position[axis] = event.position[axis];
            }
        }
        output[i] = converted;
    }
    written = eventCount;
    return Result::Ok;
}

}
