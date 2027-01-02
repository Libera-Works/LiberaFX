#include "LbCpuParticlesInternal.h"
#include "../Vm/LbValueNoteTexts.h"
#include "LbCpuParticleParallel.h"
#include "../Host/LbPhaseTimers.h"
#include "../Vm/LbLogicalNodes.h"
#include "../Vm/LbVfxProgramAccess.h"
#include "../Host/LbTicks.h"
#include "../Math/LbMatrixMath.h"

#include <utility>

namespace liberafx::cpu_particle_detail {
auto enqueueInline(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}
auto SystemProgram::signalOutput(const std::uint8_t nodeId[16]) const noexcept -> const Io*
{
    for (const auto& stage : stages)
        for (const auto& io : stage.io)
            if (io.kind == 3 && std::memcmp(io.node.data(), nodeId, 16) == 0) return &io;
    return nullptr;
}
auto System::collect(Instance& instance, std::uint32_t stageIndex, double time) noexcept -> Result
{
    for (const auto& io : program->stages[stageIndex].io)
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
        sendToGraph(io, values.data(), particleData.id[currentSlot()]);
    }
    return Result::Ok;
}
auto System::run(std::uint32_t slot, std::uint32_t stageIndex, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    setCurrent(slot);
    runEvents = eventPoints.size();
    ++stages[stageIndex].interpretedRuns;
    const auto& plan = this->plan(stageIndex);
    auto* shared = plan.enabled ? vms[stageIndex] : nullptr;
    auto& instance = shared ? shared->instance : slotVm(slot, stageIndex);
    const auto& stage = program->stages[stageIndex];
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
    if (result != Result::Ok)
    {
        failedStage = static_cast<std::uint8_t>(stageIndex); // #445
        failedNode = instance.failedNode(result);
        // Another instance may use this VM next.
        if (shared) (void)shared->start(program->stages[stageIndex], tables->notePlace);
    }
    return result;
}
void System::tellBirths(const Id& source, const ValueNoteText* note) const noexcept
{
    std::uint8_t node[1][16];
    std::copy(source.begin(), source.end(), node[0]);
    tellValue(tables->notePlace, node, 1, *note);
}

