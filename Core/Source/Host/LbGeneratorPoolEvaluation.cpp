#include "LbGeneratorPoolInternal.h"
#include "LbGraphStep.h"
#include "LbTicks.h"
#include "LbPhaseTimers.h"

namespace liberafx
{

auto GeneratorPool::configureLifecycle(
    const GeneratorLifecycle &lifecycle) noexcept -> Result
{
    auto nonzero = [](const std::uint8_t *id) noexcept
    {
        for (auto i = 0u; i < 16; ++i)
        {
            if (id[i])
            {
                return true;
            }
        }
        return false;
    };
    if ((lifecycle.hasOnStart &&
         (!nonzero(lifecycle.onStartNodeId) || !lifecycle.instructionBudget ||
          lifecycle.instructionBudget > 10000)) ||
        (lifecycle.hasLife && !nonzero(lifecycle.lifeNodeId)))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (!impl_->idle())
    {
        return Result::Busy;
    }
    auto &settings = impl_->settings.setUp();
    settings.lifecycle = lifecycle;
    settings.lifecycleConfigured = true;
    return Result::Ok;
}

auto GeneratorPool::start(GeneratorInstanceId id) noexcept -> Result
{
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!impl_->settings->lifecycleConfigured)
    {
        return Result::InvalidArgument;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (slot->expiring)
    {
        return impl_->publishDestroy(*slot);
    }
    if (slot->started)
    {
        return slot->startResult;
    }
    auto signal = SignalHandle{};
    auto life = ValueHandle{};
    auto status = Result::Ok;
    if (impl_->settings->lifecycle.hasOnStart)
    {
        status =
            slot->instance->bindSignal(impl_->settings->lifecycle.onStartNodeId, signal);
        if (status != Result::Ok)
        {
            return status;
        }
    }
    if (impl_->settings->lifecycle.hasLife)
    {
        status = slot->instance->bindValue(impl_->settings->lifecycle.lifeNodeId, life);
        if (status != Result::Ok)
        {
            return status;
        }
        if (life.componentCount != 1)
        {
            return Result::InvalidValueType;
        }
    }
    impl_->executing = true;
    slot->signalTime = 0;
    slot->signalEffectTime = slot->start;
    lock.unlock();
    auto evaluated = false;
    status = graph_step::update(*slot->instance, 0, evaluated);
    auto duration = std::array<double, 4>{};
    if (status == Result::Ok && impl_->settings->lifecycle.hasLife)
    {
        status = slot->instance->value(life, duration.data());
        if (!std::isfinite(duration[0]) || duration[0] < 0) duration[0] = 0; // #581: the host tells it (readLife)
    }
    if (status == Result::Ok)
    {
        status = slot->instance->dispatchGeneratedSignals(
            impl_->settings->lifecycle.instructionBudget
                ? impl_->settings->lifecycle.instructionBudget
                : 10000);
    }
    // Once signal traversal starts it is never replayed, even if a callback
    // fails.
    auto dispatched = status == Result::Ok;
    if (dispatched && impl_->settings->lifecycle.hasOnStart)
    {
        status = slot->instance->dispatchSignal(
            signal, 0, impl_->settings->lifecycle.instructionBudget);
    }
    lock.lock();
    impl_->executing = false;
    if (evaluated)
    {
        slot->started = true;
        slot->startResult = status;
        if (dispatched && impl_->settings->lifecycle.hasLife)
        {
            (void)Lifetime::finite(ticks::snapDuration(duration[0]), slot->lifetime);
        }
    }
    if (status != Result::Ok)
    {
        return status;
    }
    slot->sampleReady = true;
    slot->sampledAge = 0;
    auto forceScope = std::uint8_t{};
    status = slot->instance->pendingForceRequest(forceScope);
    if (status != Result::Ok || forceScope != 0)
    {
        return status;
    }
    if (impl_->settings->lifecycle.hasLife && duration[0] == 0)
    {
        slot->expired = true;
        auto due = double{};
        auto hasSignal = false;
        status = slot->instance->nextDeferredSignal(due, hasSignal);
        if (status != Result::Ok || hasSignal)
        {
            return status;
        }
        slot->expiring = true;
        return impl_->publishDestroy(*slot);
    }
    return Result::Ok;
}

auto GeneratorPool::closeSignals(GeneratorInstanceId id) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    slot->closed = true;
    return Result::Ok;
}

