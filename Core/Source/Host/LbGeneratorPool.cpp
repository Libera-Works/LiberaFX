#include "LbGeneratorPoolInternal.h"

#include <utility>

namespace liberafx
{

GeneratorPool::GeneratorPool(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

GeneratorPool::~GeneratorPool()
{
    if (!impl_)
    {
        return;
    }
    {
        auto lock = std::lock_guard<std::mutex>(impl_->mutex);
        impl_->executing = true;
        impl_->rejectEnqueues = true;
    }
    for (auto &slot : impl_->slots)
    {
        slot->instance.reset();
    }
}

auto GeneratorPool::create(const Program &program,
                           const std::uint8_t containerId[16],
                           std::size_t maxActive, std::size_t memoryBudgetBytes,
                           std::size_t eventCapacity,
                           std::unique_ptr<GeneratorPool> &out) noexcept
    -> Result
{
    return createWithCaptureLimit(program, containerId, maxActive,
                                  memoryBudgetBytes, eventCapacity, 16, out);
}

auto GeneratorPool::createWithCaptureLimit(
    const Program &program, const std::uint8_t containerId[16],
    std::size_t maxActive, std::size_t memoryBudgetBytes,
    std::size_t eventCapacity, std::size_t maxCaptureLanes,
    std::unique_ptr<GeneratorPool> &out) noexcept -> Result
{
    out.reset();
    if (!containerId || !maxActive || maxActive > kLbMaxInstancesPerGroup || !eventCapacity ||
        eventCapacity > 8192 || !memoryBudgetBytes || !maxCaptureLanes ||
        maxCaptureLanes > 256)
    {
        return Result::InvalidArgument;
    }
    auto work = program.workBytes();
    // #384: instances that read their constants together keep none.
    auto defaultsCount = program.sharesConstants() ? std::size_t{} : program.parameterValueCount();
    if (defaultsCount >
            std::numeric_limits<std::size_t>::max() / sizeof(double) ||
        work > std::numeric_limits<std::size_t>::max() - 7)
    {
        return Result::InsufficientWork;
    }
    work = (work + 7) & ~std::size_t{7};
    auto defaults = defaultsCount * sizeof(double);
    constexpr auto kLbSlotParts = sizeof(GeneratorSlot) + 4096;
    auto base =
        sizeof(Impl) + sizeof(GeneratorPool) + 128 +
        eventCapacity * (sizeof(GeneratorEvent) + sizeof(GeneratorSignalEvent) +
                         sizeof(SpawnCommand) +
                         maxCaptureLanes * sizeof(GeneratorCapture)) +
        program.nodeCount() * sizeof(std::array<std::uint8_t, 16>);
    if (defaults > std::numeric_limits<std::size_t>::max() - kLbSlotParts ||
        work > std::numeric_limits<std::size_t>::max() - defaults - kLbSlotParts)
    {
        return Result::InsufficientWork;
    }
    const auto layout = SlotLayout::of(program, work, defaults);
    if (base > memoryBudgetBytes || layout.slotBytes() > memoryBudgetBytes - base)
    {
        return Result::InsufficientWork;
    }
    try
    {
        auto impl = std::make_unique<Impl>(
            program, containerId, maxActive, memoryBudgetBytes, eventCapacity,
            base, work, defaults, layout, maxCaptureLanes);
        out.reset(new GeneratorPool(std::move(impl)));
        return Result::Ok;
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
    catch (...)
    {
        return Result::InvalidArgument;
    }
}

auto GeneratorPool::spawn(double time, const GeneratorCapture *captures,
                          std::size_t count, GeneratorInstanceId &out) noexcept
    -> Result
{
    return spawnTagged(time, captures, count, 0, out);
}

auto GeneratorPool::spawnTagged(double time, const GeneratorCapture *captures,
                                std::size_t count, std::uint64_t ownerTag,
                                GeneratorInstanceId &out) noexcept -> Result
{
    out = 0;
    if (!std::isfinite(time) || count > 256 || (count && !captures))
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto lock = std::unique_lock<std::mutex>(impl_->mutex);
        if (impl_->executing)
        {
            return Result::Busy;
        }
        if (impl_->active == impl_->maxActive)
        {
            return impl_->pastLimit(false);
        }
        if (!impl_->roomForEvent())
        {
            return Result::QueueRejected;
        }
        if (!impl_->nextId)
        {
            return Result::InsufficientWork;
        }
        auto slot = static_cast<GeneratorSlot *>(nullptr);
        while (impl_->firstFree < impl_->slots.size() && impl_->slots[impl_->firstFree]->id) ++impl_->firstFree;
        if (impl_->firstFree < impl_->slots.size()) slot = impl_->slots[impl_->firstFree];
        if (!slot)
        {
            // #297: as many again as there are, so a template with one instance takes one slot and a launcher with
            // hundreds keeps them in blocks. #376: not more than kLbMaxSlotGrowth, so no spawn pays for hundreds.
            const auto first = impl_->slots.size();
            if (impl_->grow(std::clamp<std::size_t>(first, 1, generator_pool_detail::kLbMaxSlotGrowth)) != Result::Ok)
            {
                return impl_->pastLimit(true);
            }
            slot = impl_->slots[first];
        }
        slot->instance.emplace();
        impl_->executing = true;
        impl_->rejectEnqueues = true;
        lock.unlock();
        auto result = slot->instance->initialize(
            impl_->program, slot->work,
            impl_->workBytes / sizeof(double),
            impl_->program.sharesConstants() ? nullptr : slot->defaults,
            impl_->defaultBytes / sizeof(double));
        if (result == Result::Ok)
        {
            slot->observerOwner = impl_.get();
            result =
                slot->instance->setSignalObserver(&Impl::observeSignal, slot);
        }
        if (result == Result::Ok)
        {
            result = slot->instance->enableForceRequests(&impl_->forcePending);
        }
        if (result == Result::Ok && impl_->lifecycle.enableDeferredSignals)
        {
            result = slot->instance->setDeferredSignalStorage(
                slot->deferred, &impl_->deferredPending);
        }
        if (result == Result::Ok)
        {
            for (auto i = std::size_t{}; i < count; ++i)
            {
                result = slot->instance->setUnconnectedParameter(
                    captures[i].nodeId, captures[i].inputSlot,
                    captures[i].component, captures[i].value);
                if (result != Result::Ok)
                {
                    break;
                }
            }
        }
        if (result != Result::Ok)
        {
            slot->instance.reset();
        }
        lock.lock();
        impl_->rejectEnqueues = false;
        impl_->executing = false;
        if (result != Result::Ok)
        {
            return result;
        }
        slot->id = impl_->nextId++;
        impl_->track(*slot);
        slot->ownerTag = ownerTag;
        slot->liveApplied.clear();
        slot->start = time;
        slot->lifetime = Lifetime::infinite();
        slot->started = !impl_->lifecycleConfigured;
        slot->expiring = false;
        slot->expired = false;
        slot->closed = false;
        slot->runsOn = false;
        slot->destroyPublished = false;
        slot->destroyDelivered = false;
        slot->sampleReady = false;
        slot->ownerDestroySent = false;
        slot->sampledAge = 0;
        slot->signalTime = 0;
        slot->signalEffectTime = slot->start;
        slot->observerOwner = impl_.get();
        slot->startResult = Result::Ok;
        slot->ownerDestroyResult = Result::Ok;
        auto seed = slot->id;
        for (auto byte : impl_->containerId)
        {
            seed = (seed ^ byte) * UINT64_C(1099511628211);
        }
        seed += UINT64_C(0x9e3779b97f4a7c15);
        seed = (seed ^ (seed >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
        seed = (seed ^ (seed >> 27)) * UINT64_C(0x94d049bb133111eb);
        slot->seed = seed ^ (seed >> 31);
        ++impl_->active;
        out = slot->id;
        impl_->emit(GeneratorEventKind::Spawn, *slot);
        return Result::Ok;
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
    catch (...)
    {
        return Result::InvalidArgument;
    }
}

auto GeneratorPool::stop(GeneratorInstanceId id) noexcept -> Result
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
    if (slot->expiring)
    {
        return Result::Busy;
    }
    if (!impl_->roomForEvent())
    {
        return Result::QueueRejected;
    }
    impl_->emit(GeneratorEventKind::Stop, *slot);
    impl_->untrack(*slot);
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

auto GeneratorPool::forceTerminate(GeneratorInstanceId id) noexcept -> Result
{
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!id || (impl_->nextId && id >= impl_->nextId))
    {
        return Result::InvalidHandle;
    }
    auto slot = impl_->find(id);
    // Purge even after natural retirement: host may not have routed the notice.
    removeQueued(impl_->events, impl_->eventHead, impl_->eventCount,
                 [id](const auto &event) { return event.instanceId == id; });
    impl_->removeSignals(id);
    if (!slot)
    {
        return Result::Ok;
    }
    impl_->untrack(*slot);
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

auto GeneratorPool::forceTerminateAll() noexcept -> Result
{
    return dropAll(nullptr, nullptr);
}

auto GeneratorPool::dropAll(GeneratorDropped dropped, void *context) noexcept -> Result
{
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    impl_->executing = true;
    impl_->rejectEnqueues = true;
    impl_->active = 0;
    impl_->eventCount = impl_->signalEventCount = 0;
    impl_->commandHead = impl_->commandCount = 0;
    for (auto &slot : impl_->slots)
    {
        if (slot->id && dropped)
        {
            dropped(context, slot->id, slot->seed);
        }
        slot->id = 0;
    }
    impl_->live.clear();
    impl_->firstFree = 0;
    lock.unlock();
    for (auto &slot : impl_->slots)
    {
        slot->instance.reset();
    }
    lock.lock();
    impl_->rejectEnqueues = false;
    impl_->executing = false;
    return Result::Ok;
}

auto GeneratorPool::enqueueSpawn(double time, const GeneratorCapture *captures,
                                 std::size_t count) noexcept -> Result
{
    return enqueueSpawnTagged(time, captures, count, 0);
}

auto GeneratorPool::enqueueSpawnTagged(double time, const GeneratorCapture *captures,
                                       std::size_t count,
                                       std::uint64_t ownerTag) noexcept -> Result
{
    if (!std::isfinite(time) || (count && !captures))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->rejectEnqueues)
    {
        return Result::Busy;
    }
    if (count > impl_->maxCaptureLanes)
    {
        return Result::InvalidArgument;
    }
    if (impl_->hostPool && impl_->commandCount == impl_->maxActive)
    {
        return impl_->pastLimit(false); // that many cannot run at once
    }
    if (!impl_->roomForCommand())
    {
        return Result::QueueRejected;
    }
    auto index =
        (impl_->commandHead + impl_->commandCount) % impl_->commands.size();
    auto &command = impl_->commands[index];
    command.time = time;
    command.count = count;
    command.ownerTag = ownerTag;
    for (auto i = std::size_t{}; i < count; ++i)
    {
        impl_->commandCaptures[index * impl_->maxCaptureLanes + i] =
            captures[i];
    }
    ++impl_->commandCount;
    impl_->maybePending.store(true, std::memory_order_relaxed);
    return Result::Ok;
}

auto GeneratorPool::dropSpawns() noexcept -> std::size_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->executing ? 0 : std::exchange(impl_->commandCount, 0);
}

auto GeneratorPool::leaveOutPastLimits() noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing || impl_->active || impl_->commandCount)
    {
        return Result::Busy;
    }
    impl_->hostPool = true;
    return Result::Ok;
}

auto GeneratorPool::failedNodes(Result error, std::uint8_t (*out)[16], std::size_t capacity) const noexcept -> std::size_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    for (const auto *slot : impl_->slots)
    {
        if (!slot->instance) continue;
        if (const auto node = slot->instance->failedNode(error); node != Instance::kLbNoFailedNode)
            return impl_->program.nodesAround(node, out, capacity);
    }
    return 0;
}

