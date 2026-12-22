// Lazy particle slots (#144 stage 4): a CPU particle system allocates its columns and per-slot VMs as spawning needs
// them, up to the container's capacity, and never shrinks. A host with few particles therefore pays for a few chunks,
// not for the full capacity; a steady state allocates nothing. A prepared pool host reserves every slot up front
// (CpuParticleWorld::reserveAllSlots), so its playback frames do not allocate.
#include "LbCpuParticlesInternal.h"

namespace liberafx::cpu_particle_detail {
auto System::reserveSlots(std::size_t needed) noexcept -> Result
{
    if (needed <= particleData.slots)
    {
        // The slots may have been reserved before the batch plans were built (package load).
        widenUpdateBatch(particleData.slots);
        return Result::Ok;
    }
    if (needed > capacity) return Result::InsufficientWork;
    // Whole chunks, and at least half again the current slots, so growth events stay logarithmic.
    auto target = (needed + kLbSlotChunk - 1) / kLbSlotChunk * kLbSlotChunk;
    target = std::max<std::size_t>(target, particleData.slots + particleData.slots / 2);
    target = std::min<std::size_t>(target, capacity);
    try
    {
        if (slotVms)
        {
            const auto chunks = (target + kLbSlotChunk - 1) / kLbSlotChunk;
            while (slotChunks.size() < chunks)
            {
                auto chunk = std::make_unique<SlotChunk>();
                for (auto stage = 0u; stage < 2; ++stage)
                {
                    if ((stage == 0 && sharedSpawn) || (stage == 1 && sharedUpdate)) continue;
                    chunk->work[stage].allocate(stages[stage].workStride * kLbSlotChunk, stages[stage].program.workAlignment());
                    chunk->defaults[stage].allocate(stages[stage].defaultStride * sizeof(double) * kLbSlotChunk,
                        stages[stage].program.defaultsAlignment());
                    chunk->vms[stage] = std::make_unique<Instance[]>(kLbSlotChunk);
                }
                slotChunks.push_back(std::move(chunk));
            }
        }
        particleData.grow(target);
        activeIndices.resize(target);
        // The batched Update's death lists (#151): lane 0 always exists and every lane can hold all slots, so
        // updateBatches never allocates in a steady state (a prepared pool host's frames stay allocation-free).
        if (updateLanes.empty()) updateLanes.resize(1);
        for (auto& lane : updateLanes) lane.deaths.reserve(target);
        if ((eventPointKinds & kLbEventEmitted) != 0)
            for (auto& lane : updateLanes)
                lane.events.points.reserve(std::min<std::size_t>(kLbMaxEventPoints, target * updateBatch.emits));
        if (updateBatch.extra().publishes != 0)
            for (auto& lane : updateLanes)
                lane.events.published.reserve(std::min(pending.size(), target * updateBatch.extra().publishes));
        // #270 D: the Update chunk widens with the slots, here where storage grows, not in a frame: a prepared pool
        // host (every slot reserved) runs its frames at its widest chunk without allocating.
        widenUpdateBatch(target);
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    return Result::Ok;
}

void System::widenUpdateBatch(std::size_t particles) noexcept
{
    if (!updateBatch.enabled) return;
    const auto widen = [&](ParticleBatchPlan& plan) {
        if (plan.width >= plan.maxWidth || particles <= plan.width) return;
        auto lanes = plan.width;
        while (lanes < plan.maxWidth && lanes < particles) lanes *= 2;
        plan.setWidth(lanes);
        for (auto& lane : updateLanes)
        {
            lane.planReady = false;
            if (lane.block.size() >= lanes) continue;
            lane.block.resize(lanes);
            lane.failBlock.resize(lanes);
        }
    };
    // Out of memory keeps the current width; a lane whose blocks are still narrower is resized by updateBatches.
    try
    {
        widen(updateBatch);
        for (auto& plan : phasePlans[1]) widen(plan);
    }
    catch (const std::bad_alloc&) {}
}

auto System::memoryBytes() const noexcept -> std::uint64_t
{
    auto bytes = particleData.bytes() + activeIndices.capacity() * sizeof(std::uint32_t);
    for (const auto& chunk : slotChunks)
    {
        if (!chunk) continue;
        for (auto stage = 0u; stage < 2; ++stage)
        {
            if (chunk->vms[stage]) bytes += sizeof(Instance) * kLbSlotChunk;
            if (chunk->work[stage].data) bytes += stages[stage].workStride * kLbSlotChunk;
            if (chunk->defaults[stage].data) bytes += stages[stage].defaultStride * sizeof(double) * kLbSlotChunk;
        }
    }
    if (sharedSpawnWork.data) bytes += stages[0].workStride;
    if (sharedUpdateWork.data) bytes += stages[1].workStride;
    if (sharedSpawnDefaults.data) bytes += stages[0].defaultStride * sizeof(double);
    if (sharedUpdateDefaults.data) bytes += stages[1].defaultStride * sizeof(double);
    eachPlan([&](const ParticleBatchPlan& plan) { bytes += plan.scratch.capacity() * sizeof(float); });
    return bytes;
}
} // namespace liberafx::cpu_particle_detail

namespace liberafx {
Result CpuParticleWorld::reserveAllSlots() noexcept
{
    for (auto& system : impl_->systems)
    {
        const auto result = system->reserveSlots(system->capacity);
        if (result != Result::Ok) return result;
    }
    return Result::Ok;
}
} // namespace liberafx
