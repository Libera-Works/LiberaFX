#include "liberafx/engine/Host/LbEffectLifecycle.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "LbGraphStep.h"
#include <array>

namespace liberafx
{
EffectLifecycle::~EffectLifecycle()
{
    if (ownsDeferredStorage_)
    {
        (void)instance_->clearDeferredSignals();
        (void)instance_->setDeferredSignalStorage(nullptr, 0);
    }
    storage_->scheduled.clear();
}

auto EffectLifecycle::start(const Lifetime &lifetime, const std::uint8_t *onStartNodeId, std::size_t instructionBudget,
                            LifetimeSample &out) noexcept -> Result
{
    return startInternal(lifetime, nullptr, onStartNodeId, instructionBudget, out);
}

auto EffectLifecycle::startCaptured(const std::uint8_t lifeNodeId[16], const std::uint8_t *onStartNodeId,
                                    std::size_t instructionBudget, LifetimeSample &out) noexcept -> Result
{
    if (!lifeNodeId)
    {
        return Result::InvalidArgument;
    }
    return startInternal(Lifetime::infinite(), lifeNodeId, onStartNodeId, instructionBudget, out);
}

auto EffectLifecycle::startInternal(Lifetime lifetime, const std::uint8_t *lifeNodeId,
                                    const std::uint8_t *onStartNodeId, std::size_t instructionBudget,
                                    LifetimeSample &out) noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ == Phase::Failed)
    {
        return startFailure_;
    }
    if (phase_ != Phase::Ready)
    {
        return Result::NotReady;
    }
    auto signal = SignalHandle{};
    if (onStartNodeId)
    {
        if (!instructionBudget)
        {
            return Result::InvalidArgument;
        }
        auto result = instance_->bindSignal(onStartNodeId, signal);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    auto life = ValueHandle{};
    if (lifeNodeId)
    {
        auto result = instance_->bindValue(lifeNodeId, life);
        if (result != Result::Ok)
        {
            return result;
        }
        if (life.componentCount != 1)
        {
            return Result::InvalidValueType;
        }
    }
    auto storageResult = instance_->setDeferredSignalStorage(storage_->deferred);
    if (storageResult != Result::Ok)
    {
        return storageResult;
    }
    ownsDeferredStorage_ = true;
    instructionBudget_ = instructionBudget ? instructionBudget : 10000;
    phase_ = Phase::Busy;
    auto result = Result::Ok;
    if (io_)
    {
        result = lifeNodeId ? io_->startCaptured(0, onStartNodeId, instructionBudget, lifeNodeId, lifetime)
                            : io_->start(0, onStartNodeId, instructionBudget);
        if (result != Result::Ok)
        {
            startFailure_ = result;
            phase_ = Phase::Failed;
            return result;
        }
    }
    else
    {
        auto accepted = false;
        result = graph_step::update(*instance_, 0, accepted);
        if (!accepted)
        {
            phase_ = Phase::Ready;
            return result;
        }
        if (result != Result::Ok)
        {
            startFailure_ = result;
            phase_ = Phase::Failed;
            return result;
        }
        if (lifeNodeId)
        {
            auto value = std::array<double, 4>{};
            result = instance_->value(life, value.data());
            if (result == Result::Ok)
            {
                result = Lifetime::finite(value[0], lifetime);
            }
            if (result != Result::Ok)
            {
                startFailure_ = result;
                phase_ = Phase::Failed;
                return result;
            }
        }
        result = instance_->dispatchGeneratedSignals(instructionBudget_);
        if (result != Result::Ok)
        {
            startFailure_ = result;
            phase_ = Phase::Failed;
            return result;
        }
        if (onStartNodeId)
        {
            result = instance_->dispatchSignal(signal, 0, instructionBudget);
            if (result != Result::Ok)
            {
                startFailure_ = result;
                phase_ = Phase::Failed;
                return result;
            }
        }
    }
    auto sample = LifetimeSample{};
    result = lifetime.sample(0, sample);
    if (result != Result::Ok)
    {
        startFailure_ = result;
        phase_ = Phase::Failed;
        return result;
    }
    lifetime_ = lifetime;
    last_ = sample;
    lastElapsed_ = sample.age;
    phase_ = sample.expired ? Phase::Expired : Phase::Running;
    out = sample;
    return Result::Ok;
}