auto GeneratorPool::over(GeneratorInstanceId id) const noexcept -> bool
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    const auto slot = impl_->find(id);
    return slot && slot->expiring;
}

auto GeneratorPool::endNow(GeneratorInstanceId id, std::uint64_t &seed) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->started || slot->expiring)
    {
        return Result::NotReady;
    }
    slot->expired = slot->expiring = slot->destroyPublished = slot->destroyDelivered = true;
    seed = slot->seed;
    return Result::Ok;
}

auto GeneratorPool::finalize(GeneratorInstanceId id) noexcept -> Result
{
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->expiring || !slot->destroyDelivered)
    {
        return Result::NotReady;
    }
    if (!impl_->roomForEvent())
    {
        return Result::QueueRejected;
    }
    impl_->emit(GeneratorEventKind::Stop, *slot);
    impl_->untrack(*slot);
    slot->expiring = false;
    --impl_->active;
    impl_->executing = true;
    impl_->rejectEnqueues = true;
    lock.unlock();
    slot->instance.reset();
    lock.lock();
    impl_->rejectEnqueues = false;
    impl_->executing = false;
    return Result::Ok;
}

auto GeneratorPool::pendingForceRequest(GeneratorInstanceId id,
                                        std::uint8_t &scope) const noexcept
    -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    return slot->instance->pendingForceRequest(scope);
}

auto GeneratorPool::nextForceRequest(GeneratorInstanceId after, GeneratorInstanceId &id,
                                     std::uint8_t &scope) const noexcept -> Result
{
    id = 0;
    scope = 0;
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (impl_->forcePending.load(std::memory_order_relaxed) == 0)
    {
        return Result::Ok; // no instance asked to end (every frame without a Destroy)
    }
    auto at = std::upper_bound(impl_->live.begin(), impl_->live.end(), after,
        [](GeneratorInstanceId key, const auto &item) { return key < item.first; });
    for (; at != impl_->live.end(); ++at)
    {
        auto pending = std::uint8_t{};
        if (const auto result = at->second->instance->pendingForceRequest(pending); result != Result::Ok)
        {
            return result;
        }
        if (pending != 0)
        {
            id = at->first;
            scope = pending;
            return Result::Ok;
        }
    }
    return Result::Ok;
}

auto GeneratorPool::setLive(GeneratorInstanceId id,
                            const GeneratorCapture *values,
                            std::size_t count) noexcept -> Result
{
    if (count > 256 || (count && !values))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (slot->expiring)
    {
        return Result::Busy;
    }
    const auto same = [](const GeneratorCapture &a, const GeneratorCapture &b) {
        return a.inputSlot == b.inputSlot && a.component == b.component &&
               std::memcmp(a.nodeId, b.nodeId, sizeof(a.nodeId)) == 0 &&
               std::memcmp(&a.value, &b.value, sizeof(a.value)) == 0;
    };
    if (count && slot->liveApplied.size() == count &&
        std::equal(values, values + count, slot->liveApplied.begin(), same))
    {
        return Result::Ok; // #257: unchanged since the last frame (an owner that did not move)
    }
    auto result = generator_pool_detail::applyParameters(*slot->instance, values, count);
    if (result != Result::Ok)
    {
        return result;
    }
    try
    {
        slot->liveApplied.assign(values, values + count);
    }
    catch (...)
    {
        slot->liveApplied.clear(); // applied, only not remembered: the next frame applies again
    }
    return Result::Ok;
}

auto GeneratorPool::setCaptured(GeneratorInstanceId id,
                                const GeneratorCapture *values,
                                std::size_t count) noexcept -> Result
{
    if (count > 256 || (count && !values))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (slot->started || slot->sampleReady || slot->expiring)
    {
        return Result::Busy;
    }
    auto result = generator_pool_detail::applyParameters(*slot->instance, values, count);
    if (result != Result::Ok)
    {
        return result;
    }
    return Result::Ok;
}

