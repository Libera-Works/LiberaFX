// The batched Spawn stage (#144 stage 4): each block's Spawn, then its first Update, and what both plans take from
// the step's bound inputs. The plans are built in LbCpuParticleBatch.cpp.
#include "LbCpuParticlesInternal.h"

#include <algorithm>

namespace liberafx::cpu_particle_detail {
void System::refreshBatchInputs() noexcept
{
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        auto& plan = stageIndex == 1 ? updateBatch : spawnBatch;
        auto* reference = stageIndex == 1 ? sharedUpdate.get() : sharedSpawn.get();
        plan.frameFilled = 0; // also without bound inputs: the host's quality may have changed
        if (!plan.enabled || plan.uniforms.empty() || reference == nullptr) continue;
        // The same calls run() makes before every interpreted particle, once for the step.
        plan.uniformStatus = Result::Ok;
        for (const auto& io : stages[stageIndex].io)
        {
            if (io.kind != 0 || !nonzero(io.root)) continue;
            for (auto lane = 0u; lane < io.width && plan.uniformStatus == Result::Ok; ++lane)
                plan.uniformStatus = reference->setUnconnectedParameter(io.node.data(), 0, static_cast<std::uint8_t>(lane), io.sampled[lane]);
        }
        if (plan.uniformStatus != Result::Ok) continue;
        const auto* words = static_cast<const float*>((stageIndex == 1 ? sharedUpdateDefaults : sharedSpawnDefaults).data);
        for (const auto& uniform : plan.uniforms) std::fill_n(plan.column(uniform.column), plan.width, words[uniform.word]);
    }
}

auto System::spawnBatches(std::uint32_t count, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    constexpr auto lanes = ParticleBatchPlan::batchSize;
    std::array<std::uint32_t, lanes> particles{}, updating{};
    const auto slots = static_cast<std::uint32_t>(particleData.slots);
    auto cursor = std::uint32_t{};
    auto spawned = std::size_t{}, updated = std::size_t{}, spawnEnd = std::size_t{}; // recorded events of the block
    auto spawnSent = std::size_t{}, updateSent = std::size_t{}, sentEnd = std::size_t{}; // and what it published
    const auto commit = [&](std::uint32_t slot) noexcept {
        // The particle's events, its Spawn's before its first Update's, before its birth and death.
        const auto& points = spawnEvents.points;
        for (; spawned < spawnEnd && points[spawned].slot == slot; ++spawned) recordBatchEvent(points[spawned].event);
        for (; updated < points.size() && points[updated].slot == slot; ++updated) recordBatchEvent(points[updated].event);
        const auto& sent = spawnEvents.published;
        for (; spawnSent < sentEnd && sent[spawnSent].slot == slot; ++spawnSent) publishBatched(sent[spawnSent]);
        for (; updateSent < sent.size() && sent[updateSent].slot == slot; ++updateSent) publishBatched(sent[updateSent]);
        lifecycleJournal.record(CpuParticleLifecycleKind::Birth, particleData, slot);
        if (pathIndex) pathIndex->noteBirth(slot, particleData.id[slot]);
        if (particleData.life[slot] <= 0)
        {
            lifecycleJournal.record(CpuParticleLifecycleKind::Death, particleData, slot);
            recordEventPoint(kLbEventDeath, slot);
        }
        particleData.active[slot] = particleData.life[slot] > 0;
        live += particleData.active[slot] ? 1 : 0;
    };
    while (count != 0)
    {
        auto size = std::size_t{};
        const auto firstId = nextId;
        while (cursor < slots && size < lanes && size < count)
        {
            const auto slot = cursor++;
            if (particleData.active[slot]) continue;
            particleData.reset(slot, nextId++, realTime);
            particles[size++] = slot;
        }
        if (size == 0) return Result::InsufficientWork;
        spawnEvents.clear();
        auto status = evaluateBatch(spawnBatch, particles.data(), size, time, quality, nullptr, nullptr, nullptr, &spawnEvents);
        spawned = 0;
        spawnEnd = updated = spawnEvents.points.size();
        spawnSent = 0;
        sentEnd = updateSent = spawnEvents.published.size();
        if (status == Result::Ok)
        {
            auto updateCount = std::size_t{};
            for (auto p = 0u; p < size; ++p)
                if (particleData.life[particles[p]] > 0) updating[updateCount++] = particles[p];
            if (updateCount != 0) status = evaluateBatch(updateBatch, updating.data(), updateCount, time, quality,
                nullptr, nullptr, nullptr, &spawnEvents);
            if (status == Result::Ok)
            {
                stages[0].path.batchedRuns += size;
                stages[1].path.batchedRuns += updateCount;
            }
        }
        if (status != Result::Ok)
        {
            // Restore the speculative block, then replay Spawn -> Update per particle so an earlier Update failure
            // precedes a later Spawn one.
            for (auto p = 0u; p < size; ++p) particleData.reset(particles[p], 0, realTime);
            spawnEvents.clear();
            spawned = updated = spawnEnd = 0;
            spawnSent = updateSent = sentEnd = 0;
            nextId = firstId;
            spawnBatch.enabled = false;
            for (auto p = 0u; p < size; ++p)
            {
                const auto slot = particles[p];
                particleData.reset(slot, nextId++, realTime);
                status = run(slot, 0, time, quality);
                if (status == Result::Ok && particleData.life[slot] > 0) status = run(slot, 1, time, quality);
                if (status != Result::Ok) return status;
                commit(slot);
            }
        }
        else
        {
            for (auto p = 0u; p < size; ++p) commit(particles[p]);
            droppedEvents += spawnEvents.extra;
            if (spawnEvents.constraintSlot != UINT32_MAX) constraints.apply(spawnEvents.constraint);
        }
        count -= static_cast<std::uint32_t>(size);
    }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
