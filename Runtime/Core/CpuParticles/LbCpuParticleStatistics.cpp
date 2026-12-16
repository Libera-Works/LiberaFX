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
            const auto& path = system.stages[stage].path;
            auto& stageOut = found->stages[stage];
            if (stageOut.fallback == CpuBatchFallback::NotRun && path.fallback != CpuBatchFallback::NotRun)
            {
                stageOut.fallback = path.fallback;
                stageOut.node = path.node;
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
    for (const auto& pointer : impl_->systems)
    {
        const auto& system = *pointer;
        bytes += sizeof(system) + system.memoryBytes() + system.incoming.capacity() * sizeof(Inbound) +
                 (system.pending.capacity() + system.delivery.capacity()) * sizeof(Outbound) +
                 system.events.capacity() * sizeof(CpuParticleEvent) +
                 system.descriptors.capacity() * sizeof(CustomNodeDescriptor) +
                 system.callbacks.capacity() * sizeof(system.callbacks.front());
        // The stage programs: about as much as their bytecode for the parsed program (the bytecode itself is shared).
        for (const auto& stage : system.stages)
            bytes += (stage.bytes ? stage.bytes->size() : 0) + stage.bindings.capacity() * sizeof(CustomNodeBinding) +
                     stage.io.capacity() * sizeof(stage.io.front());
        for (const auto* plan : {&system.spawnBatch, &system.updateBatch})
            bytes += plan->uniforms.capacity() * sizeof(BatchUniform) + plan->values.capacity() * sizeof(BatchStep) +
                     plan->commands.capacity() * sizeof(BatchCommand) + plan->inputs.capacity() * 4 +
                     plan->inputTypes.capacity() + plan->callConstants.capacity() * sizeof(float);
        // #151 part 3: the lanes' plan copies and death lists.
        for (const auto& lane : system.updateLanes)
            bytes += sizeof(lane) + lane.plan.scratch.capacity() * sizeof(float) + lane.plan.values.capacity() * sizeof(BatchStep) +
                     lane.plan.inputs.capacity() * 4 + lane.deaths.capacity() * 4;
        for (const auto* shared : {system.sharedSpawn.get(), system.sharedUpdate.get()})
            if (shared) bytes += sizeof(*shared);
    }
    return bytes;
}
} // namespace liberafx