auto GeneratorPool::leftOut(bool memory) const noexcept -> std::uint64_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->leftOut[memory ? 1 : 0];
}

auto GeneratorPool::limit(bool memory) const noexcept -> std::size_t { return memory ? impl_->budget : impl_->maxActive; }

auto GeneratorPool::ownerTag(GeneratorInstanceId id, std::uint64_t& out) const noexcept -> Result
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
    out = slot->ownerTag;
    return Result::Ok;
}

auto GeneratorPool::cancelSpawnsOwned(std::uint64_t ownerTag) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    removeQueued(impl_->commands, impl_->commandHead, impl_->commandCount,
                 [ownerTag](const auto& command) {
                     return command.ownerTag == ownerTag;
                 });
    return Result::Ok;
}

auto GeneratorPool::processSpawns(std::size_t maxCommands,
                                  std::size_t &processed) noexcept -> Result
{
    processed = 0;
    {
        // Nothing queued (every idle frame): no capture copy below.
        auto lock = std::lock_guard<std::mutex>(impl_->mutex);
        if (impl_->executing) return Result::Busy;
        if (!impl_->commandCount) return Result::Ok;
    }
    auto captures = std::array<GeneratorCapture, 256>{};
    while (processed < maxCommands)
    {
        auto command = SpawnCommand{};
        {
            auto lock = std::lock_guard<std::mutex>(impl_->mutex);
            if (impl_->executing)
            {
                return Result::Busy;
            }
            if (!impl_->commandCount)
            {
                return Result::Ok;
            }
            command = impl_->commands[impl_->commandHead];
            for (auto i = std::size_t{}; i < command.count; ++i)
            {
                captures[i] =
                    impl_->commandCaptures[impl_->commandHead *
                                               impl_->maxCaptureLanes +
                                           i];
            }
        }
        auto id = GeneratorInstanceId{};
        auto result = spawnTagged(command.time, captures.data(), command.count,
                                  command.ownerTag, id);
        if (result != Result::Ok)
        {
            return result;
        }
        {
            auto lock = std::lock_guard<std::mutex>(impl_->mutex);
            impl_->commandHead =
                (impl_->commandHead + 1) % impl_->commands.size();
            --impl_->commandCount;
        }
        ++processed;
    }
    return Result::Ok;
}

