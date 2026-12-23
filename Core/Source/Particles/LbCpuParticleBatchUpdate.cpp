// #151 part 3 (docs/design/cpu-particle-speed.md): the batched Update stage, on one or several lanes. The slot range
// is cut into one contiguous range per lane; each lane forms blocks of 32 live particles and runs the plan's values
// and commands on its own copy of the plan's columns. A lane writes only its own particles. Deaths are recorded after
// the lanes join, in slot order (the interpreter's order), so the result is the same for any number of lanes.
#include "LbCpuParticlesInternal.h"
#include "LbCpuParticleParallel.h"

#include <algorithm>

namespace liberafx::cpu_particle_detail {
namespace update_lanes_detail {
struct LaneJob final {
    System* system = nullptr;
    double time = 0;
    const HostQualitySnapshot* quality = nullptr;
    BatchWorks* works = nullptr;
    std::uint32_t worker = 0; // of the calling thread, which runs lane 0; the others use the workers from 1
    auto lane(std::uint32_t index) const noexcept -> UpdateLane& { return works->workers[index == 0 ? worker : index].lane; }
};

inline void runLane(void* context, std::uint32_t index) noexcept
{
    auto& job = *static_cast<LaneJob*>(context);
    auto& lane = job.lane(index);
    job.system->runUpdateLane(lane, *lane.work, job.time, *job.quality);
}
} // namespace update_lanes_detail

void System::runUpdateLane(UpdateLane& lane, BatchWork& work, double time, const HostQualitySnapshot& quality) noexcept
{
    const auto lanes = std::size_t{work.width};
    auto& particles = work.block;
    auto cursor = lane.begin;
    while (cursor < lane.end)
    {
        const auto start = cursor;
        auto size = std::size_t{};
        while (cursor < lane.end && size < lanes)
        {
            const auto slot = cursor++;
            if (!particleData.active[slot]) continue;
            if (!customUpdateAge) particleData.age[slot] += stepDelta;
            if (particleData.age[slot] >= particleData.life[slot])
            {
                particleData.active[slot] = false;
                lane.deaths.push_back(slot);
            }
            else particles[size++] = slot;
        }
        if (size == 0) continue;
        auto commandsStarted = false;
        auto failedAt = std::size_t{};
        const auto status = evaluateBatch(work, particles.data(), size, time, quality, &commandsStarted, &lane.deaths, &failedAt,
            &lane.events);
        if (status == Result::Ok)
        {
            lane.batched += size;
            continue;
        }
        // A value failure leaves the block untouched (the caller replays it and the rest of the range on the
        // interpreter); a command failure is final.
        lane.status = status;
        lane.commandsStarted = commandsStarted;
        // A chunk fails from one of its 32-particle blocks: the blocks before it are done, and that block and the rest
        // of the chunk (already aged and checked for retirement) are replayed.
        lane.failStart = failedAt == 0 ? start : particles[failedAt - 1] + 1;
        lane.failEnd = cursor;
        std::copy(particles.begin() + static_cast<std::ptrdiff_t>(failedAt), particles.begin() + static_cast<std::ptrdiff_t>(size),
            work.failBlock.begin());
        lane.failSize = size - failedAt;
        return;
    }
}

void System::recordLane(UpdateLane& lane, std::uint32_t end) noexcept
{
    const auto& points = lane.events.points;
    for (;;)
    {
        const auto death = lane.nextDeath < lane.deaths.size() ? lane.deaths[lane.nextDeath] : UINT32_MAX;
        const auto event = lane.nextEvent < points.size() ? points[lane.nextEvent].slot : UINT32_MAX;
        if (std::min(death, event) >= end) break;
        if (event <= death) recordBatchEvent(points[lane.nextEvent++].event);
        else
        {
            recordDeath(death);
            ++lane.nextDeath;
        }
    }
    // What the particles published goes to its own queue. Every kept entry is before `end`: a replayed block kept none.
    for (const auto& entry : lane.events.published) publishBatched(entry);
    if (queues) publishRest(lane.events);
    if (lane.nextEvent == points.size())
    {
        droppedEvents += lane.events.extra;
        lane.events.extra = 0;
    }
}

auto System::updateBatches(double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    using namespace update_lanes_detail;
    const auto slots = static_cast<std::uint32_t>(particleData.slots);
    auto laneCount = std::uint32_t{1};
    const auto& plan = this->plan(1);
#if !defined(LIBERAFX_PHASE_TIMERS) // the phase timers are not thread-safe
    if (plan.threadSafe)
    {
        const auto& lanes = cpu_particle_parallel::currentLanes();
        const auto useful = live / std::max(1u, lanes.particlesPerLane);
        laneCount = static_cast<std::uint32_t>(std::max<std::size_t>(1, std::min<std::size_t>(lanes.count(), useful)));
    }
#endif
    // #151: an event point per Emit Event command and particle, as far as they can fit.
    const auto emitted = [&](std::size_t range) {
        return (eventPointKinds & kLbEventEmitted) == 0 ? std::size_t{}
            : std::min<std::size_t>(kLbMaxEventPoints, range * plan.emits);
    };
    // Past the length of the game's queue a lane keeps only what the graph needs (BatchEvents::publish).
    const auto publishes = plan.extra().publishes;
    const auto published = [&](std::size_t range) {
        return publishes == 0 ? std::size_t{} : std::min(queues->events.size(), range * publishes);
    };
    // #270 D: reserveSlots widens the chunk with the slots (live <= slots). Out of memory there keeps the width.
    // Lane state and death lists are reserved here: a lane may not allocate. Out of memory: one lane.
    auto& works = tables->works;
    auto job = LaneJob{this, time, &quality, &works, cpu_particle_parallel::currentLanes().worker};
    try
    {
        if (laneCount > 1) works.prepare(laneCount, tables->stages[0].plans, tables->stages[1].plans);
        for (auto index = 0u; index < laneCount; ++index)
        {
            auto& lane = job.lane(index);
            lane.begin = static_cast<std::uint32_t>(std::uint64_t{slots} * index / laneCount);
            lane.end = static_cast<std::uint32_t>(std::uint64_t{slots} * (index + 1) / laneCount);
            lane.deaths.clear();
            lane.deaths.reserve(lane.end - lane.begin);
            lane.events.clear();
            lane.events.points.reserve(emitted(lane.end - lane.begin));
            lane.events.publishLimit = published(lane.end - lane.begin);
            lane.events.published.reserve(lane.events.publishLimit);
            lane.events.newest.resize(tables->pinCount);
        }
    }
    catch (const std::bad_alloc&)
    {
        laneCount = 1;
        auto& lane = job.lane(0);
        lane.begin = 0;
        lane.end = slots;
        lane.events.clear();
        if (lane.events.points.capacity() < emitted(slots)) return Result::InsufficientWork;
        lane.events.publishLimit = published(slots);
        if (lane.events.published.capacity() < lane.events.publishLimit || lane.events.newest.size() < tables->pinCount)
            return Result::InsufficientWork;
        lane.deaths.clear();
        if (lane.deaths.capacity() < slots) return Result::InsufficientWork;
    }
    for (auto index = 0u; index < laneCount; ++index)
    {
        auto& lane = job.lane(index);
        lane.batched = 0;
        lane.status = Result::Ok;
        lane.commandsStarted = false;
        lane.failSize = 0;
        lane.nextDeath = lane.nextEvent = 0;
        lane.work = index == 0 ? updateWork : works.workers[index].phases[static_cast<std::size_t>(planPhase[1])].update[widthIndexOf(plan)].get();
        if (index == 0) continue;
        // This step's bound inputs (refreshBatchInputs wrote them into updateWork).
        lane.work->plan = &plan;
        lane.work->uniformStatus = updateWork->uniformStatus;
        lane.work->frameFilled = 0;
        for (const auto& uniform : plan.uniforms)
            std::copy_n(updateWork->column(uniform.column), updateWork->width, lane.work->column(uniform.column));
    }
    stages[1].lanes = laneCount;
    if (laneCount == 1) runLane(&job, 0);
    else cpu_particle_parallel::run(cpu_particle_parallel::currentLanes(), laneCount, runLane, &job);

    // Join: the lanes in slot order. Deaths are recorded in slot order; a value failure replays the rest of that
    // lane on the interpreter in slot order (the serial batch path did the same from the failing block).
    for (auto index = 0u; index < laneCount; ++index)
    {
        auto& lane = job.lane(index);
        stages[1].batchedRuns += lane.batched;
        std::sort(lane.deaths.begin(), lane.deaths.end());
        // The lanes and any replay below run in slot order, so the last particle's solver settings stay.
        if (lane.events.constraintSlot != UINT32_MAX) constraints->apply(lane.events.constraint);
        if (lane.status == Result::Ok)
        {
            recordLane(lane, UINT32_MAX);
            continue;
        }
        if (lane.commandsStarted)
        {
            recordLane(lane, UINT32_MAX);
            return lane.status;
        }
        stages[1].batched = false;
        // The replayed blocks emitted nothing yet, so every kept event is before them.
        recordLane(lane, lane.failStart);
        auto death = lane.deaths.begin() + static_cast<std::ptrdiff_t>(lane.nextDeath);
        // The failing block's slots: retired while it was formed, or replayed.
        auto block = std::size_t{};
        for (auto slot = lane.failStart; slot < lane.failEnd; ++slot)
        {
            if (death != lane.deaths.end() && *death == slot)
            {
                recordDeath(*death++);
                continue;
            }
            if (block == lane.failSize || lane.work->failBlock[block] != slot) continue;
            ++block;
            const auto replayed = run(slot, 1, time, quality);
            if (replayed != Result::Ok) return replayed;
            if (particleData.age[slot] >= particleData.life[slot])
            {
                particleData.active[slot] = false;
                recordDeath(slot);
            }
        }
        for (auto slot = lane.failEnd; slot < lane.end; ++slot)
        {
            if (!particleData.active[slot]) continue;
            if (!customUpdateAge) particleData.age[slot] += stepDelta;
            if (particleData.age[slot] >= particleData.life[slot])
            {
                particleData.active[slot] = false;
                recordDeath(slot);
                continue;
            }
            const auto replayed = run(slot, 1, time, quality);
            if (replayed != Result::Ok) return replayed;
            if (particleData.age[slot] >= particleData.life[slot])
            {
                particleData.active[slot] = false;
                recordDeath(slot);
            }
        }
    }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