auto System::tick(Instance& root, double time, bool emitting, bool jumped, double wayShare, std::uint64_t hostStep, const HostQualitySnapshot& quality) noexcept -> Result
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
        failedStage = kLbFailedRate; // until the rate is good (#445)
        if (rateComponent >= width) return Result::InvalidValueType;
        failedStage = 0;
        rate = values[rateComponent];
        if (!std::isfinite(rate) || rate < 0) // #581
        {
            rate = 0;
            tellBirths(rateSource, &value_notes::kLbRate);
        }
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
    holdsAge = program->staysAt >= 0 && emitting; // #465: what stays is let go when its scope ends
    lastTime = time;
    if (queues) queues->stepStart = queues->pending.list.size();
    ownerPhase = vfx_runtime_detail::InstanceAccess::phase(root);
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
            valid = root.valueComponents(program->drawRowIds[row].data(), 0, drawRows->sources[row], values.data(), width) == Result::Ok && width == 4;
            for (auto col = 0u; valid && col < 4; ++col)
            {
                valid = std::isfinite(values[col]);
                matrix[row * 4 + col] = values[col];
            }
        }
        drawRows->matrix = valid ? matrix : world_field::kLbIdentity;
    }
    auto birthDelta = birth_spread::Delta{}; // of Spawn, when it has not the whole way
    if (emitterMotion)
    {
        auto currentMatrix = std::array<double, 16>{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        auto hasEmitter = true;
        for (auto row = 0u; row < 4; ++row)
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            if (root.valueComponents(program->emitterRowIds[row].data(), values.data(), width) != Result::Ok || width != 4)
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
                if (wayShare != 1) birthDelta = birth_spread::lastPart(prevEmitterMatrix, currentMatrix, wayShare);
                prevEmitterMatrix = currentMatrix;
            }
        }
    }
    for (const auto& stage : program->stages)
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
    // The start-of-step positions, for the first links and the velocity that a Constraint rewrites after the solve.
    if (constraints)
        if (const auto begun = constraints->begin(particleData, slots); begun != Result::Ok) return begun;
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
            const auto reason = program->stages[stageIndex].planFallback;
            return reason == CpuBatchFallback::None ? CpuBatchFallback::ValueError : reason;
        }
        return incomingCount != 0 ? CpuBatchFallback::Events : CpuBatchFallback::None;
    };
    auto updateFallback = stageFallback(1);
    if (updateFallback == CpuBatchFallback::None && !batchable(vms[1]->instance)) updateFallback = CpuBatchFallback::TimeContext;
    notePath(1, updateFallback);
    if (updateFallback == CpuBatchFallback::None)
    {
        stages[1].replayed = false;
        const auto result = updateBatches(time, quality);
        if (stages[1].replayed) notePath(1, CpuBatchFallback::ValueError);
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
        if (over(slot))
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
        if (over(slot))
        {
            recordEventPoint(kLbEventDeath, slot);
            particleData.active[slot] = false;
            --live;
        }
    }
    updatePhase.stop();
    phase_timers::Scope emissionPhase{phase_timers::Phase::Emission};
    // The particles that lived have followed the emitter by now. A Spawn that inherits the velocity must not take what the emitter went while
    // the effect rested, or in time that was dropped (#632), for the way of one step.
    if (wayShare != 1 && emitterMotion)
    {
        emitterMotion->delta = birthDelta.matrix;
        emitterMotion->deltaPosition = birthDelta.position;
    }
    auto requested = double{};
    auto plain = double{};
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
            // #581: a total that went back gives no birth, and births count on from there; half a birth waits for the rest.
            const auto given = values[emissionComponent];
            const auto total = std::isfinite(given) ? std::floor(given) : lastTotal;
            if (total < lastTotal || total != given)
                tellBirths(emissionSource, &value_notes::kLbTotal);
            requested = std::max(total - lastTotal, 0.0);
            lastTotal = total;
        }
        else
        {
            remainder += rate * stepDelta;
            requested = plain = std::floor(remainder);
            remainder -= requested;
        }
        if (!std::exchange(burstDone, true)) requested += burst;
    }
    if (rehearsal && nextId == 1) requested = std::max(requested, static_cast<double>(std::min(kLbRehearsalBirths, capacity)));
    if (birthSpread) spreadStep(root, emitting, jumped, hostStep, plain);
    if (const auto room = std::min(static_cast<double>(capacity - live), value_notes::kLbMostBirths - static_cast<double>(nextId) + 1);
        requested > room)
    {
        // #109: spawns beyond the capacity (or the last id) are dropped and counted; the effect keeps running.
        droppedSpawns += static_cast<std::uint64_t>(std::min(requested - room, value_notes::kLbMostBirths));
        requested = room;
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
        stages[0].replayed = false;
        const auto result=spawnBatches(remaining,time,quality);
        stepDelta=savedDelta;
        if (stages[0].replayed) notePath(0, CpuBatchFallback::ValueError);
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
            const auto& stage = program->stages[stageIndex];
            if (stage.plans[0].enabled) continue;
            auto& vm = slotVm(index, stageIndex);
            auto result = vm.initialize(stage.program, slotWork(stageIndex, index), stage.workStride / sizeof(double),
                slotDefaults(stageIndex, index), stage.defaultStride);
            vm.tellsValuesTo(&tables->notePlace);
            if (result == Result::Ok)
            {
                result = vm.setSignalObserver(observe, this);
            }
            if (result != Result::Ok)
            {
                return result;
            }
        }
        const auto savedDelta = std::exchange(stepDelta, 0.0);
        const auto result = bear(slot, time, quality);
        stepDelta = savedDelta;
        if (result != Result::Ok)
        {
            return result;
        }
        finishBirth(slot);
        --remaining;
    }
    spawnPhase.stop();
    phase_timers::Scope finishPhase{phase_timers::Phase::Finish};
    setCurrent(UINT32_MAX);
    // The Constraints: after every Update (and the newborns' Spawn and Update), before the step ends.
    if (constraints)
    {
        const auto solved = constraints->run(particleData, particleData.slots, vfx_runtime_detail::InstanceAccess::time(root),
            stepDelta, spawnFirstId, pointSets);
        if (solved != Result::Ok) return solved;
        recordBrokenLinks();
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
