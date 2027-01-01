// Lazy particle slots (#144 stage 4): a CPU particle system allocates its columns and per-slot VMs as spawning needs
// them, up to the container's capacity, and never shrinks. A system with few particles therefore pays for a few slots
// (#384: 8, 16, 32, 64, then half again), not for the full capacity; a steady state allocates nothing. A prepared pool host reserves every slot up front
// (CpuParticleWorld::reserveAllSlots), so its playback frames do not allocate.
#include "LbCpuParticlesInternal.h"
#include "LbCpuParticleParallel.h"

#include <utility>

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
    // Growth events stay logarithmic: doubled while small, then whole kLbSlotGrowth and at least half again.
    auto target = std::size_t{kLbSlotChunk};
    if (needed <= kLbSlotGrowth)
    {
        while (target < needed) target *= 2;
    }
    else target = std::max((needed + kLbSlotGrowth - 1) / kLbSlotGrowth * kLbSlotGrowth, particleData.slots + particleData.slots / 2);
    target = std::min<std::size_t>(target, capacity);
    try
    {
        if (slotVms)
        {
            const auto chunks = (target + kLbSlotChunk - 1) / kLbSlotChunk;
            if (const auto first = slotChunks.size(); first < chunks)
            {
                const auto added = (chunks - first) * kLbSlotChunk;
                auto block = std::make_unique<SlotBlock>();
                for (auto stage = 0u; stage < 2; ++stage)
                {
                    const auto& shared = program->stages[stage];
                    if (shared.plans[0].enabled) continue;
                    block->work[stage].allocate(shared.workStride * added, shared.program.workAlignment());
                    block->defaults[stage].allocate(shared.defaultStride * sizeof(double) * added, shared.program.defaultsAlignment());
                    block->vms[stage] = std::make_unique<Instance[]>(added);
                }
                slotChunks.reserve(chunks);
                const auto& held = *block;
                for (auto slot = std::size_t{}; slot < added; slot += kLbSlotChunk)
                {
                    auto chunk = SlotChunk{};
                    for (auto stage = 0u; stage < 2; ++stage)
                    {
                        if (!held.vms[stage]) continue;
                        chunk.vms[stage] = held.vms[stage].get() + slot;
                        if (held.work[stage].data)
                            chunk.work[stage] = static_cast<std::uint8_t*>(held.work[stage].data) + slot * program->stages[stage].workStride;
                        if (held.defaults[stage].data)
                            chunk.defaults[stage] = static_cast<double*>(held.defaults[stage].data) + slot * program->stages[stage].defaultStride;
                    }
                    if (slot == 0) chunk.block = std::move(block);
                    slotChunks.push_back(std::move(chunk));
                }
            }
        }
        particleData.grow(target);
        activeIndices.resize(target);
        if (queues)
        {
            // A particle that sends each of its Signals once has room (#402), up to the authored length.
            auto signals = std::size_t{};
            for (const auto& stage : program->stages)
                signals += static_cast<std::size_t>(std::count_if(stage.io.begin(), stage.io.end(),
                    [](const Io& io) { return io.kind == 3 && nonzero(io.root); }));
            queues->reserve(std::min<std::size_t>(queueCapacity, target * signals));
        }
        // The batched Update's death lists (#151): the lane of every worker can hold all slots of the largest system
        // (this worker's here, the others' in SystemTables::prepare), so updateBatches never allocates in a steady state
        // (a prepared pool host's frames stay allocation-free).
        if (stages[1].batched)
        {
            auto& works = tables->works;
            const auto raise = [](std::atomic<std::size_t>& most, std::size_t value) {
                auto before = most.load(std::memory_order_relaxed);
                while (before < value && !most.compare_exchange_weak(before, value, std::memory_order_relaxed)) {}
            };
            raise(works.slots, target);
            if ((eventPointKinds & kLbEventEmitted) != 0)
                raise(works.points, std::min<std::size_t>(kLbMaxEventPoints, target * plan(1).emits));
            raise(works.published, publishRoom(target));
            if (const auto worker = cpu_particle_parallel::currentLanes().worker; worker < works.workers.size())
                works.reserveLane(works.workers[worker]);
        }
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
    const auto& plans = program->stages[1].plans;
    auto widest = std::uint32_t{};
    for (const auto& phase : plans) widest = std::max(widest, phase.maxWidth);
    if (!stages[1].batched || updateWidth >= widest || particles <= updateWidth) return;
    auto lanes = updateWidth;
    while (lanes < widest && lanes < particles) lanes *= 2;
    const auto before = std::exchange(updateWidthIndex, static_cast<std::uint32_t>(BatchWorks::widthIndex(lanes)));
    auto& works = tables->works;
    works.users[updateWidthIndex].fetch_add(1, std::memory_order_relaxed);
    works.users[before].fetch_sub(1, std::memory_order_relaxed);
    updateWork = nullptr;
    updateWidth = lanes;
}