auto GeneratorPool::setSignalOutputs(const std::uint8_t *nodeIds,
                                     std::size_t count) noexcept -> Result
{
    if (count && !nodeIds)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (count > impl_->program.nodeCount())
    {
        return Result::InvalidArgument;
    }
    if (!impl_->idle())
    {
        return Result::Busy;
    }
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto id = nodeIds + index * 16;
        for (auto previous = std::size_t{}; previous < index; ++previous)
        {
            if (std::memcmp(nodeIds + previous * 16, id, 16) == 0)
            {
                return Result::InvalidArgument;
            }
        }
    }
    auto &outputs = impl_->settings.setUp().signalOutputs;
    outputs.resize(count); // within the room it has from the start
    for (auto index = std::size_t{}; index < count; ++index)
    {
        std::memcpy(outputs[index].data(), nodeIds + index * 16, 16);
    }
    return Result::Ok;
}

auto GeneratorPool::dispatchSignal(const std::uint8_t nodeId[16], double time,
                                   std::size_t instructionBudget) noexcept
    -> Result
{
    if (!nodeId || !std::isfinite(time) || !instructionBudget ||
        instructionBudget > 10000)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    impl_->executing = true;
    auto result = Result::Ok;
    for (auto &slot : impl_->slots)
    {
        if (!slot->id || !slot->started || !slot->sampleReady ||
            slot->expiring || time < slot->start)
        {
            continue;
        }
        slot->signalTime = ticks::elapsedSeconds(time, slot->start);
        slot->signalEffectTime = time;
        lock.unlock();
        auto current = slot->instance->dispatchSignal(nodeId, slot->signalTime,
                                                      instructionBudget);
        lock.lock();
        if (result == Result::Ok)
        {
            result = current;
        }
    }
    impl_->executing = false;
    return result;
}

auto GeneratorPool::dispatchSignal(GeneratorInstanceId id,
                                   const std::uint8_t nodeId[16], double time,
                                   std::size_t instructionBudget) noexcept
    -> Result
{
    if (!nodeId || !std::isfinite(time) || !instructionBudget ||
        instructionBudget > 10000)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->started || !slot->sampleReady || slot->expiring)
    {
        return Result::NotReady;
    }
    if (slot->startResult != Result::Ok)
    {
        return slot->startResult;
    }
    if (time != ticks::add(slot->start, slot->sampledAge))
    {
        return Result::InvalidArgument;
    }
    slot->signalTime = slot->sampledAge;
    slot->signalEffectTime = time;
    impl_->executing = true;
    lock.unlock();
    auto result = slot->instance->dispatchSignal(nodeId, slot->signalTime,
                                                 instructionBudget);
    lock.lock();
    impl_->executing = false;
    return result;
}

auto GeneratorPool::dispatchSignalOwned(const std::uint8_t nodeId[16], double time,
                                       std::size_t instructionBudget,
                                       std::uint64_t ownerTag,
                                       const GeneratorSignalEntry &entry) noexcept -> Result
{
    if (!nodeId || !std::isfinite(time) || !instructionBudget ||
        instructionBudget > 10000)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    impl_->executing = true;
    auto result = Result::Ok;
    for (auto& slot : impl_->slots)
    {
        if (!slot->id || slot->ownerTag != ownerTag || !slot->started ||
            !slot->sampleReady || slot->expiring || slot->closed || time < slot->start)
        {
            continue;
        }
        slot->signalTime = ticks::elapsedSeconds(time, slot->start);
        slot->signalEffectTime = time;
        lock.unlock();
        auto current = entry.enter ? entry.enter(entry.context, slot->id) : Result::Ok;
        if (current == Result::Ok && entry.liveCount)
        {
            current = generator_pool_detail::applyNow(*slot, entry.live, entry.liveCount);
        }
        if (current == Result::Ok)
        {
            current = slot->instance->dispatchSignal(nodeId, slot->signalTime, instructionBudget);
        }
        lock.lock();
        if (result == Result::Ok)
        {
            result = current;
        }
    }
    impl_->executing = false;
    return result;
}

