// #276: what the Spawnable host's instance loop asks of the pool once per instance and frame, in one call (one lock and
// one slot lookup instead of four), and the check that lets the loop skip a pump with nothing to do. The steps, their
// order and every result are those of the separate calls (LbGeneratorPoolEvaluation.cpp), so playback is unchanged.
#include "LbGeneratorPoolInternal.h"
#include "LbTicks.h"

#include <algorithm>
#include <cstring>

namespace liberafx
{
namespace
{
auto sameLive(const GeneratorCapture &a, const GeneratorCapture &b) noexcept -> bool
{
    return a.inputSlot == b.inputSlot && a.component == b.component && std::memcmp(a.nodeId, b.nodeId, sizeof(a.nodeId)) == 0 &&
           std::memcmp(&a.value, &b.value, sizeof(a.value)) == 0;
}
} // namespace

void GeneratorPool::moveStart(GeneratorInstanceId id, double seconds) noexcept
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (auto *const slot = impl_->find(id))
    {
        slot->start = ticks::add(slot->start, seconds);
        slot->signalEffectTime = ticks::add(slot->signalEffectTime, seconds);
    }
}

auto GeneratorPool::liveDiffers(GeneratorInstanceId id, const GeneratorCapture *values, std::size_t count) const noexcept -> bool
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    const auto *const slot = impl_->find(id);
    return slot && (slot->liveApplied.size() != count || !std::equal(values, values + count, slot->liveApplied.begin(), sameLive));
}

auto GeneratorPool::prepareInstance(GeneratorInstanceId id, const InstanceFrame &frame) noexcept -> Result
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
    // setHostQuality
    auto result = slot->instance->setHostQuality(frame.quality);
    if (result != Result::Ok)
    {
        return result;
    }
    // setTimeContext
    if (slot->expiring)
    {
        return Result::NotReady;
    }
    result = slot->instance->setTimeContext(frame.effectTime, frame.frameDelta, frame.realEffectTime,
                                            frame.realInstanceAge, frame.realFrameDelta);
    if (result != Result::Ok)
    {
        return result;
    }
    // setLive (SpawnableHost::Impl::applyCaptures read the owner first; its error comes here, in the same place)
    if (frame.live)
    {
        if (frame.liveResult != Result::Ok)
        {
            return frame.liveResult;
        }
        if (frame.captureCount > 256 || (frame.captureCount && !frame.captures))
        {
            return Result::InvalidArgument;
        }
        const auto *values = frame.captures;
        const auto count = frame.captureCount;
        if (!(count && slot->liveApplied.size() == count &&
              std::equal(values, values + count, slot->liveApplied.begin(), sameLive)))
        {
            result = generator_pool_detail::applyParameters(*slot->instance, values, count);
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
                slot->liveApplied.clear();
            }
        }
    }
    // withInstance
    if (!frame.access)
    {
        return Result::Ok;
    }
    if (!slot->instance)
    {
        return Result::NotReady;
    }
    impl_->executing = true;
    lock.unlock();
    result = frame.access(frame.context, *slot->instance);
    lock.lock();
    impl_->executing = false;
    return result;
}

// #276: without the lock while nothing was queued since the last check (maybePending), as the host asks this of every
// template after every instance; otherwise the exact answer under the lock, which also clears the flag when nothing
// is left.
auto GeneratorPool::hasPendingWork() const noexcept -> bool
{
    if (!impl_->executing.load(std::memory_order_acquire) && !impl_->maybePending.load(std::memory_order_acquire) &&
        impl_->forcePending.load(std::memory_order_relaxed) == 0)
    {
        return false;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    impl_->maybePending.store(false, std::memory_order_relaxed);
    const auto queued = impl_->commandCount != 0 || impl_->eventCount != 0 || impl_->signalEventCount != 0;
    if (queued)
    {
        impl_->maybePending.store(true, std::memory_order_relaxed);
    }
    return impl_->executing || queued || impl_->forcePending.load(std::memory_order_relaxed) != 0;
}
} // namespace liberafx