// Nothing that waits may be passed over: the host stops at its time first.
auto EffectLifecycle::checkPending(double elapsed) const noexcept -> Result
{
    auto next = ScheduledEvent{};
    if (storage_->scheduled.peek(next) && elapsed > next.time)
    {
        return Result::NotReady;
    }
    auto time = double{};
    auto hasSignal = false;
    const auto result = instance_->nextDeferredSignal(time, hasSignal);
    return result == Result::Ok && hasSignal && elapsed > time ? Result::NotReady : result;
}

// Evaluates the graph and runs the Signals it generated. A failure is latched.
auto EffectLifecycle::step(double elapsed, bool &accepted) noexcept -> Result
{
    phase_ = Phase::Busy;
    accepted = true;
    auto result = io_ ? io_->update(elapsed) : graph_step::update(*instance_, elapsed, accepted);
    if (!io_ && result == Result::Ok)
    {
        result = instance_->dispatchGeneratedSignals(instructionBudget_);
    }
    if (result != Result::Ok)
    {
        startFailure_ = result;
        phase_ = Phase::Failed;
    }
    return result;
}

auto EffectLifecycle::advance(double elapsed, LifetimeSample &out) noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running)
    {
        return Result::NotReady;
    }
    auto sample = LifetimeSample{};
    auto result = lifetime_.sample(elapsed, sample);
    if (result != Result::Ok || elapsed < last_.age)
    {
        return Result::InvalidArgument;
    }
    result = checkPending(sample.age);
    if (result != Result::Ok)
    {
        return result;
    }
    if (elapsed == last_.age)
    {
        out = last_;
        return Result::Ok;
    }
    auto accepted = false;
    result = step(sample.age, accepted);
    if (!accepted)
    {
        phase_ = Phase::Running;
    }
    if (result != Result::Ok)
    {
        return result;
    }
    last_ = sample;
    lastElapsed_ = sample.age;
    phase_ = sample.expired ? Phase::Expired : Phase::Running;
    out = sample;
    return Result::Ok;
}

auto EffectLifecycle::drain(double elapsed) noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Expired && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    if (!std::isfinite(elapsed) || elapsed < lastElapsed_)
    {
        return Result::InvalidArgument;
    }
    auto result = checkPending(elapsed);
    if (result != Result::Ok)
    {
        return result;
    }
    if (elapsed == lastElapsed_)
    {
        phase_ = Phase::Draining;
        return Result::Ok;
    }
    auto accepted = false;
    result = step(elapsed, accepted);
    if (result != Result::Ok)
    {
        return result;
    }
    lastElapsed_ = elapsed;
    phase_ = Phase::Draining;
    return Result::Ok;
}

auto EffectLifecycle::schedule(double time, std::uint64_t token) noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running && phase_ != Phase::Expired && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    if (!std::isfinite(time) || time < lastElapsed_)
    {
        return Result::InvalidArgument;
    }
    return storage_->scheduled.schedule(time, token);
}

auto EffectLifecycle::cancelScheduled(std::uint64_t token) noexcept -> Result
{
    if (!token)
    {
        return Result::InvalidArgument;
    }
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    storage_->scheduled.cancel(token);
    return Result::Ok;
}

auto EffectLifecycle::nextScheduled(ScheduledEvent &out, bool &hasEvent) const noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running && phase_ != Phase::Expired && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    hasEvent = storage_->scheduled.peek(out);
    return Result::Ok;
}

auto EffectLifecycle::takeScheduled(ScheduledEvent &out, bool &hasEvent) noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running && phase_ != Phase::Expired && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    hasEvent = false;
    auto next = ScheduledEvent{};
    if (!storage_->scheduled.peek(next) || next.time > lastElapsed_)
    {
        return Result::Ok;
    }
    hasEvent = storage_->scheduled.pop(out);
    return Result::Ok;
}

auto EffectLifecycle::nextDeferredSignal(double &time, bool &hasSignal, std::uint32_t *node) const noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running && phase_ != Phase::Expired && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    return instance_->nextDeferredSignal(time, hasSignal, node);
}

