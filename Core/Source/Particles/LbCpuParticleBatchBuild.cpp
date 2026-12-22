// Building the batch plans of a CPU particle system (#144 stage 4): which stages get one, its chunk width, the VM that
// replays it, and one plan per phase of the owner where Current Phase chooses the branches (#151).
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbVfxProgramAccess.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace liberafx::cpu_particle_detail {
using vfx_runtime_detail::ProgramAccess;

void System::buildBatches()
{
    buildBatch(1);
    // Births can be reordered only when both stages have no external effects.
    if (plan(1).enabled) buildBatch(0);
    else if (nonzero(tables->stages[0].entry)) tables->stages[0].planFallback = CpuBatchFallback::SpawnNeedsUpdate;
}

void System::buildBatch(std::uint32_t stageIndex)
{
    auto plans = std::vector<ParticleBatchPlan>(1);
    auto& stage = tables->stages[stageIndex];
    const auto noteFallback = [&](CpuBatchFallback reason, std::uint32_t node) {
        stage.planFallback = reason;
        stage.planNode = {};
        const auto view = ProgramAccess::view(stage.program);
        if (node < view.nodeCount) std::memcpy(stage.planNode.data(), view.nodeId(node), 16);
    };
    try
    {
        auto node = UINT32_MAX;
        auto reason = decodeBatch(stageIndex, plans[0], node);
        if (reason == CpuBatchFallback::EnumSelect || reason == CpuBatchFallback::BranchGuard)
            reason = decodePhases(stageIndex, plans, node);
        if (reason != CpuBatchFallback::None) return noteFallback(reason, node);
        // #270 D: Update may run chunks wider than 32 when its blocks are independent (the condition for lanes,
        // too): up to the widest power of two whose columns fit in kLbBatchChunkBytes, no wider than the system's
        // capacity, up to kLbBatchMaxWidth. The plan starts 32 wide (a prepared host holds no more) and widens
        // with the live particles (updateBatches).
        for (auto& plan : plans)
        {
            plan.initial.shrink_to_fit();
            if (stageIndex != 1 || !plan.threadSafe) continue;
            auto lanes = static_cast<std::uint32_t>(kLbBatchLanes);
            while (lanes * 2 <= kLbBatchMaxWidth && lanes * 2 <= capacity &&
                   std::size_t{plan.columns} * lanes * 2 * sizeof(float) <= kLbBatchChunkBytes)
                lanes *= 2;
#if defined(LIBERAFX_PHASE_TIMERS) || defined(LIBERAFX_BATCH_WIDTH_KNOB)
            // #270 measure (timer builds, or a plain build defining LIBERAFX_BATCH_WIDTH_KNOB): LIBERAFX_BATCH_MAX_WIDTH
            // caps the chunk, for the width sweep. Read once per plan, never in the step.
            if (const auto* cap = std::getenv("LIBERAFX_BATCH_MAX_WIDTH"))
                while (lanes > kLbBatchLanes && lanes > static_cast<std::uint32_t>(std::strtoul(cap, nullptr, 10))) lanes /= 2;
#endif
            plan.maxWidth = lanes;
        }
    }
    catch (const std::bad_alloc&)
    {
        return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    }
    // Eligible stages have no persistent state; their only mutable inputs are the per-step bound inputs. A single VM a
    // thread (StageVm) serves unbatched births and the ordered replay after a value error; with bound inputs it owns the
    // defaults they are written into, so refreshBatchInputs reads back exactly what the interpreter evaluates with.
    // The first is made here: a stage whose VM cannot start has no plan.
    try
    {
        if (tables->makeVm(stageIndex, tables->works.workers.front().vms[stageIndex]) == nullptr)
            return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    }
    catch (const std::bad_alloc&)
    {
        return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    }
    stage.planFallback = CpuBatchFallback::None;
    for (auto& ready : plans) ready.enabled = true;
    stage.plans = std::move(plans);
}

auto System::decodePhases(std::uint32_t stageIndex, std::vector<ParticleBatchPlan>& plans, std::uint32_t& node) -> CpuBatchFallback
{
    plans.assign(kLbPhaseCount, {});
    auto emits = std::uint32_t{};
    auto publishes = std::size_t{};
    for (auto phase = std::int32_t{}; phase < kLbPhaseCount; ++phase)
    {
        auto& plan = plans[static_cast<std::size_t>(phase)];
        const auto reason = decodeBatch(stageIndex, plan, node, phase);
        if (reason != CpuBatchFallback::None) return reason;
        if (plan.conditionNodes != plans[0].conditionNodes || plan.gateStates != plans[0].gateStates ||
            plan.extra().clocks.size() != plans[0].extra().clocks.size())
            return CpuBatchFallback::BranchGuard;
        emits = std::max(emits, plan.emits);
        publishes = std::max(publishes, plan.extra().publishes);
    }
    // Event storage is reserved for the phase that needs the most, so a change of the phase allocates nothing.
    for (auto& plan : plans)
    {
        plan.emits = emits;
        if (plan.extra().publishes != publishes) plan.addExtras().publishes = publishes;
    }
    return CpuBatchFallback::None;
}

void System::selectPhasePlans() noexcept
{
    const auto phase = ownerPhase.phase;
    if (phase < 0 || phase >= kLbPhaseCount) return;
    for (auto stage = 0u; stage < 2; ++stage)
        if (tables->stages[stage].plans.size() > 1) planPhase[stage] = phase;
}
} // namespace liberafx::cpu_particle_detail