auto GeneratorPool::prepareStorage(std::size_t count) noexcept -> Result
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing || impl_->active)
    {
        return Result::Busy;
    }
    try
    {
        // #297: all of them in one block.
        while (impl_->slots.size() < std::min(count, impl_->maxActive))
        {
            if (const auto grown = impl_->grow(std::min(count, impl_->maxActive) - impl_->slots.size()); grown != Result::Ok)
            {
                return grown;
            }
        }
        impl_->preparedStorage = true;
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
auto GeneratorPool::resetForPoolReuse() noexcept -> Result
{
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    impl_->executing = impl_->rejectEnqueues = true;
    impl_->active = 0;
    impl_->eventCount = impl_->signalEventCount = impl_->commandCount = 0;
    for (auto &slot : impl_->slots)
    {
        slot->id = 0;
    }
    impl_->live.clear();
    impl_->firstFree = 0;
    lock.unlock();
    for (auto &slot : impl_->slots)
    {
        slot->instance.reset();
    }
    lock.lock();
    impl_->eventHead = impl_->signalEventHead = impl_->commandHead = 0;
    impl_->leftOut = {};
    impl_->nextId = 1;
    impl_->executing = impl_->rejectEnqueues = false;
    return Result::Ok;
}
auto GeneratorPool::reset() noexcept -> Result
{
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    for (const auto &slot : impl_->slots)
    {
        if (slot->id && slot->expiring)
        {
            return Result::Busy;
        }
    }
    if (impl_->active > impl_->events.size() - impl_->eventCount)
    {
        return Result::QueueRejected;
    }
    for (auto &slot : impl_->slots)
    {
        if (slot->id)
        {
            impl_->emit(GeneratorEventKind::Stop, *slot);
            slot->id = 0;
        }
    }
    impl_->live.clear();
    impl_->firstFree = 0;
    impl_->active = 0;
    impl_->commandCount = 0;
    impl_->commandHead = 0;
    impl_->executing = true;
    impl_->rejectEnqueues = true;
    lock.unlock();
    for (auto &slot : impl_->slots)
    {
        slot->instance.reset();
    }
    lock.lock();
    impl_->rejectEnqueues = false;
    impl_->executing = false;
    return Result::Ok;
}

auto GeneratorPool::popEvent(GeneratorEvent &out) noexcept -> bool
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing || !impl_->eventCount)
    {
        return false;
    }
    out = impl_->events[impl_->eventHead];
    if (out.kind == GeneratorEventKind::Destroy)
    {
        auto slot = impl_->find(out.instanceId);
        if (slot && slot->expiring)
        {
            slot->destroyDelivered = true;
        }
    }
    impl_->eventHead = (impl_->eventHead + 1) % impl_->events.size();
    --impl_->eventCount;
    return true;
}

