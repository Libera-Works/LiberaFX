// Building the batch plans of a CPU particle system (#144 stage 4): which stages get one, its chunk width, the VM that
// replays it, and one plan per phase of the owner where Current Phase chooses the branches (#151).
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbVfxProgramAccess.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace liberafx::cpu_particle_detail {
using vfx_runtime_detail::ProgramAccess;
// Start, Loop and End (the values of the Current Phase enum).
inline constexpr std::int32_t kLbPhaseCount = 3;

void System::buildBatches()
{
    buildBatch(1);
    // Births can be reordered only when both stages have no external effects.
    if (updateBatch.enabled) buildBatch(0);
    else if (nonzero(stages[0].entry)) stages[0].planFallback = CpuBatchFallback::SpawnNeedsUpdate;
}

void System::buildBatch(std::uint32_t stageIndex)
{
    auto plans = std::vector<ParticleBatchPlan>(1);
    auto& stage = stages[stageIndex];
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
    // What a stage keeps for its particles and reserves is the same in the plans of every phase.
    const auto& plan = plans[0];
    // Eligible stages have no persistent state; their only mutable inputs are the per-step bound inputs. A single VM
    // serves unbatched births and the ordered replay after a value error; with bound inputs it owns the defaults
    // they are written into, so refreshBatchInputs reads back exactly what the interpreter evaluates with.
    auto& work = stageIndex == 1 ? sharedUpdateWork : sharedSpawnWork;
    auto& defaults = stageIndex == 1 ? sharedUpdateDefaults : sharedSpawnDefaults;
    auto& handle = stageIndex == 1 ? sharedUpdateEntry : sharedSpawnEntry;
    try
    {
        work.allocate(stage.workStride, stage.program.workAlignment());
        defaults.allocate(stage.defaultStride * sizeof(double), stage.program.defaultsAlignment());
        if (stageIndex == 1)
            particleData.conditions.assign(plan.conditionNodes.size(), std::vector<std::uint8_t>(particleData.slots));
        if (stageIndex == 1)
            particleData.logical.assign(plan.gateStates, std::vector<double>(particleData.slots));
        if (stageIndex == 1)
            particleData.clocks.assign(plan.extra().clocks.size(),
                std::vector<double>(particleData.slots, ParticleStorage::kLbClockNotStarted));
        if (plan.emits != 0)
            spawnEvents.points.reserve(std::min<std::size_t>(kLbMaxEventPoints, spawnEvents.points.capacity() + kLbBatchLanes * plan.emits));
        // A block of births keeps everything both stages publish: it is recorded particle by particle.
        spawnEvents.publishLimit += kLbBatchLanes * plan.extra().publishes;
        spawnEvents.published.reserve(spawnEvents.publishLimit);
    }
    catch (const std::bad_alloc&)
    {
        return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    }
    auto reference = std::make_unique<Instance>();
    if (reference->initialize(stage.program, static_cast<double*>(work.data), stage.workStride / sizeof(double),
            static_cast<double*>(defaults.data), stage.defaultStride) != Result::Ok ||
        reference->bindSignal(stage.entry.data(), handle) != Result::Ok ||
        reference->setSignalObserver(observe, this) != Result::Ok)
        return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    (stageIndex == 1 ? sharedUpdate : sharedSpawn) = std::move(reference);
    stages[stageIndex].work.reset();
    stages[stageIndex].defaults.reset();
    stage.planFallback = CpuBatchFallback::None;
    for (auto& ready : plans) ready.enabled = true;
    planPhase[stageIndex] = 0;
    (stageIndex == 1 ? updateBatch : spawnBatch) = std::move(plans[0]);
    plans[0] = {};
    if (plans.size() > 1) phasePlans[stageIndex] = std::move(plans);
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
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        auto& plans = phasePlans[stageIndex];
        const auto phase = ownerPhase.phase;
        auto& current = planPhase[stageIndex];
        if (plans.empty() || phase == current || phase < 0 || phase >= kLbPhaseCount) continue;
        auto& plan = stageIndex == 1 ? updateBatch : spawnBatch;
        const auto enabled = plan.enabled; // false after a value error
        std::swap(plan, plans[static_cast<std::size_t>(current)]);
        std::swap(plan, plans[static_cast<std::size_t>(phase)]);
        plan.enabled = enabled;
        current = phase;
        if (stageIndex == 1)
            for (auto& lane : updateLanes) lane.planReady = false;
    }
}
} // namespace liberafx::cpu_particle_detail
