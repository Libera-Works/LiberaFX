// The State Signal and the ID of a Play (#352, docs/design/sound.md §2).
#include "liberafx/engine/Host/LbStateSignals.h"
#include "LbNamedIoInternal.h"
#include "LbSpawnableHostInternal.h"

#include <algorithm>
#include <new>

namespace liberafx {
namespace spawnable_host_detail {

auto PlayRecord::nextId() noexcept -> std::uint64_t
{
    static auto last = std::atomic<std::uint64_t>{0}; // hosts are also prepared on other threads
    return last.fetch_add(1, std::memory_order_relaxed) + 1;
}

} // namespace spawnable_host_detail

// ---- The game's side ----

auto StateSignals::create(std::shared_ptr<StateSignals>& out) noexcept -> Result
{
    out.reset();
    try
    {
        out.reset(new StateSignals());
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

void StateSignals::Queue::clear() noexcept
{
    items.clear();
    head = end = 0;
}

void StateSignals::setHeard(bool heard) noexcept
{
    heard_.store(heard, std::memory_order_relaxed);
    if (heard) return;
    states_.clear();
    gones_.clear();
}

auto StateSignals::entryOf(std::uint64_t effect) noexcept -> Entry*
{
    const auto at = std::lower_bound(entries_.begin(), entries_.end(), effect,
                                     [](const Entry& entry, std::uint64_t id) { return entry.effect < id; });
    return at != entries_.end() && at->effect == effect && at->host ? &*at : nullptr;
}

auto StateSignals::find(std::uint64_t effect) const noexcept -> SpawnableHost*
{
    const auto* entry = const_cast<StateSignals*>(this)->entryOf(effect);
    return entry && entry->host->impl_->endReason() == GoneReason::OwnerGone ? entry->host : nullptr;
}

void StateSignals::makeRoom(std::size_t more)
{
    const auto needed = gones_.items.size() + entries_.size() + more;
    if (needed > gones_.items.capacity()) gones_.items.reserve(std::max(needed, gones_.items.capacity() * 2));
}

void StateSignals::compact() noexcept
{
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [](const Entry& entry) { return !entry.host; }), entries_.end());
    left_ = 0;
}

auto StateSignals::join(SpawnableHost& host) noexcept -> Result
{
    if (left_ * 2 > entries_.size()) compact();
    try
    {
        makeRoom(1);
        const auto id = host.effectId();
        const auto at = std::upper_bound(entries_.begin(), entries_.end(), id,
                                         [](std::uint64_t value, const Entry& entry) { return value < entry.effect; });
        entries_.insert(at, Entry{id, &host});
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

void StateSignals::leave(SpawnableHost& host, GoneReason reason) noexcept
{
    if (auto* entry = entryOf(host.effectId())) leave(*entry, reason);
}

void StateSignals::leave(Entry& entry, GoneReason reason) noexcept
{
    // There is room (makeRoom): it must really arrive.
    if (heard() && reason != GoneReason::None) gones_.items.push_back({entry.effect, 0, StateSignalType::Gone, reason});
    entry.host = nullptr;
    ++left_;
}

auto StateSignals::collect() noexcept -> Result
{
    if (left_) compact();
    if (!heard()) return Result::Ok;
    auto result = Result::Ok;
    try
    {
        const auto tell = [&](const Entry& entry, bool& told, bool now, StateSignalType on, StateSignalType off) {
            if (told == now) return;
            states_.items.push_back({entry.effect, 0, now ? on : off, GoneReason::None});
            told = now;
        };
        for (auto& entry : entries_)
        {
            auto& host = *entry.host->impl_;
            if (host.operationActive) continue; // a debugger holds it in the middle of a call
            if (const auto reason = host.endReason(); reason != GoneReason::OwnerGone) // over, and the game still has the host
            {
                leave(entry, reason);
                continue;
            }
            tell(entry, entry.hidden, host.gameHidden || entry.host->budgetHidden() || host.play.ownerHidden, StateSignalType::Hidden, StateSignalType::Shown);
            tell(entry, entry.paused, host.gameFrozen || host.play.paused, StateSignalType::Paused, StateSignalType::Resumed);
            auto& gone = host.play.gone;
            if (gone.empty()) continue;
            makeRoom(gone.size());
            for (const auto& instance : gone)
                gones_.items.push_back({entry.effect, instance.scopeTag, StateSignalType::Gone, instance.reason});
            gone.clear();
        }
    }
    catch (...)
    {
        result = Result::InsufficientWork;
    }
    states_.end = states_.items.size();
    gones_.end = gones_.items.size();
    return result;
}

auto StateSignals::next(Queue& queue, StateSignal& out) noexcept -> bool
{
    while (queue.head < queue.end)
    {
        out = queue.items[queue.head++];
        if (queue.head == queue.items.size()) queue.clear();
        // A handler may have ended the effect since: then its own Gone, in the next frame, says it all.
        if ((out.type == StateSignalType::Gone && !out.instance) || find(out.effect)) return true;
    }
    return false;
}

auto StateSignals::nextState(StateSignal& out) noexcept -> bool { return next(states_, out); }
auto StateSignals::nextGone(StateSignal& out) noexcept -> bool { return next(gones_, out); }

// ---- The effect's side ----

auto SpawnableHost::effectId() const noexcept -> std::uint64_t { return impl_->play.id; }

auto SpawnableHost::setStateSignals(std::shared_ptr<StateSignals> signals) noexcept -> Result
{
    auto& play = impl_->play;
    if (impl_->operationActive) return Result::Busy;
    if (play.signals == signals || impl_->options.rehearsal) return Result::Ok;
    if (signals)
        if (const auto result = signals->join(*this); result != Result::Ok) return result;
    if (play.signals) play.signals->leave(*this, GoneReason::None);
    play.signals = std::move(signals);
    return Result::Ok;
}

void SpawnableHost::setOwnerHidden(bool hidden) noexcept { impl_->play.ownerHidden = hidden; }
void SpawnableHost::setPaused(bool paused) noexcept
{
    impl_->resumed = impl_->resumed || (impl_->play.paused && !paused);
    impl_->play.paused = paused;
}

void SpawnableHost::endPlay(GoneReason reason) noexcept
{
    auto& play = impl_->play;
    const auto known = impl_->endReason();
    if (play.signals) play.signals->leave(*this, known == GoneReason::OwnerGone ? reason : known);
    play.signals.reset();
    play.gone.clear();
}

auto SpawnableHost::sender() const noexcept -> std::uint64_t { return impl_->play.sender; }

// OwnerGone also stands for an effect that still runs: who takes it away now does so without an end.
auto SpawnableHost::Impl::endReason() const noexcept -> GoneReason
{
    return rootScope.stopped ? GoneReason::Stopped : rootScope.finished ? GoneReason::Ended
        : failure != Result::Ok ? GoneReason::Failed : GoneReason::OwnerGone;
}

// The Signal that runs in the owner's graph from now on came from this instance; 0: it is over.
void SpawnableHost::Impl::passSender(TemplateState* owner, std::uint64_t scopeTag) noexcept
{
    if (owner)
        owner->pool->setSignalSender(scopeTag);
    else if (gameIo)
    {
        gameIo->impl_->sendingInstance = scopeTag;
        gameIo->impl_->instanceSent = false;
    }
}

// The game got a Signal with this number, so it will be told when the instance is gone.
auto SpawnableHost::Impl::markSender(std::uint64_t scopeTag) noexcept -> Result
{
    if (!scopeTag || !play.signals) return Result::Ok;
    auto* state = static_cast<TemplateState*>(nullptr);
    auto* instance = static_cast<InstanceInfo*>(nullptr);
    const auto runs = findScope(scopeTag, state, instance);
    if (runs && instance->sent) return Result::Ok;
    try
    {
        const auto needed = play.gone.size() + play.senders + 1;
        if (needed > play.gone.capacity()) play.gone.reserve(std::max(needed, play.gone.capacity() * 2));
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
    if (runs)
    {
        instance->sent = true;
        ++play.senders;
    }
    // It ended while its Signal was on the way through the group around it.
    else if (play.signals->heard() && std::none_of(play.gone.begin(), play.gone.end(), [&](const auto& item) { return item.scopeTag == scopeTag; }))
        play.gone.push_back({scopeTag, GoneReason::Ended});
    return Result::Ok;
}

void SpawnableHost::Impl::tellGone(const InstanceInfo& instance, GoneReason reason) noexcept
{
    if (!instance.sent) return;
    --play.senders;
    if (play.signals && play.signals->heard()) play.gone.push_back({instance.scopeTag, reason}); // markSender made room
}

} // namespace liberafx