auto EffectLifecycle::postponePending(double elapsed) noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (!std::isfinite(elapsed) || elapsed < lastElapsed_)
    {
        return Result::InvalidArgument;
    }
    storage_->scheduled.postpone(elapsed);
    return instance_->postponeDeferredSignals(elapsed);
}

auto EffectLifecycle::dispatchDeferredSignal(double time, std::size_t instructionBudget, bool drop) noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running && phase_ != Phase::Expired && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    if (!instructionBudget || instructionBudget > 10000 || time != lastElapsed_)
    {
        return Result::InvalidArgument;
    }
    auto previous = phase_;
    phase_ = Phase::Busy;
    auto result = io_ ? io_->fireDeferredSignal(time, instructionBudget, drop)
                      : instance_->dispatchDeferredSignal(time, instructionBudget, drop);
    if (result == Result::NotReady)
    {
        phase_ = previous;
        return result;
    }
    if (result != Result::Ok)
    {
        startFailure_ = result;
        phase_ = Phase::Failed;
        return result;
    }
    phase_ = previous;
    return Result::Ok;
}

auto EffectLifecycle::requestNaturalEnd() noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ == Phase::Expired || phase_ == Phase::Draining)
    {
        return Result::Ok;
    }
    if (phase_ != Phase::Running)
    {
        return Result::NotReady;
    }
    phase_ = Phase::Draining;
    return Result::Ok;
}

auto EffectLifecycle::destroy(const std::uint8_t nodeId[16], std::size_t instructionBudget) noexcept -> Result
{
    if (!nodeId || !instructionBudget || instructionBudget > 10000)
    {
        return Result::InvalidArgument;
    }
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (destroySent_)
    {
        return destroyResult_;
    }
    if ((phase_ != Phase::Expired && phase_ != Phase::Draining) || storage_->scheduled.size())
    {
        return Result::NotReady;
    }
    auto deferredTime = double{};
    auto hasDeferred = false;
    auto pendingResult = instance_->nextDeferredSignal(deferredTime, hasDeferred);
    if (pendingResult != Result::Ok)
    {
        return pendingResult;
    }
    if (hasDeferred)
    {
        return Result::NotReady;
    }
    auto signal = SignalHandle{};
    auto result = instance_->bindSignal(nodeId, signal);
    if (result != Result::Ok)
    {
        return result;
    }
    destroySent_ = true;
    phase_ = Phase::Busy;
    result = io_ ? io_->fireLifecycleSignal(signal, lastElapsed_, instructionBudget)
                 : instance_->dispatchSignal(signal, lastElapsed_, instructionBudget);
    destroyResult_ = result;
    if (result != Result::Ok)
    {
        startFailure_ = result;
        phase_ = Phase::Failed;
        return result;
    }
    phase_ = Phase::Draining;
    return Result::Ok;
}

auto EffectLifecycle::finish() noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Expired && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    if (storage_->scheduled.size())
    {
        return Result::NotReady;
    }
    auto deferredTime = double{};
    auto hasDeferred = false;
    auto result = instance_->nextDeferredSignal(deferredTime, hasDeferred);
    if (result != Result::Ok)
    {
        return result;
    }
    if (hasDeferred)
    {
        return Result::NotReady;
    }
    phase_ = Phase::Finished;
    return Result::Ok;
}

auto EffectLifecycle::dropPending() noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    storage_->scheduled.clear();
    return instance_->clearDeferredSignals();
}

auto EffectLifecycle::stop() noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running && phase_ != Phase::Expired && phase_ != Phase::Draining && phase_ != Phase::Failed)
    {
        return Result::NotReady;
    }
    storage_->scheduled.clear();
    auto result = instance_->clearDeferredSignals();
    if (result != Result::Ok)
    {
        return result;
    }
    phase_ = Phase::Stopped;
    return Result::Ok;
}

auto EffectLifecycle::validateSignalTime(double elapsed) const noexcept -> Result
{
    if (phase_ == Phase::Busy)
    {
        return Result::Busy;
    }
    if (phase_ != Phase::Running && phase_ != Phase::Draining)
    {
        return Result::NotReady;
    }
    return std::isfinite(elapsed) && elapsed == lastElapsed_ ? Result::Ok : Result::InvalidArgument;
}

} // namespace liberafx