void System::joinTables(std::shared_ptr<SystemTables> shared) noexcept
{
    leaveTables();
    tables = std::move(shared);
    program = tables->program.get();
    tables->works.users[updateWidthIndex].fetch_add(1, std::memory_order_relaxed);
}

void System::leaveTables() noexcept
{
    if (tables) tables->works.users[updateWidthIndex].fetch_sub(1, std::memory_order_relaxed);
    program = nullptr;
    tables.reset();
    spawnWork = updateWork = nullptr;
    vms = {};
}

auto System::makeWork(std::uint32_t stage, std::uint32_t worker) noexcept -> Result
{
    try
    {
        auto& works = tables->works;
        if (worker >= works.workers.size()) return Result::InsufficientWork; // CpuParticleWorld::prepareWorkers makes them
        auto& mine = works.workers[worker];
        // Those of every phase at once: a phase that changes in a steady effect allocates nothing.
        const auto& plans = program->stages[stage].plans;
        for (auto phase = std::size_t{}; phase < plans.size(); ++phase)
        {
            const auto& plan = plans[phase];
            auto& place = mine.phases[phase];
            // The widths of an Update up to its widest, too: which one a step uses follows from the live particles.
            const auto widths = stage == 1 ? widthIndexOf(plan) + 1 : std::size_t{1};
            for (auto index = std::size_t{}; index < widths; ++index)
                BatchWorks::work(stage == 1 ? place.update[index] : place.spawn, plan, static_cast<std::uint32_t>(kLbBatchLanes << index), stage == 1);
            if (phase == static_cast<std::size_t>(planPhase[stage]))
                (stage == 1 ? updateWork : spawnWork) = (stage == 1 ? place.update[stepWidthIndexOf(plan)] : place.spawn).get();
        }
        if (stage == 0) program->reserveSpawnEvents(mine.spawnEvents);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

auto System::makeVm(std::uint32_t stage, std::uint32_t worker) noexcept -> Result
{
    try
    {
        auto& works = tables->works;
        if (worker < works.workers.size()) vms[stage] = tables->makeVm(stage, works.workers[worker].vms[stage]);
        return vms[stage] != nullptr ? Result::Ok : Result::InsufficientWork;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

auto StageVm::start(const StageTables& stage, const ValueNotePlace& notes) noexcept -> Result
{
    auto status = instance.initialize(stage.program, static_cast<double*>(work.data), stage.workStride / sizeof(double),
        static_cast<double*>(defaults.data), stage.defaultStride);
    instance.tellsValuesTo(&notes);
    if (status == Result::Ok) status = instance.bindSignal(stage.entry.data(), entry);
    // An output Signal of a replayed particle is published by the system that runs it (System::observe).
    return status == Result::Ok ? instance.setSignalObserver(System::observe, this) : status;
}

auto StageVm::make(const StageTables& stage, const ValueNotePlace& notes) -> std::unique_ptr<StageVm>
{
    auto made = std::make_unique<StageVm>();
    made->work.allocate(stage.workStride, stage.program.workAlignment());
    made->defaults.allocate(stage.defaultStride * sizeof(double), stage.program.defaultsAlignment());
    return made->start(stage, notes) == Result::Ok ? std::move(made) : nullptr;
}

auto SystemTables::makeVm(std::uint32_t stage, std::unique_ptr<StageVm>& place) const -> StageVm*
{
    auto made = StageVm::make(program->stages[stage], notePlace);
    if (!made) return nullptr;
    place = std::move(made);
    return place.get();
}

void SystemTables::prepare(std::size_t count)
{
    const auto& stages = program->stages;
    if (!stages[1].plans[0].enabled) return;
    works.prepare(count, stages[0].plans, stages[1].plans);
    for (auto worker = std::size_t{}; worker < count; ++worker)
    {
        works.reserveLane(works.workers[worker]);
        if (stages[0].plans[0].enabled) program->reserveSpawnEvents(works.workers[worker].spawnEvents);
        for (auto stage = 0u; stage < 2; ++stage)
            if (auto& place = works.workers[worker].vms[stage]; stages[stage].plans[0].enabled && !place) (void)makeVm(stage, place);
    }
}

auto SystemTables::bytes() const noexcept -> std::uint64_t
{
    auto total = std::uint64_t{sizeof(*this) - sizeof(works)} + works.bytes();
    for (auto stage = 0u; stage < 2; ++stage)
        for (const auto& worker : works.workers)
            if (worker.vms[stage]) total += sizeof(StageVm) + program->stages[stage].workStride + program->stages[stage].defaultStride * sizeof(double);
    return total;
}

auto SystemProgram::bytes() const noexcept -> std::uint64_t
{
    auto total = std::uint64_t{sizeof(*this)} + descriptors.capacity() * sizeof(CustomNodeDescriptor) + callbacks.capacity() * sizeof(Callback) +
        constraints.capacity() + (fieldRows.capacity() * sizeof(std::uint32_t)) + rateNodes.capacity() * sizeof(Id);
    for (const auto& shared : stages)
    {
        // The parsed program: about as much as its bytecode (the bytecode itself is shared by every package).
        total += (shared.bytes ? shared.bytes->size() : 0) + shared.io.capacity() * sizeof(Io) +
            shared.bindings.capacity() * sizeof(CustomNodeBinding) + shared.plans.capacity() * sizeof(ParticleBatchPlan);
        for (const auto& plan : shared.plans)
            total += plan.initial.capacity() * sizeof(float) + plan.uniforms.capacity() * sizeof(BatchUniform) +
                plan.values.capacity() * sizeof(BatchStep) + plan.commands.capacity() * sizeof(BatchCommand) +
                plan.inputs.capacity() * 4 + plan.inputTypes.capacity() + plan.callConstants.capacity() * sizeof(float);
    }
    return total;
}

void BatchWorks::prepare(std::size_t count, const std::vector<ParticleBatchPlan>& spawn, const std::vector<ParticleBatchPlan>& update)
{
    if (workers.size() < count) workers.resize(count);
    for (auto worker = std::size_t{}; worker < workers.size(); ++worker)
    {
        auto& phases = workers[worker].phases;
        for (auto phase = std::size_t{}; phase < update.size(); ++phase)
            for (auto index = std::size_t{}; index < kLbWidths; ++index)
            {
                auto& place = phases[phase].update[index];
                if (!used(update[phase], index)) place.reset();
                else if (worker < count && !place) work(place, update[phase], static_cast<std::uint32_t>(kLbBatchLanes << index), true);
            }
        for (auto phase = std::size_t{}; phase < spawn.size() && worker < count; ++phase)
            if (spawn[phase].enabled && !phases[phase].spawn) work(phases[phase].spawn, spawn[phase], kLbBatchLanes, false);
    }
}

auto BatchWorks::bytes() const noexcept -> std::uint64_t
{
    auto total = std::uint64_t{sizeof(*this) + workers.capacity() * sizeof(Worker)};
    for (const auto& worker : workers)
    {
        for (const auto& phase : worker.phases)
        {
            if (phase.spawn) total += phase.spawn->bytes();
            for (const auto& update : phase.update)
                if (update) total += update->bytes();
        }
        total += worker.lane.deaths.capacity() * 4 +
            (worker.lane.events.points.capacity() + worker.spawnEvents.points.capacity()) * sizeof(BatchEvents::Point) +
            (worker.lane.events.published.capacity() + worker.spawnEvents.published.capacity()) * sizeof(BatchEvents::Published);
    }
    return total;
}

auto System::memoryBytes() const noexcept -> std::uint64_t
{
    auto bytes = particleData.bytes() + activeIndices.capacity() * sizeof(std::uint32_t);
    for (const auto& chunk : slotChunks)
    {
        for (auto stage = 0u; stage < 2; ++stage)
        {
            if (chunk.vms[stage]) bytes += sizeof(Instance) * kLbSlotChunk;
            if (chunk.work[stage]) bytes += program->stages[stage].workStride * kLbSlotChunk;
            if (chunk.defaults[stage]) bytes += program->stages[stage].defaultStride * sizeof(double) * kLbSlotChunk;
        }
    }
    if (tables && tables->owner == this) bytes += tables->bytes();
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
        if (system->stages[1].batched)
        {
            const auto worker = cpu_particle_parallel::currentLanes().worker;
            if (const auto bound = system->bindWork(1, worker); bound != Result::Ok) return bound;
            if (system->stages[0].batched)
                if (const auto bound = system->bindWork(0, worker); bound != Result::Ok) return bound;
        }
    }
    return Result::Ok;
}
Result CpuParticleWorld::prepareWorkers(std::uint32_t count) noexcept
{
    try
    {
        for (auto& system : impl_->systems) system->tables->prepare(count);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}
std::uint64_t CpuParticleWorld::sharedBytes() const noexcept
{
    auto bytes = std::uint64_t{};
    for (const auto& system : impl_->systems)
        if (system->tables->owner == system.get()) bytes += system->tables->bytes();
    return bytes;
}
} // namespace liberafx
