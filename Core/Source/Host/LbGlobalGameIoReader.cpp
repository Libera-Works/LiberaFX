// Global Game I/O (#290): how an effect world, or a host that advances on its own, takes values and Signals from a store
// and hands it what its effects send.
#include "LbGlobalGameIoInternal.h"
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <new>

namespace liberafx {
using namespace global_game_io_detail;

namespace global_game_io_detail {
// A value is one parameter write: fewer effects than this are done before other threads would have woken up.
inline constexpr std::size_t kLbMinimumParallelGlobals = 256;
} // namespace global_game_io_detail

// ---- The named I/O of a package with globals ----

auto NamedIo::createWithGlobals(Instance& instance, const NamedIoPort* ports, std::size_t count, std::size_t eventCapacity,
                                std::unique_ptr<NamedIo>& out,
                                const std::vector<SpawnablePackageGlobal>& globals) noexcept -> Result
{
    out.reset();
    try
    {
        auto impl = ImplPtr(new GlobalImpl(instance));
        if (const auto result = createInto(std::move(impl), ports, count, eventCapacity, out); result != Result::Ok) return result;
        auto& own = static_cast<GlobalImpl&>(*out->impl_);
        for (const auto& global : globals)
        {
            auto& port = own.ports[global.port];
            port.name.clear();
            for (auto at = std::size_t{global.port} + 1; at < own.ports.size() && (own.ports[at].signalValue || own.ports[at].signalPosition); ++at)
                own.ports[at].name.clear();
            if (port.kind == NamedIoKind::OutputSignal) own.outputs.push_back({global.port, global.type, global.id});
        }
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        out.reset();
        return Result::InsufficientWork;
    }
    catch (...)
    {
        out.reset();
        return Result::InvalidArgument;
    }
}

auto NamedIo::observeGlobalSignal(void* context, const std::uint8_t nodeId[16]) noexcept -> Result
{
    auto& impl = static_cast<GlobalImpl&>(*static_cast<Impl*>(context));
    for (const auto& output : impl.outputs)
    {
        if (std::memcmp(impl.ports[output.port].nodeId.data(), nodeId, 16) != 0) continue;
        if (!impl.sent || impl.silent) return Result::Ok;
        auto event = GlobalSignalEvent{};
        event.id = output.id;
        event.sender = impl.sender;
        event.time = impl.instance.effectTime();
        event.type = output.type;
        if (const auto placed = impl.placeOf(output.port, event.position); placed != Result::Ok) return placed;
        if (const auto* value = impl.signalValueOf(output.port))
        {
            auto values = std::array<double, 16>{};
            if (const auto result = impl.readSignalOutput(*value, values); result != Result::Ok) return result;
            event.width = value->width;
            std::copy_n(values.data(), value->width, event.values);
            if (value->isWorld) named_io_detail::shiftWorld(event.values, value->width, impl.origin.data(), 1.0);
        }
        event.properties = impl.openProperties();
        event.instance = impl.sendingInstance;
        try
        {
            impl.waiting.push_back(event);
        }
        catch (...)
        {
            return Result::InsufficientWork;
        }
        impl.instanceSent = true;
        impl.sent->fetch_add(1, std::memory_order_relaxed);
        return Result::Ok;
    }
    return observeSignal(context, nodeId);
}

void NamedIo::GlobalImpl::discard() noexcept
{
    if (sent) sent->fetch_sub(static_cast<std::uint32_t>(waiting.size()), std::memory_order_relaxed);
    waiting.clear();
}

void NamedIo::GlobalImpl::reset() noexcept
{
    discard();
    own.reset();
    apart = false;
    sent = nullptr;
    reader = nullptr;
    sender = 0;
    mismatches = 0;
}

void NamedIo::discardEvents() noexcept
{
    impl_->events.clear();
    if (impl_->global) static_cast<GlobalImpl&>(*impl_).discard();
}

// ---- The host ----

auto SpawnableHost::globalPorts() const noexcept -> NamedIo::GlobalImpl*
{
    return impl_->gameIo && impl_->gameIo->impl_->global ? static_cast<NamedIo::GlobalImpl*>(impl_->gameIo->impl_.get()) : nullptr;
}

void SpawnableHost::setGlobalSender(std::uint64_t sender) noexcept
{
    impl_->play.sender = sender;
    if (auto* ports = globalPorts()) ports->sender = sender;
}

auto SpawnableHost::hasWaitingGlobalSignals() const noexcept -> bool
{
    const auto* ports = globalPorts();
    return ports && ports->reader && !ports->waiting.empty();
}

auto SpawnableHost::handOverGlobalSignals() noexcept -> Result
{
    if (impl_->operationActive) return Result::Busy;
    auto* ports = globalPorts();
    if (!ports || !ports->reader || ports->waiting.empty()) return Result::Ok;
    try
    {
        ports->reader->flush(*this);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

void SpawnableHost::skipGlobalSignals() noexcept
{
    if (auto* ports = globalPorts(); ports && ports->own) ports->own->skip();
}

auto SpawnableHost::usesGlobalGameIo() const noexcept -> bool { return GlobalGameIoReader::hasGlobals(*this); }

auto SpawnableHost::globalTypeMismatches() const noexcept -> std::uint32_t
{
    const auto* ports = globalPorts();
    return ports ? ports->mismatches : 0u;
}

auto SpawnableHost::setGlobalGameIo(std::shared_ptr<GlobalGameIo> globals) noexcept -> Result
{
    if (impl_->operationActive || (impl_->effectWorld && impl_->effectWorld->globalGameIo())) return Result::Busy;
    auto* ports = globalPorts();
    if (!ports) return impl_->packageData.globals.empty() ? Result::Ok : Result::NotReady;
    if (ports->own && ports->own->store == globals) return Result::Ok;
    try
    {
        auto next = std::unique_ptr<GlobalGameIoReader>{};
        if (globals)
        {
            next = std::make_unique<GlobalGameIoReader>();
            next->attach(std::move(globals));
        }
        ports->own.reset();
        if (next) next->join(*this);
        ports->own = std::move(next);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

auto SpawnableHost::holdGlobals(bool on) noexcept -> Result
{
    if (impl_->operationActive) return Result::Busy;
    auto* ports = globalPorts();
    if (!ports || ports->apart == on) return Result::Ok;
    auto* world = impl_->effectWorld ? impl_->effectWorld->globalReader() : nullptr;
    try
    {
        if (world && on) world->lend(*this);
        else if (world) world->join(*this);
        // Before its first world it has its own reader already; that world ends `apart` when it takes the host.
        else if (on || impl_->effectWorld) ports->apart = on;
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

auto SpawnableHost::advanceWithGlobals(double at, double delta) -> Result
{
    auto* self = this;
    auto* ports = globalPorts();
    if (!ports || !ports->own || impl_->operationActive) return advanceImpl(at, delta, false);
    // A Signal or the advance may end the effect for good, and its ports with it: the reader that is at work must not go too.
    struct Borrowed final {
        SpawnableHost& host;
        std::unique_ptr<GlobalGameIoReader> reader;
        ~Borrowed()
        {
            if (auto* left = host.globalPorts()) left->own = std::move(reader);
        }
    } borrowed{*this, std::move(ports->own)};
    try
    {
        borrowed.reader->begin(&self, 1, {});
        auto frame = EffectFrame{};
        frame.host = this;
        const auto result = advanceImpl(at, delta, false);
        borrowed.reader->end(&frame, 1);
        return result;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

// ---- The reader ----

GlobalGameIoReader::~GlobalGameIoReader()
{
    if (!store) return;
    while (!links_.empty()) leave(*links_.back().host);
    const auto lock = std::lock_guard<std::mutex>(store->impl_->mutex);
    auto& readers = store->impl_->readers;
    readers.erase(std::remove(readers.begin(), readers.end(), this), readers.end());
    for (auto& block : store->impl_->properties)
        if (block.reader == this) block.reader = nullptr;
}

auto GlobalGameIoReader::hasGlobals(const SpawnableHost& host) noexcept -> bool
{
    return !host.impl_->packageData.globals.empty();
}

void GlobalGameIoReader::attach(std::shared_ptr<GlobalGameIo> value)
{
    const auto lock = std::lock_guard<std::mutex>(value->impl_->mutex);
    value->impl_->readers.push_back(this);
    layout_ = value->impl_->layout;
    store = std::move(value);
}

void GlobalGameIoReader::join(SpawnableHost& host)
{
    auto* ports = host.globalPorts();
    if (!ports) return;
    links_.reserve(links_.size() + 1);
    auto link = Link{};
    if (ports->own && ports->own->store == store)
    {
        auto& own = *ports->own;
        own.flush(host);
        if (ports->apart && !own.links_.empty())
        {
            // What its steps heard waits for this world too. What no step heard before the world's last frame passes by, as in a pause.
            link.heard = std::max(own.links_.front().heard, own.taken_);
            link.held = own.links_.front().held;
        }
        own.leave(host, true);
    }
    ports->own.reset(); // the world's from now on
    ports->apart = false;
    link.host = &host;
    link.bindings.resize(host.impl_->packageData.globals.size());
    for (auto index = std::size_t{}; index < link.bindings.size(); ++index)
        link.bindings[index].global = static_cast<std::uint16_t>(index);
    bind(link, false);
    ports->sent = &sent_;
    ports->reader = this;
    if (!link.held.empty()) held_.fetch_add(1, std::memory_order_relaxed);
    links_.push_back(std::move(link));
    ++behind_;
}

void GlobalGameIoReader::lend(SpawnableHost& host)
{
    const auto found = std::find_if(links_.begin(), links_.end(), [&](const Link& link) { return link.host == &host; });
    if (found == links_.end()) return;
    auto own = std::make_unique<GlobalGameIoReader>();
    own->attach(store);
    const auto heard = found->heard;
    auto held = found->held;
    {
        const auto lock = std::lock_guard<std::mutex>(store->impl_->mutex);
        own->inbox.clear();
        for (auto index = std::size_t{}; index < inbox.size(); ++index)
            if (const auto& signal = inbox[(oldest + index) % inbox.size()]; signal.revision > heard) own->inbox.push_back(signal);
    }
    flush(host);
    leave(host, true);
    own->join(host);
    auto& link = own->links_.front();
    link.heard = heard;
    link.held = std::move(held);
    if (!link.held.empty()) own->held_.fetch_add(1, std::memory_order_relaxed);
    auto* ports = host.globalPorts();
    ports->own = std::move(own);
    ports->apart = true;
}

// Finds the slots of a host's globals. A global that is not in the list gets a slot with the package's type.
void GlobalGameIoReader::bind(Link& link, bool restore)
{
    auto& impl = *store->impl_;
    const auto& globals = link.host->impl_->packageData.globals;
    auto* ports = link.host->globalPorts();
    if (!ports) return;
    const auto lock = std::lock_guard<std::mutex>(impl.mutex);
    ports->mismatches = 0;
    for (auto& binding : link.bindings)
    {
        const auto& global = globals[binding.global];
        const auto kind = ports->ports[global.port].kind;
        const auto wanted = kind == NamedIoKind::InputProperty ? GlobalKind::InputProperty
            : kind == NamedIoKind::InputSignal ? GlobalKind::InputSignal : GlobalKind::OutputSignal;
        auto found = impl.index(global.id);
        if (found < 0)
        {
            auto slot = Slot{};
            slot.id = global.id;
            slot.kind = wanted;
            slot.type = global.type;
            slot.width = globalTypeWidth(global.type);
            slot.name = global.name;
            std::copy(global.initial.begin(), global.initial.end(), slot.initial.begin());
            found = impl.add(std::move(slot));
        }
        const auto& slot = impl.slots[static_cast<std::size_t>(found)];
        if (slot.kind == wanted && slot.type == global.type)
        {
            binding.slot = found;
            continue;
        }
        binding.slot = -1;
        ++ports->mismatches;
        ++impl.mismatches;
        if (restore && binding.written)
        {
            (void)ports->writeProperty(ports->ports[global.port], global.initial.data(), global.initial.size());
            binding.written = false;
        }
    }
}

void GlobalGameIoReader::leave(SpawnableHost& host, bool movesOn) noexcept
{
    const auto found = std::find_if(links_.begin(), links_.end(), [&](const Link& link) { return link.host == &host; });
    if (found == links_.end()) return;
    restore(*found);
    if (found->seen != valuesRevision_) --behind_;
    if (!found->held.empty()) held_.fetch_sub(1, std::memory_order_relaxed);
    if (found != links_.end() - 1) *found = std::move(links_.back());
    links_.pop_back();
    if (auto* ports = host.globalPorts())
    {
        ports->discard();
        ports->sent = nullptr;
        ports->reader = nullptr;
    }
    if (movesOn) return;
    const auto lock = std::lock_guard<std::mutex>(store->impl_->mutex);
    for (auto& event : store->impl_->sent)
    {
        if (event.host != &host) continue;
        event.host = nullptr;
        event.sender = 0;
    }
}

// The package's own values, for a host that no longer reads this store.
void GlobalGameIoReader::restore(Link& link) noexcept
{
    auto* ports = link.host->globalPorts();
    if (!ports) return;
    const auto& globals = link.host->impl_->packageData.globals;
    for (auto& binding : link.bindings)
    {
        if (!binding.written) continue;
        const auto& global = globals[binding.global];
        (void)ports->writeProperty(ports->ports[global.port], global.initial.data(), global.initial.size());
        binding.written = false;
    }
}

// What the game did since the last advance. The lock is held for the copy only.
void GlobalGameIoReader::take()
{
    signals_.clear();
    auto& impl = *store->impl_;
    if (impl.revision.load(std::memory_order_acquire) == taken_) return;
    auto rebind = false;
    {
        const auto lock = std::lock_guard<std::mutex>(impl.mutex);
        std::rotate(inbox.begin(), inbox.begin() + static_cast<std::ptrdiff_t>(oldest), inbox.end());
        oldest = 0;
        signals_.swap(inbox);
        values_.resize(impl.slots.size());
        auto changed = false;
        for (auto index = std::size_t{}; index < values_.size(); ++index)
        {
            const auto& slot = impl.slots[index];
            if (slot.kind != GlobalKind::InputProperty || slot.revision <= taken_) continue;
            auto& value = values_[index];
            value.revision = valuesRevision_ + 1;
            value.has = slot.set || slot.listed;
            value.lanes = slot.set ? slot.value : slot.initial;
            changed = true;
        }
        if (changed)
        {
            ++valuesRevision_;
            behind_ = links_.size();
        }
        taken_ = impl.revision.load(std::memory_order_relaxed);
        rebind = layout_ != impl.layout;
        layout_ = impl.layout;
    }
    if (!rebind) return;
    for (auto& link : links_) bind(link, true);
}

void GlobalGameIoReader::write(Link& link) noexcept
{
    auto* ports = link.host->globalPorts();
    if (!ports) return;
    const auto& globals = link.host->impl_->packageData.globals;
    for (auto& binding : link.bindings)
    {
        if (binding.slot < 0) continue;
        const auto& value = values_[static_cast<std::size_t>(binding.slot)];
        if (value.revision <= link.seen || (!value.has && !binding.written)) continue;
        const auto& global = globals[binding.global];
        (void)ports->writeProperty(ports->ports[global.port], value.has ? value.lanes.data() : global.initial.data(),
                                   global.initial.size());
        binding.written = value.has;
    }
}

// Under the store's mutex, with room for one more.
void GlobalGameIoReader::hear(const Fired& signal) noexcept
{
    if (inbox.size() < kLbMaxWaitingSignals)
    {
        inbox.push_back(signal);
        return;
    }
    inbox[oldest] = signal;
    oldest = (oldest + 1) % inbox.size();
    store->impl_->droppedSignals.fetch_add(1, std::memory_order_relaxed);
}

void GlobalGameIoReader::skip() noexcept
{
    const auto lock = std::lock_guard<std::mutex>(store->impl_->mutex);
    inbox.clear();
    oldest = 0;
}

void GlobalGameIoReader::fire(Link& link, bool fresh) noexcept
{
    const auto had = !link.held.empty();
    if (!had && (!fresh || signals_.empty())) return;
    const auto& globals = link.host->impl_->packageData.globals;
    // False: the effect has to wait with this one.
    const auto deliver = [&](const Fired& signal) {
        for (const auto& binding : link.bindings)
        {
            if (binding.slot != static_cast<std::int32_t>(signal.slot)) continue;
            if (signal.type != globals[binding.global].type) return true; // the list gave it another type since the call
            if (link.host->impl_->pendingPump) return false; // the last Signal is not done until its events are read
            try
            {
                // A failure is the effect's own (SpawnableHost records it), as with a Signal of its own ports.
                const auto result = link.host->fireGameSignalImpl(NameId{}, signal.width ? signal.values.data() : nullptr,
                                                                  signal.width, globals[binding.global].port);
                if (result == Result::QueueRejected && !link.host->impl_->pendingPump) return false; // too many values
            }
            catch (...)
            {
            }
            return true;
        }
        return true;
    };
    auto done = std::size_t{};
    while (done < link.held.size() && deliver(link.held[done])) ++done;
    link.held.erase(link.held.begin(), link.held.begin() + static_cast<std::ptrdiff_t>(done));
    if (fresh)
        for (const auto& signal : signals_)
        {
            if (signal.revision <= link.heard) continue;
            if (link.held.empty() && deliver(signal)) continue;
            try
            {
                link.held.push_back(signal);
            }
            catch (...)
            {
                store->impl_->droppedSignals.fetch_add(1, std::memory_order_relaxed);
            }
        }
    if (link.held.size() > kLbMaxWaitingSignals)
    {
        const auto over = link.held.size() - kLbMaxWaitingSignals;
        link.held.erase(link.held.begin(), link.held.begin() + static_cast<std::ptrdiff_t>(over));
        store->impl_->droppedSignals.fetch_add(over, std::memory_order_relaxed);
    }
    if (!link.held.empty() && !had) held_.fetch_add(1, std::memory_order_relaxed);
    if (link.held.empty() && had) held_.fetch_sub(1, std::memory_order_relaxed);
}

void GlobalGameIoReader::consume(std::size_t index) noexcept
{
    const auto& work = work_[index];
    if (work.link->seen != valuesRevision_) write(*work.link);
    if (!work.started) return;
    // Sent just before the first step: with the Output Properties of its end, which has the values written above.
    auto* properties = work.link->host->impl_->signalProperties();
    if (properties) properties->joins = true;
    fire(*work.link, true);
    if (properties) properties->joins = false;
}

void GlobalGameIoReader::begin(SpawnableHost* const* sorted, std::size_t count, const Threads& threads,
                               const EffectFrame* frames, const std::uint8_t* resting)
{
    work_.clear();
    if (auto& impl = *store->impl_; impl.propertyBlocks.load(std::memory_order_relaxed))
    {
        const auto lock = std::lock_guard<std::mutex>(impl.mutex);
        impl.releaseProperties(this);
    }
    take();
    const auto quiet = signals_.empty() && !held_.load(std::memory_order_relaxed);
    if (links_.empty() || (!behind_ && quiet)) return;
    resting_.clear();
    if (frames)
    {
        for (auto index = std::size_t{}; index < count; ++index)
            if (resting[index]) resting_.push_back(frames[index].host);
        std::sort(resting_.begin(), resting_.end(), std::less<const SpawnableHost*>{});
    }
    auto workerSafe = true;
    work_.reserve(links_.size());
    for (auto& link : links_)
    {
        if (link.seen == valuesRevision_ && signals_.empty() && link.held.empty()) continue;
        const auto& host = *link.host->impl_;
        if (host.gameFrozen || !std::binary_search(sorted, sorted + count, link.host, std::less<SpawnableHost*>{})) continue;
        if (std::binary_search(resting_.begin(), resting_.end(), link.host, std::less<const SpawnableHost*>{})) continue;
        work_.push_back({&link, host.started});
        workerSafe = workerSafe && (quiet || link.host->supportsWorkerExecution());
    }
    if (threads.parallel() && workerSafe && work_.size() >= kLbMinimumParallelGlobals)
    {
        struct Lanes final {
            GlobalGameIoReader* reader;
            std::size_t lanes;
        } lanes{this, threads.lanes};
        parallelFor(threads, threads.lanes, [](void* context, std::uint32_t lane) noexcept {
            const auto& own = *static_cast<Lanes*>(context);
            const auto size = own.reader->work_.size();
            for (auto index = size * lane / own.lanes; index < size * (lane + 1) / own.lanes; ++index) own.reader->consume(index);
        }, &lanes);
    }
    else
        for (auto index = std::size_t{}; index < work_.size(); ++index) consume(index);
    for (const auto& work : work_)
    {
        if (work.link->seen == valuesRevision_) continue;
        work.link->seen = valuesRevision_;
        --behind_;
    }
}

void GlobalGameIoReader::collect(SpawnableHost& host)
{
    auto* ports = host.globalPorts();
    if (!ports || ports->sent != &sent_ || ports->waiting.empty()) return;
    if (host.impl_->signalProperties()) collectProperties(host, ports->waiting);
    for (auto& event : ports->waiting)
    {
        event.host = &host;
        event.effect = host.impl_->play.id;
    }
    collected_.insert(collected_.end(), ports->waiting.begin(), ports->waiting.end());
    ports->discard();
}

// Copies each snapshot that the events of a host have once, and gives the events its place in collectedProperties_.
void GlobalGameIoReader::collectProperties(SpawnableHost& host, std::vector<GlobalSignalEvent>& events)
{
    const auto& from = *host.impl_->signalProperties();
    if (from.isOpen()) (void)host.impl_->closeSignalStep(); // the advance was refused, or had no step
    auto& to = collectedProperties_;
    copied_.assign(from.next() - from.first(), 0u);
    for (auto& event : events)
    {
        const auto* snapshot = from.find(event.properties);
        if (!snapshot) continue; // none, or over the effect's limit
        auto& number = copied_[event.properties - from.first()];
        if (!number)
        {
            const auto& layout = from.layouts[snapshot->sender.layout];
            const auto* lanes = from.lanes(*snapshot);
            to.snapshots.push_back({layout, to.lanes.size()});
            to.lanes.insert(to.lanes.end(), lanes, lanes + layout->lanes);
            number = static_cast<std::uint32_t>(to.snapshots.size());
        }
        event.properties = number;
    }
}

void GlobalGameIoReader::end(const EffectFrame* frames, std::size_t count)
{
    for (const auto& work : work_)
        if (work.link->host->impl_->started) fire(*work.link, !work.started);
    work_.clear();
    signals_.clear();
    if (!sent_.load(std::memory_order_relaxed)) return;
    collected_.clear();
    for (auto index = std::size_t{}; index < count; ++index) collect(*frames[index].host);
    // Sent by a call of the game to an effect that was not advanced this time.
    if (sent_.load(std::memory_order_relaxed))
        for (const auto& link : links_) collect(*link.host);
    hand();
}

void GlobalGameIoReader::flush(SpawnableHost& host)
{
    collected_.clear();
    collect(host);
    if (!collected_.empty()) hand();
}

void GlobalGameIoReader::hand()
{
    auto& impl = *store->impl_;
    const auto lock = std::lock_guard<std::mutex>(impl.mutex);
    collectedProperties_.reader = this;
    impl.takeProperties(collectedProperties_, collected_);
    impl.sent.insert(impl.sent.end(), collected_.begin(), collected_.end());
    impl.mostSent = std::max(impl.mostSent, impl.sent.size());
}

} // namespace liberafx