auto GeneratorPool::setInstanceSeed(GeneratorInstanceId id, std::uint32_t seed, std::uint32_t trulyRandom) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (slot == nullptr)
    {
        return Result::InvalidHandle;
    }
    slot->instance->setInstanceSeed(seed, trulyRandom);
    return Result::Ok;
}

auto GeneratorPool::setHostQuality(GeneratorInstanceId id,
                                   const HostQualitySnapshot &snapshot) noexcept
    -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (slot == nullptr)
    {
        return Result::InvalidHandle;
    }
    return slot->instance->setHostQuality(snapshot);
}

auto GeneratorPool::setTimeContext(GeneratorInstanceId id, double effectTime,
                                   double frameDelta) noexcept -> Result
{
    return setTimeContext(id, effectTime, frameDelta, effectTime, effectTime, frameDelta);
}
auto GeneratorPool::setTimeContext(GeneratorInstanceId id, double effectTime,
    double frameDelta, double realEffectTime, double realInstanceAge, double realFrameDelta) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (slot->expiring)
    {
        return Result::NotReady;
    }
    return slot->instance->setTimeContext(effectTime, frameDelta, realEffectTime, realInstanceAge, realFrameDelta);
}

auto GeneratorPool::withInstance(GeneratorInstanceId id,
                                 GeneratorInstanceAccess access,
                                 void *context) noexcept -> Result
{
    if (!access)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->instance)
    {
        return Result::NotReady;
    }
    impl_->executing = true;
    lock.unlock();
    auto result = access(context, *slot->instance);
    lock.lock();
    impl_->executing = false;
    return result;
}

auto GeneratorPool::withInstances(const GeneratorInstanceId *ids, std::size_t count, Instance **scratch,
                                  GeneratorInstancesAccess access, void *context) noexcept -> Result
{
    if (!access || (count && (!ids || !scratch)))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto slot = impl_->find(ids[index]);
        if (!slot)
        {
            return Result::InvalidHandle;
        }
        if (!slot->instance)
        {
            return Result::NotReady;
        }
        scratch[index] = &*slot->instance;
    }
    impl_->executing = true;
    lock.unlock();
    auto result = access(context, scratch, count);
    lock.lock();
    impl_->executing = false;
    return result;
}

auto GeneratorPool::evaluate(GeneratorInstanceId id, double time) noexcept
    -> Result
{
    if (!std::isfinite(time))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (slot->expiring)
    {
        return impl_->publishDestroy(*slot);
    }
    if (!slot->started)
    {
        return Result::NotReady;
    }
    if (slot->startResult != Result::Ok)
    {
        return slot->startResult;
    }
    auto elapsed = ticks::elapsedSeconds(time, slot->start);
    if (slot->sampleReady)
    {
        const auto sampledAt = ticks::add(slot->start, slot->sampledAge);
        if (impl_->settings->lifecycle.enableDeferredSignals && time < sampledAt)
        {
            return Result::InvalidArgument;
        }
        if (time == sampledAt)
        {
            elapsed = slot->sampledAge;
        }
    }
    auto sample = LifetimeSample{};
    if (slot->lifetime.sample(elapsed, sample) != Result::Ok)
    {
        return Result::InvalidArgument;
    }
    auto age = slot->expired ? elapsed : sample.age;
    auto due = double{};
    auto hasSignal = false;
    auto pendingResult = slot->instance->nextDeferredSignal(due, hasSignal);
    if (pendingResult != Result::Ok)
    {
        return pendingResult;
    }
    if (hasSignal)
    {
        if (time == ticks::add(slot->start, due) && (slot->expired || due <= sample.age))
        {
            age = due;
        }
        if (age > due)
        {
            return Result::NotReady;
        }
    }
    // Life is captured once by start, never inferred from Busy/FCurve or
    // refreshed by Live inputs. Clamp an overshooting frame to the expiry
    // boundary so Destroy consumers receive the actual final value.
    impl_->executing = true;
    slot->signalTime = age;
    slot->signalEffectTime = ticks::add(slot->start, age);
    lock.unlock();
    auto accepted = false;
    auto result = graph_step::update(*slot->instance, age, accepted);
    if (result == Result::Ok)
    {
        phase_timers::Scope signalsPhase{phase_timers::Phase::EvaluateSignals};
        result = slot->instance->dispatchGeneratedSignals(
            impl_->settings->lifecycle.instructionBudget
                ? impl_->settings->lifecycle.instructionBudget
                : 10000);
    }
    lock.lock();
    impl_->executing = false;
    if (result == Result::Ok)
    {
        slot->sampledAge = age;
        slot->sampleReady = true;
    }
    auto forceScope = std::uint8_t{};
    if (result == Result::Ok)
    {
        result = slot->instance->pendingForceRequest(forceScope);
    }
    if (result != Result::Ok || forceScope != 0)
    {
        return result;
    }
    if (result == Result::Ok && impl_->settings->lifecycleConfigured &&
        impl_->settings->lifecycle.hasLife && sample.expired && !slot->runsOn)
    {
        slot->expired = true;
        if (!hasSignal)
        {
            slot->expiring = true;
            return impl_->publishDestroy(*slot);
        }
    }
    return result;
}

