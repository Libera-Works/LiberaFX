// #128 limits and costs (docs/design/limits-and-costs.md): what one CPU particle world costs and what it dropped.
#include "LbCpuParticlesInternal.h"
#include "LbCpuParticleBatchPlan.h"

namespace liberafx {
using namespace cpu_particle_detail;

auto CpuParticleWorld::fieldTruncations() const noexcept -> FieldTruncations
{
    return {impl_->fieldTruncations, impl_->particleFieldTruncations};
}
void CpuParticleWorld::collectStatistics(std::vector<SystemStatistics>& out, bool live) const
{
    for (const auto& pointer : impl_->systems)
    {
        const auto& system = *pointer;
        auto found = std::find_if(out.begin(), out.end(), [&](const SystemStatistics& item) {
            return std::equal(item.id.begin(), item.id.end(), system.id.begin());
        });
        if (found == out.end())
        {
            out.emplace_back();
            found = std::prev(out.end());
            std::copy(system.id.begin(), system.id.end(), found->id.begin());
        }
        found->droppedSpawns += system.droppedSpawns;
        found->droppedEvents += system.droppedEvents;
        found->droppedSignals += system.droppedSignals;
        if (!live) continue;
        // #144 stage 4: what the system holds now (slots grow lazily), including its VMs and batch plans.
        const auto bytes = system.memoryBytes();
        ++found->scopes;
        found->particles += system.live;
        found->capacity += system.capacity;
        found->bytes += bytes;
        // #151: the first live scope that ran the stage gives the reason; run counts add up.
        for (auto stage = 0u; stage < 2; ++stage)
        {
            const auto& path = system.stages[stage];
            const auto& shared = system.tables->stages[stage];
            auto& stageOut = found->stages[stage];
            if (stageOut.fallback == CpuBatchFallback::NotRun && path.fallback != CpuBatchFallback::NotRun)
            {
                stageOut.fallback = path.fallback;
                stageOut.node = path.fallback == shared.planFallback ? shared.planNode : cpu_particle_detail::Id{};
            }
            stageOut.batchedRuns += path.batchedRuns;
            stageOut.interpretedRuns += path.interpretedRuns;
            stageOut.lanes = std::max(stageOut.lanes, path.lanes);
        }
    }
}
std::uint64_t CpuParticleWorld::reservedBytes() const noexcept
{
    auto bytes = std::uint64_t{sizeof(*this) + sizeof(*impl_)};
    if (impl_->ownPointSets) bytes += sizeof(*impl_->ownPointSets);
    for (const auto& pointer : impl_->systems)
    {
        const auto& system = *pointer;
        bytes += sizeof(system) + system.memoryBytes() + system.boundInputs.capacity() * sizeof(system.boundInputs.front());
        if (const auto* queues = system.queues.get())
            bytes += sizeof(*queues) + queues->incoming.capacity() * sizeof(Inbound) +
                     (queues->pending.capacity() + queues->delivery.capacity()) * sizeof(Outbound) +
                     queues->events.capacity() * sizeof(CpuParticleEvent);
        if (system.emitterMotion) bytes += sizeof(*system.emitterMotion);
        if (system.fieldSpace) bytes += sizeof(*system.fieldSpace);
        if (system.constraints) bytes += sizeof(*system.constraints);
        if (system.drawRows) bytes += sizeof(*system.drawRows);
    }
    return bytes;
}
} // namespace liberafx
