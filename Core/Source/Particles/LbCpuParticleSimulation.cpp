#include "LbCpuParticlesInternal.h"
#include "LbCpuParticleParallel.h"
#include "../Host/LbPhaseTimers.h"
#include "../Vm/LbLogicalNodes.h"
#include "../Vm/LbVfxProgramAccess.h"
#include "../Host/LbTicks.h"
#include "../Math/LbMatrixMath.h"

namespace liberafx::cpu_particle_detail {
auto enqueueInline(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}
auto System::publish(const Io& io, const double* values, double time) noexcept -> Result
{
    auto& [incoming, pending, delivery, pendingCount, deliveryCount, events, eventHead, eventCount] = *queues;
    if (pendingCount == pending.size() || eventCount == events.size())
    {
        ++droppedEvents; // #109: a full event queue drops and counts the event.
        return Result::Ok;
    }
    auto event = CpuParticleEvent{};
    std::copy(id.begin(), id.end(), event.systemId);
    std::copy(io.node.begin(), io.node.end(), event.nodeId);
    event.particleId = particleData.id[currentSlot()];
    event.kind = io.kind == 3 ? 2u : 1u;
    event.width = io.width;
    event.time = time;
    if (values)
    {
        std::copy_n(values, io.width, event.values);
    }
    pending[pendingCount++] = {event, io.root};
    events[(eventHead + eventCount++) % events.size()] = event;
    return Result::Ok;
}
void System::publishBatched(const BatchEvents::Published& entry) noexcept
{
    setCurrent(entry.slot);
    static_cast<void>(publish(*entry.io, entry.values.data(), lastTime)); // a full queue counts the drop
}
auto System::signalOutput(const std::uint8_t nodeId[16]) const noexcept -> const Io*
{
    for (const auto& stage : tables->stages)
        for (const auto& io : stage.io)
            if (io.kind == 3 && std::memcmp(io.node.data(), nodeId, 16) == 0) return &io;
    return nullptr;
}
auto System::collect(Instance& instance, std::uint32_t stageIndex, double time) noexcept -> Result
{
    for (const auto& io : tables->stages[stageIndex].io)
    {
        if (io.kind != 1)
        {
            continue;
        }
        auto values = std::array<double, 4>{};
        auto width = std::uint8_t{};
        auto result = instance.valueComponents(io.node.data(), values.data(), width);
        if (result != Result::Ok || width != io.width)
        {
            return result == Result::Ok ? Result::InvalidBinary : result;
        }
        result = publish(io, values.data(), time);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    return Result::Ok;
}
auto System::run(std::uint32_t slot, std::uint32_t stageIndex, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    setCurrent(slot);
    ++stages[stageIndex].interpretedRuns;
    const auto& plan = this->plan(stageIndex);
    auto* shared = plan.enabled ? vms[stageIndex] : nullptr;
    auto& instance = shared ? shared->instance : slotVm(slot, stageIndex);
    const auto& stage = tables->stages[stageIndex];
    auto result = instance.setHostQuality(quality);
    vfx_runtime_detail::InstanceAccess::setOwnerPhase(instance, &ownerPhase);
    // #257: Point Set Count in an interpreted particle stage reads the scope's published counts, as the batch does.
    if (pointSets && !pointSets->counts.empty())
        instance.setPointSetCounts(pointSets->counts.data(), static_cast<std::uint32_t>(pointSets->counts.size()),
            pointSets->eventTotals.data());
    if (result == Result::Ok)
    {
        result = instance.setTimeContext(time, frameDelta, realTime, ownerRealAge, realDelta);
    }
    for (const auto& io : stage.io)
    {
        if (result != Result::Ok)
        {
            return result;
        }
        if (io.input != UINT32_MAX)
        {
            for (auto lane = 0u; lane < io.width && result == Result::Ok; ++lane)
            {
                result = instance.setUnconnectedParameter(io.node.data(), 0, static_cast<std::uint8_t>(lane), boundInputs[io.input][lane]);
            }
        }
    }
    // #151: a shared VM has no memory of its particles: their Compare nodes' last conditions come from the columns the
    // batch path keeps (a particle's Spawn runs once, from false) and go back after the update.
    const auto& conditionNodes = plan.conditionNodes;
    for (auto index = std::size_t{}; index < conditionNodes.size(); ++index)
        setComparePrevious(vfx_runtime_detail::InstanceAccess::state(instance, conditionNodes[index]),
            stageIndex == 1 && particleData.conditions[index][slot] != 0);
    // The gates' state likewise, read back after the Signals.
    for (const auto& gate : plan.gates)
        if (gate.settings.keepsState())
            setGateState(gate.settings.kind, vfx_runtime_detail::InstanceAccess::state(instance, gate.node),
                gate.state != kLbNoMask ? particleData.logical[gate.state][slot] : 0.0);
    for (auto index = std::size_t{}; index < plan.extra().clocks.size(); ++index)
        vfx_runtime_detail::InstanceAccess::setBranchClock(instance, plan.extra().clocks[index].guard,
            stageIndex == 1 ? particleData.clocks[index][slot] : ParticleStorage::kLbClockNotStarted);
    for (const auto& node : plan.extra().temporals)
    {
        const auto kept = node.state != kLbNoMask;
        auto input = std::array<double, 4>{};
        for (auto word = 0u; kept && word < node.settings.width; ++word) input[word] = particleData.logical[node.state + 1 + word][slot];
        setTemporalInput(vfx_runtime_detail::InstanceAccess::state(instance, node.node),
            kept && particleData.logical[node.state][slot] != 0, input.data());
    }
    if (result == Result::Ok)
    {
        result = instance.updateAsync(particleData.age[slot], enqueueInline, nullptr);
    }
    for (auto index = std::size_t{}; index < plan.extra().clocks.size() && stageIndex == 1; ++index)
        particleData.clocks[index][slot] = vfx_runtime_detail::InstanceAccess::branchClock(instance, plan.extra().clocks[index].guard);
    if (stageIndex == 1)
        for (auto index = std::size_t{}; index < conditionNodes.size(); ++index)
            particleData.conditions[index][slot] =
                comparePrevious(vfx_runtime_detail::InstanceAccess::state(instance, conditionNodes[index])) ? 1 : 0;
    if (result == Result::Ok)
    {
        result = instance.result();
    }
    if (result == Result::Ok)
    {
        result = instance.dispatchGeneratedSignals(10000);
    }
    for (auto index = std::size_t{}; index < incomingCount && result == Result::Ok; ++index)
    {
        if (const auto& incoming = queues->incoming; incoming[index].stage == stageIndex)
        {
            result = instance.dispatchSignal(incoming[index].node.data(), particleData.age[slot], 10000);
        }
    }
    if (result == Result::Ok && nonzero(stage.entry))
    {
        result = shared
            ? instance.dispatchSignal(shared->entry, particleData.age[slot], 10000)
            : instance.dispatchSignal(stage.entry.data(), particleData.age[slot], 10000);
    }
    for (const auto& gate : plan.gates)
        if (gate.state != kLbNoMask)
            particleData.logical[gate.state][slot] = gateState(gate.settings.kind,
                vfx_runtime_detail::InstanceAccess::state(instance, gate.node));
    for (const auto& node : plan.extra().temporals)
    {
        if (node.state == kLbNoMask) continue;
        auto input = std::array<double, 4>{};
        const auto evaluated = temporalInput(vfx_runtime_detail::InstanceAccess::state(instance, node.node), input.data());
        particleData.logical[node.state][slot] = evaluated ? 1 : 0;
        for (auto word = 0u; word < node.settings.width; ++word) particleData.logical[node.state + 1 + word][slot] = input[word];
    }
    if (result == Result::Ok)
    {
        result = collect(instance, stageIndex, time);
    }
    // Another instance may use this VM next.
    if (result != Result::Ok && shared) (void)shared->start(tables->stages[stageIndex]);
    return result;
}
auto System::tick(Instance& root, double time, bool emitting, const HostQualitySnapshot& quality) noexcept -> Result
{
    phase_timers::Scope tickPhase{phase_timers::Phase::SystemTick};
    phase_timers::Scope inputsPhase{phase_timers::Phase::Inputs};
    if (failure != Result::Ok)
    {
        return failure;
    }
    if (!std::isfinite(time) || time < 0 || time < lastTime)
    {
        return Result::InvalidArgument;
    }
    // A stopped scope (root Finish or child Life Time) never emits again;
    // its rate input is neither sampled nor validated while draining.
    if (emitting && nonzero(rateSource))
    {
        auto values = std::array<double, 4>{};
        auto width = std::uint8_t{};
        const auto result = root.valueComponents(rateSource.data(), values.data(), width);
        if (result != Result::Ok) return result;
        if (rateComponent >= width) return Result::InvalidValueType;
        const auto sampledRate = values[rateComponent];
        if (!std::isfinite(sampledRate)) return Result::NonFinite;
        if (sampledRate < 0) return Result::InvalidArgument;
        rate = sampledRate;
    }
    if (time == lastTime)
    {
        return Result::Ok;
    }
    try {
        const auto status = pointSets ? pointSets->refresh(time) : Result::Ok;
        if (status != Result::Ok) return status;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    // #144 stage 5: the step is a tick difference, so equal frames give equal steps at any effect time.
    stepDelta = lastTime < 0 ? 0 : ticks::elapsedSeconds(time, lastTime);
    lastTime = time;
    ownerPhase = vfx_runtime_detail::InstanceAccess::phase(root);
    ownerPhase.time += warmupTimeNow; // the steps of a warm-up run before the owner's time does
    selectPhasePlans();
    // #92: the Draw Matrix World Fields map this system with (identity when unconnected or unreadable).
    if (drawRows)
    {
        auto matrix = world_field::kLbIdentity;
        auto valid = true;
        for (auto row = 0u; row < 4 && valid; ++row)
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            valid = root.valueComponents(tables->drawRowIds[row].data(), values.data(), width) == Result::Ok && width == 4;
            for (auto col = 0u; valid && col < 4; ++col)
            {
                valid = std::isfinite(values[col]);
                matrix[row * 4 + col] = values[col];
            }
        }
        *drawRows = valid ? matrix : world_field::kLbIdentity;
    }
    if (emitterMotion)
    {
        auto currentMatrix = std::array<double, 16>{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        auto hasEmitter = true;
        for (auto row = 0u; row < 4; ++row)
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            if (root.valueComponents(tables->emitterRowIds[row].data(), values.data(), width) != Result::Ok || width != 4)
            {
                hasEmitter = false;
                break;
            }
            for (auto col = 0u; col < 4; ++col) currentMatrix[row * 4 + col] = values[col];
        }
        if (hasEmitter)
        {
            auto& [prevEmitterMatrix, deltaEmitterMatrix, deltaEmitterPosition, started] = *emitterMotion;
            if (!started)
            {
                prevEmitterMatrix = currentMatrix;
                deltaEmitterMatrix = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
                deltaEmitterPosition = {0, 0, 0};
                started = true;
            }
            else
            {
                auto invPrev = math::LbMatrix{};
                if (math::invertMatrix(prevEmitterMatrix, invPrev))
                {
                    for (auto r = 0u; r < 4; ++r)
                    {
                        for (auto c = 0u; c < 4; ++c)
                        {
                            auto sum = 0.0;
                            for (auto k = 0u; k < 4; ++k) sum += currentMatrix[r * 4 + k] * invPrev[k * 4 + c];
                            deltaEmitterMatrix[r * 4 + c] = sum;
                        }
                    }
                }
                else
                {
                    deltaEmitterMatrix = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
                }
                deltaEmitterPosition = {
                    currentMatrix[3] - prevEmitterMatrix[3],
                    currentMatrix[7] - prevEmitterMatrix[7],
                    currentMatrix[11] - prevEmitterMatrix[11]
                };
                prevEmitterMatrix = currentMatrix;
            }
        }
    }
    for (const auto& stage : tables->stages)
    {
        for (const auto& io : stage.io)
        {
            if (io.input == UINT32_MAX)
            {
                continue;
            }
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            auto result = root.valueComponents(io.root.data(), values.data(), width);
            if (result != Result::Ok || io.component + io.width > width)
            {
                return result == Result::Ok ? Result::InvalidBinary : result;
            }
            std::copy_n(values.data() + io.component, io.width, boundInputs[io.input].data());
        }
    }
    const auto slots = static_cast<std::uint32_t>(particleData.slots);
    if (usesReadById)
    {
        readSnapshot->capture(particleData, slots);
    }
    // Every Nearby Particles query in this step (update and spawn) reads this
    // start-of-step snapshot, matching Read Particle By ID's snapshot.
    if (usesNeighbors)
    {
        const auto captured = neighborIndex->capture(particleData, slots);
        if (captured != Result::Ok)
        {
            return captured;
        }
    }
    // Particle Path Position reads the same start-of-step birth-order path.
    if (usesPath)
    {
        const auto captured = pathIndex->capture(particleData, slots);
        if (captured != Result::Ok)
        {
            return captured;
        }
    }
    // Constraint Solver: the start-of-step positions, for the velocity it rewrites after the solve.
    if (constraints)
    {
        constraints->begin(particleData, slots);
    }
    inputsPhase.stop();
    phase_timers::Scope updatePhase{phase_timers::Phase::Update};
    // Plans contain only isolated numeric work and a linear local mutation chain. A time context or quality the
    // interpreter would reject sends the step through it, so the failure is reported in the same particle order.
    const auto batchable = [&](Instance& shared) noexcept {
        return shared.setHostQuality(quality) == Result::Ok &&
            shared.setTimeContext(time, frameDelta, realTime, 0, realDelta) == Result::Ok;
    };
    // Bound inputs (Emitter Matrix rows, named Particle Inputs) are this step's constants for every block.
    const auto worker = cpu_particle_parallel::currentLanes().worker;
    if (const auto bound = bindVm(1, worker); bound != Result::Ok) return bound;
    if (stages[1].batched)
    {
        if (const auto bound = bindWork(1, worker); bound != Result::Ok) return bound;
        refreshBatchInputs(1);
    }
    // #151: what this step's Update runs on, for the statistics.
    const auto stageFallback = [&](std::uint32_t stageIndex) {
        if (!stages[stageIndex].batched)
        {
            const auto reason = tables->stages[stageIndex].planFallback;
            return reason == CpuBatchFallback::None ? CpuBatchFallback::ValueError : reason;
        }
        return incomingCount != 0 ? CpuBatchFallback::Events : CpuBatchFallback::None;
    };
    auto updateFallback = stageFallback(1);
    if (updateFallback == CpuBatchFallback::None && !batchable(vms[1]->instance)) updateFallback = CpuBatchFallback::TimeContext;
    notePath(1, updateFallback);
    if (updateFallback == CpuBatchFallback::None)
    {
        const auto result = updateBatches(time, quality);
        if (!stages[1].batched) notePath(1, CpuBatchFallback::ValueError);
        if (result != Result::Ok) return result;
    }
    else for (auto index = 0u; index < slots; ++index)
    {
        const auto slot = index;
        if (!particleData.active[slot])
        {
            continue;
        }
        if (!customUpdateAge)
        {
            particleData.age[slot] += stepDelta;
        }
        if (particleData.age[slot] >= particleData.life[slot])
        {
            recordEventPoint(kLbEventDeath, slot);
            particleData.active[slot] = false;
            --live;
            continue;
        }
        auto result = run(slot, 1, time, quality);
        if (result != Result::Ok)
        {
            return result;
        }
        if (particleData.age[slot] >= particleData.life[slot])
        {
            recordEventPoint(kLbEventDeath, slot);
            particleData.active[slot] = false;
            --live;
        }
    }
    updatePhase.stop();
    phase_timers::Scope emissionPhase{phase_timers::Phase::Emission};
    auto requested = double{};
    if (emitting)
    {
        if (nonzero(emissionSource))
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            auto result = root.valueComponents(emissionSource.data(), values.data(), width);
            if (result != Result::Ok || emissionComponent >= width)
            {
                return result == Result::Ok ? Result::InvalidBinary : result;
            }
            auto total = values[emissionComponent];
            if (total < lastTotal || total > 4294967295.0 || std::floor(total) != total)
            {
                return Result::InvalidArgument;
            }
            requested = total - lastTotal;
            lastTotal = total;
        }
        else
        {
            remainder += rate * stepDelta;
            requested = std::floor(remainder);
            remainder -= requested;
        }
        requested += burst;
        burst = 0;
    }
    if (!std::isfinite(requested) || requested < 0 || requested > 4294967295.0 - static_cast<double>(nextId) + 1)
    {
        return Result::InsufficientWork;
    }
    if (requested > static_cast<double>(capacity - live))
    {
        // #109: spawns beyond the capacity are dropped and counted; the effect keeps running.
        droppedSpawns += static_cast<std::uint64_t>(requested - static_cast<double>(capacity - live));
        requested = static_cast<double>(capacity - live);
    }
    auto remaining = static_cast<std::uint32_t>(requested);
    spawnFirstId = nextId;
    spawnCount = remaining;
    if (remaining != 0)
    {
        if (const auto bound = bindVm(0, worker); bound != Result::Ok) return bound;
        const auto width = updateWidth;
        const auto reserved = reserveSlots(live + remaining);
        if (reserved != Result::Ok) return reserved;
        if (stages[1].batched && updateWidth != width)
        {
            // Wider columns are new ones: this step's inputs go into them too.
            if (const auto bound = bindWork(1, worker); bound != Result::Ok) return bound;
            refreshBatchInputs(1);
        }
    }
    emissionPhase.stop();
    phase_timers::Scope spawnPhase{phase_timers::Phase::Spawn};
    auto spawnFallback = stageFallback(0);
    if (spawnFallback == CpuBatchFallback::None && !stages[1].batched) spawnFallback = CpuBatchFallback::SpawnNeedsUpdate;
    if (remaining != 0 && spawnFallback == CpuBatchFallback::None && !batchable(vms[0]->instance))
        spawnFallback = CpuBatchFallback::TimeContext;
    if (remaining != 0) notePath(0, spawnFallback);
    if (spawnFallback == CpuBatchFallback::None && remaining != 0)
    {
        if (const auto bound = bindWork(0, worker); bound != Result::Ok) return bound;
        refreshBatchInputs(0);
        const auto savedDelta=stepDelta;
        stepDelta=0;
        const auto result=spawnBatches(remaining,time,quality);
        stepDelta=savedDelta;
        if (!stages[0].batched) notePath(0, CpuBatchFallback::ValueError);
        if (result!=Result::Ok) return result;
        remaining=0;
    }
    for (auto index = 0u; index < particleData.slots && remaining != 0; ++index)
    {
        const auto slot = index;
        if (particleData.active[slot])
        {
            continue;
        }
        particleData.reset(slot, nextId++);
        for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
        {
            const auto& stage = tables->stages[stageIndex];
            if (stage.plans[0].enabled) continue;
            auto& vm = slotVm(index, stageIndex);
            auto result = vm.initialize(stage.program, slotWork(stageIndex, index), stage.workStride / sizeof(double),
                slotDefaults(stageIndex, index), stage.defaultStride);
            if (result == Result::Ok)
            {
                result = vm.setSignalObserver(observe, this);
            }
            if (result != Result::Ok)
            {
                return result;
            }
        }
        auto savedDelta = stepDelta;
        stepDelta = 0;
        auto result = run(slot, 0, time, quality);
        if (result == Result::Ok && particleData.life[slot] > 0)
        {
            result = run(slot, 1, time, quality);
        }
        stepDelta = savedDelta;
        if (result != Result::Ok)
        {
            return result;
        }
        if (pathIndex) pathIndex->noteBirth(slot, particleData.id[slot]);
        if (particleData.life[slot] <= 0)
        {
            recordEventPoint(kLbEventDeath, slot);
        }
        particleData.active[slot] = particleData.life[slot] > 0;
        live += particleData.active[slot] ? 1 : 0;
        --remaining;
    }
    spawnPhase.stop();
    phase_timers::Scope finishPhase{phase_timers::Phase::Finish};
    setCurrent(UINT32_MAX);
    // Constraint Solver: after every Update (and the newborns' Spawn and Update), before the step ends.
    if (constraints && constraints->requested)
    {
        const auto solved = constraints->solve(particleData, particleData.slots, stepDelta, spawnFirstId, pointSets);
        if (solved != Result::Ok) return solved;
        if (constraints->core.recordBreaks) recordBrokenLinks();
    }
    incomingCount = 0;
    auto activeIndex = std::size_t{};
    for (auto index = 0u; index < particleData.slots; ++index)
    {
        if (particleData.active[index])
        {
            activeIndices[activeIndex++] = index;
        }
    }
    return Result::Ok;
}
}