bool GeneratorPool::hasDeferredSignals() const noexcept
{
    return impl_->deferredPending.load(std::memory_order_relaxed) != 0;
}

auto GeneratorPool::nextDeferredSignal(GeneratorInstanceId id, double &time,
                                       bool &hasSignal, std::uint32_t *node) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    auto due = double{};
    auto result = slot->instance->nextDeferredSignal(due, hasSignal, node);
    if (result == Result::Ok && hasSignal)
    {
        time = ticks::add(slot->start, due);
        if (!std::isfinite(time))
        {
            return Result::InvalidArgument;
        }
    }
    return result;
}

auto GeneratorPool::dispatchDeferredSignal(
    GeneratorInstanceId id, double time, std::size_t instructionBudget, bool drop) noexcept
    -> Result
{
    if (!std::isfinite(time) || !instructionBudget || instructionBudget > 10000)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->started || !slot->sampleReady || slot->expiring)
    {
        return Result::NotReady;
    }
    if (slot->startResult != Result::Ok)
    {
        return slot->startResult;
    }
    auto due = double{};
    auto hasSignal = false;
    auto result = slot->instance->nextDeferredSignal(due, hasSignal);
    if (result != Result::Ok)
    {
        return result;
    }
    if (!hasSignal || ticks::add(slot->start, due) != time || due != slot->sampledAge)
    {
        return Result::NotReady;
    }
    impl_->executing = true;
    slot->signalTime = due;
    slot->signalEffectTime = time;
    lock.unlock();
    result = slot->instance->dispatchDeferredSignal(due, instructionBudget, drop);
    lock.lock();
    impl_->executing = false;
    if (result != Result::Ok)
    {
        slot->startResult = result;
        return result;
    }
    result = slot->instance->nextDeferredSignal(due, hasSignal);
    if (result == Result::Ok && slot->expired && !hasSignal && !slot->runsOn)
    {
        slot->expiring = true;
        return impl_->publishDestroy(*slot);
    }
    return result;
}

auto GeneratorPool::postponeDeferredSignals(double time) noexcept -> Result
{
    if (!std::isfinite(time))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    for (const auto &item : impl_->live)
    {
        auto &slot = *item.second;
        if (!slot.instance)
        {
            continue;
        }
        const auto result = slot.instance->postponeDeferredSignals(ticks::elapsedSeconds(time, slot.start));
        if (result != Result::Ok)
        {
            return result;
        }
    }
    return Result::Ok;
}

auto GeneratorPool::elapsed(GeneratorInstanceId id, double &out) noexcept
    -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->sampleReady)
    {
        return Result::NotReady;
    }
    out = slot->sampledAge;
    return Result::Ok;
}