auto GeneratorPool::popSignalEvent(GeneratorSignalEvent &out, double *values) noexcept -> bool
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing || !impl_->signalEventCount)
    {
        return false;
    }
    out = impl_->signalEvents[impl_->signalEventHead];
    if (values && impl_->signalValues)
    {
        const auto stride = impl_->signalValues->stride;
        std::copy_n(impl_->signalValues->lanes.data() + impl_->signalEventHead * stride, stride, values);
    }
    impl_->signalEventHead =
        (impl_->signalEventHead + 1) % impl_->signalEvents.size();
    --impl_->signalEventCount;
    return true;
}

void GeneratorPool::setSignalSender(std::uint64_t scopeTag) noexcept
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    impl_->signalSender = scopeTag;
}

auto GeneratorPool::setSignalOrigin(std::uint32_t origin) noexcept -> void
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->signalValues)
    {
        impl_->signalValues->origin = origin;
    }
}

auto GeneratorPool::setSignalValues(const GeneratorSignalValue *values, std::size_t count, std::size_t lanes,
                                    bool origins) noexcept -> Result
{
    if ((!origins && (!count || !lanes)) || (count && !values) ||
        std::any_of(values, values + count, [&](const auto &item) {
            return item.width < 1 || item.width > 4 || item.lane > lanes || lanes - item.lane < item.width;
        }))
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing || impl_->active || impl_->signalEventCount)
    {
        return Result::Busy;
    }
    try
    {
        auto store = std::make_unique<Impl::SignalValues>();
        store->list.assign(values, values + count);
        store->origins = origins;
        store->stride = lanes + (origins ? 1 : 0);
        store->lanes.resize(impl_->signalEvents.size() * store->stride);
        impl_->signalValues = std::move(store);
        return Result::Ok;
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
}

auto GeneratorPool::writeNow(GeneratorInstanceId id, const GeneratorCapture *values, std::size_t count) noexcept -> Result
{
    if (!values || count > 256)
    {
        return Result::InvalidArgument;
    }
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto slot = impl_->find(id);
    return slot ? generator_pool_detail::applyNow(*slot, values, count) : Result::InvalidHandle;
}

auto GeneratorPool::pendingEventCount() const noexcept -> std::size_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->eventCount;
}

auto GeneratorPool::pendingSignalEventCount() const noexcept -> std::size_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->signalEventCount;
}

auto GeneratorPool::activeCount() const noexcept -> std::size_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->active;
}
auto GeneratorPool::waitingSpawns() const noexcept -> std::size_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->commandCount;
}
auto GeneratorPool::reservedBytes() const noexcept -> std::size_t
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->committed;
}

} // namespace liberafx