auto GeneratorPool::ownerDestroy(GeneratorInstanceId id,
                                 const std::uint8_t nodeId[16], double time,
                                 std::size_t instructionBudget) noexcept
    -> Result
{
    if (!nodeId || !std::isfinite(time) || !instructionBudget ||
        instructionBudget > 10000)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (slot->ownerDestroySent)
    {
        return slot->ownerDestroyResult;
    }
    if (!slot->started || !slot->sampleReady || slot->expiring)
    {
        return Result::NotReady;
    }
    if (slot->startResult != Result::Ok)
    {
        return slot->startResult;
    }
    if (time != ticks::add(slot->start, slot->sampledAge))
    {
        return Result::InvalidArgument;
    }
    auto signal = SignalHandle{};
    auto result = slot->instance->bindSignal(nodeId, signal);
    if (result != Result::Ok)
    {
        return result;
    }
    slot->ownerDestroySent = true;
    impl_->executing = true;
    slot->signalTime = slot->sampledAge;
    slot->signalEffectTime = time;
    lock.unlock();
    result = slot->instance->dispatchSignal(signal, slot->sampledAge,
                                            instructionBudget);
    lock.lock();
    slot->ownerDestroyResult = result;
    impl_->executing = false;
    return result;
}

auto GeneratorPool::runAfterEnd(GeneratorInstanceId id, const std::uint8_t nodeId[16], const InstanceFrame &now,
                              std::size_t instructionBudget) noexcept -> Result
{
    const auto time = now.time;
    if (!std::isfinite(time) || !std::isfinite(now.effectTime) || !instructionBudget || instructionBudget > 10000)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->started || !slot->sampleReady || time < ticks::add(slot->start, slot->sampledAge))
    {
        return Result::NotReady;
    }
    if (slot->startResult != Result::Ok)
    {
        return slot->startResult;
    }
    auto signal = SignalHandle{};
    auto result = nodeId ? slot->instance->bindSignal(nodeId, signal) : Result::Ok;
    if (result == Result::Ok)
    {
        result = slot->instance->setTimeContext(now.effectTime, now.frameDelta, now.realEffectTime, now.realInstanceAge, now.realFrameDelta);
    }
    if (result == Result::Ok)
    {
        result = slot->instance->refreshTimeContext(); // its values stay those of its end until its next evaluation
    }
    if (result != Result::Ok)
    {
        return result;
    }
    slot->runsOn = slot->closed = true;
    slot->expiring = false;
    slot->sampledAge = ticks::elapsedSeconds(time, slot->start);
    slot->signalTime = slot->sampledAge;
    slot->signalEffectTime = time;
    if (!nodeId)
    {
        return Result::Ok;
    }
    impl_->executing = true;
    lock.unlock();
    result = slot->instance->dispatchSignal(signal, slot->signalTime, instructionBudget);
    lock.lock();
    impl_->executing = false;
    return result;
}

auto GeneratorPool::lifetime(GeneratorInstanceId id,
                             LifetimeSample &out) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot)
    {
        return Result::InvalidHandle;
    }
    if (!slot->sampleReady)
    {
        return Result::NotReady;
    }
    return slot->lifetime.sample(slot->sampledAge, out);
}

auto GeneratorPool::setDebugHooks(GeneratorInstanceId id,
                                  const ExecutionDebugHooks &hooks) noexcept
    -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    if (!slot ||
        (hooks.beforeNode && (slot->expired || slot->destroyPublished)))
    {
        return Result::InvalidHandle;
    }
    return slot->instance->setDebugHooks(hooks);
}

auto GeneratorPool::value(GeneratorInstanceId id, const std::uint8_t nodeId[16],
                          double out[4], std::uint8_t &width, std::uint8_t port) noexcept -> Result
{
    auto source = ValueSource{};
    return value(id, nodeId, port, source, out, width);
}

auto GeneratorPool::value(GeneratorInstanceId id, const std::uint8_t nodeId[16], std::uint8_t port,
                          ValueSource &source, double out[4], std::uint8_t &width) noexcept -> Result
{
    if (!nodeId || !out)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    return slot ? slot->instance->valueComponents(nodeId, port, source, out, width)
                : Result::InvalidHandle;
}

auto GeneratorPool::valueInDispatch(GeneratorInstanceId id, const std::uint8_t nodeId[16],
                                    double out[4], std::uint8_t &width, std::uint8_t port) noexcept -> Result
{
    if (!nodeId || !out)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    auto slot = impl_->find(id);
    return slot ? slot->instance->valueComponents(nodeId, out, width, port)
                : Result::InvalidHandle;
}

} // namespace liberafx
