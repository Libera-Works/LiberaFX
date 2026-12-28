// The list of events of a running game (LbStage.h).
#include "LbSpawnableHostInternal.h"
#include "LbStageInternal.h"

#include <algorithm>
#include <utility>

namespace liberafx {
using namespace stage_detail;

namespace {
auto wholeEffect(const SpawnableHostEvent& event) noexcept -> bool
{
    static constexpr std::uint8_t kLbNoContainer[16]{};
    return event.instanceId == 0 && std::memcmp(event.containerId, kLbNoContainer, 16) == 0;
}
} // namespace

auto Stage::Impl::isDropped(std::uint64_t effect) const noexcept -> bool
{
    return std::find(dropped.begin(), dropped.end(), effect) != dropped.end();
}

auto Stage::Impl::find(std::uint64_t id) const noexcept -> Player*
{
    const auto found = players.find(id);
    return found == players.end() ? nullptr : found->second;
}

void Stage::Impl::gatherLives(Player& player, SpawnableHost& host, std::uint32_t play)
{
    const auto heard = (player.heard_ & stageEventBit(StageEventKind::Instance)) != 0;
    const auto found = slots.find(&player);
    auto event = SpawnableHostEvent{};
    while (host.popEvent(event))
    {
        if (event.kind == SpawnableHostEventKind::ForceTerminated && !wholeEffect(event))
        {
            auto& item = forced.emplace_back();
            item.player = &player;
            item.play = play;
            std::memcpy(item.scope.containerId, event.containerId, 16);
            item.scope.instanceId = event.instanceId;
        }
        if (heard)
        {
            lives.push_back(event);
            gathered.push_back({StageEventKind::Instance, 0, player.id_, player.user_, host.effectId(), player.order_, play, lives.size() - 1});
        }
        if (found == slots.end() || wholeEffect(event) || event.kind == SpawnableHostEventKind::Signal) continue;
        auto& scopes = found->second;
        const auto slot = scopes.find(event.containerId, event.instanceId);
        if (event.kind == SpawnableHostEventKind::Spawn)
        {
            if (slot != ScopeSlots::kLbNoSlot) continue;
            const auto fresh = scopes.add(event.containerId, event.instanceId);
            scopes[fresh].batch = batch;
            scopes[fresh].change = changes.size();
            changes.push_back({&player, player.user_, play, fresh, true, event});
        }
        else if (slot != ScopeSlots::kLbNoSlot)
        {
            if (scopes[slot].batch == batch) changes[scopes[slot].change].player = nullptr; // the engine never saw it
            else changes.push_back({&player, player.user_, play, slot, false, event});
            scopes.remove(slot);
        }
    }
}

void Stage::Impl::gather(Player& player, SpawnableHost& host, std::uint32_t play)
{
    const auto waits = host.deliveries();
    if (waits & kLbDeliveryEvents) gatherLives(player, host, play);
    if (!(waits & kLbDeliveryGameIo)) return;
    auto payload = WaitingSignal{};
    while (host.popGameIoEvent(payload.event))
    {
        const auto kind = payload.event.kind == NamedIoKind::OutputSignal ? StageEventKind::Signal : StageEventKind::Property;
        if (!(player.heard_ & stageEventBit(kind))) continue;
        payload.host = &host;
        signals.push_back(payload);
        gathered.push_back({kind, 0, player.id_, player.user_, payload.event.effect, player.order_, play, signals.size() - 1});
    }
}

// The host is about to advance again: what its waiting Signals say of its Output Properties is copied.
void Stage::Impl::keepProperties(std::size_t from, SpawnableHost& host)
{
    const auto* store = host.impl_->signalProperties();
    if (!store) return;
    for (auto index = from; index < signals.size(); ++index)
    {
        auto& payload = signals[index];
        if (payload.host != &host || payload.layout || payload.event.kind != NamedIoKind::OutputSignal) continue;
        const auto* snapshot = store->find(payload.event.properties);
        if (!snapshot) continue;
        const auto& layout = store->layouts[snapshot->sender.layout];
        const auto* lanes = store->lanes(*snapshot);
        payload.lane = keptLanes.size();
        keptLanes.insert(keptLanes.end(), lanes, lanes + layout->lanes);
        payload.layout = layout;
    }
}

void Stage::Impl::keepWaitingProperties()
{
    const auto current = inHandler && currentKind == StageEventKind::Signal; // a step by hand in its handler
    if (allTold() && !current) return;
    for (auto index = stepBegin; index < items.size(); ++index)
        if (items[index].player) keepProperties(0, *items[index].host);
    if (current) currentSignal = signals[currentPayload];
}

auto Stage::gather(Player& player) noexcept -> Result
{
    auto& stage = *impl_;
    if (!stage.takesCalls()) return Result::Busy;
    if (player.stage_.get() != this) return Result::InvalidArgument;
    if (!player.held_ || !player.host()) return Result::NotReady;
    auto& host = *player.host();
    if (host.impl_->operationActive) return Result::Busy;
    try
    {
        const auto from = stage.signals.size();
        stage.gather(player, host, player.play_);
        stage.keepProperties(from, host); // its next step may come before they are told
        (void)host.handOverGlobalSignals();
        if (host.rootFinished()) stage.heldEnds.push_back(player.id_);
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
    player.followHost();
    if (host.stopped()) player.closePlay(PlayState::Finished, FinishReason::Stopped, Result::Ok, true);
    return Result::Ok;
}

void Stage::Impl::collectStates()
{
    if (!options.signals) return;
    (void)options.signals->collect(); // no memory: what is missing comes with the next frame
    auto signal = StateSignal{};
    const auto add = [&] {
        const auto found = effects.find(signal.effect);
        const auto entry = found == effects.end() ? EffectEntry{} : found->second;
        stateRecords.push_back(signal);
        queue.push_back({StageEventKind::State, 0, entry.player, entry.user, signal.effect, entry.order, entry.play, stateRecords.size() - 1});
    };
    while (options.signals->nextState(signal)) add();
    while (options.signals->nextGone(signal)) states.push_back(signal);
}

// The end of plays: Error, Gone, Finished of each, in the order in which they began. late: also single instances that are gone;
// before the frame their Signals may still wait.
void Stage::Impl::collectEnds(bool late)
{
    const auto from = queue.size();
    if (!late && options.signals)
    {
        // Hidden and Paused wait in the store for collectStates: only the Gone is taken here.
        (void)options.signals->collect();
        auto signal = StateSignal{};
        while (options.signals->nextGone(signal)) states.push_back(signal);
    }
    auto left = std::size_t{};
    for (const auto& signal : states)
    {
        const auto found = effects.find(signal.effect);
        const auto entry = found == effects.end() ? EffectEntry{} : found->second;
        // finish(0) ends an effect inside the call: its Signals and its end come with the frame that it is in.
        const auto notClosed = found != effects.end() && !signal.instance && !entry.over;
        if ((signal.instance && !late) || entry.later || notClosed)
        {
            states[left++] = signal;
            continue;
        }
        stateRecords.push_back(signal);
        queue.push_back({StageEventKind::State, static_cast<std::uint8_t>(signal.instance ? 2 : 3), entry.player, entry.user, signal.effect,
                         entry.order, entry.play, stateRecords.size() - 1});
    }
    states.resize(left);
    for (auto entry = effects.begin(); entry != effects.end();)
        entry = entry->second.over && !entry->second.later ? effects.erase(entry) : std::next(entry);
    left = 0;
    for (auto index = std::size_t{}; index < ends.size(); ++index)
    {
        if (ends[index].later)
        {
            if (left != index) ends[left] = std::move(ends[index]);
            ++left;
            continue;
        }
        auto& end = told.emplace_back(std::move(ends[index]));
        const auto add = [&](StageEventKind kind, std::uint8_t phase) {
            queue.push_back({kind, phase, end.player, end.user, end.effect, end.order, end.play, told.size() - 1});
        };
        if (end.reason == FinishReason::Failed) add(StageEventKind::Error, 1);
        add(StageEventKind::Finished, 4);
    }
    ends.resize(left);
    std::stable_sort(queue.begin() + static_cast<std::ptrdiff_t>(from), queue.end(), [](const Record& a, const Record& b) {
        return a.order != b.order ? a.order < b.order : a.phase < b.phase;
    });
}

// The plays of this frame that are over.
template<class Over> void Stage::Impl::eachEnded(const Over& over)
{
    for (const auto& item : items)
        if (item.player && item.player->play_ == item.play && item.player->host() == item.host && item.player->over()) over(*item.player);
    for (const auto id : heldEnds)
        if (auto* player = find(id); player && player->over()) over(*player);
}

// What a handler has made an effect send before it ended it in the same frame. Once for each play: a handler of these Signals
// cannot keep the frame open.
auto Stage::Impl::gatherLast() -> bool
{
    eachEnded([&](Player& player) {
        if (player.host()->stopped()) // a handler forced the whole effect: as between two frames
        {
            if (!player.open_) return;
            gather(player, *player.host(), player.play_); // for its scopes; the game is not told of what is dropped
            const auto later = std::exchange(inEnd, false);
            player.closePlay(PlayState::Finished, FinishReason::Stopped, Result::Ok, true);
            inEnd = later;
            return;
        }
        if (player.lastRound_ == player.play_ || !(player.host()->deliveries() & (kLbDeliveryEvents | kLbDeliveryGameIo))) return;
        player.lastRound_ = player.play_;
        gather(player, *player.host(), player.play_);
    });
    if (gathered.empty()) return false;
    std::stable_sort(gathered.begin(), gathered.end(), [](const Record& a, const Record& b) { return a.order < b.order; });
    return true;
}

// Once the Signals of these plays are told. withGlobals: the global ones can still be told in this frame. Without: a play that a
// handler ended too late for this frame, and whose Signals wait, stays for the next one.
void Stage::Impl::closeEnded(bool withGlobals) noexcept
{
    eachEnded([&](Player& player) {
        if (player.host()->stopped())
        {
            if (!player.open_) return;
            try { endsLeft.push_back(player.id_); } // too late for this frame: gatherLast of the next one ends it
            catch (...) { player.closePlay(PlayState::Finished, FinishReason::Stopped, Result::Ok, true); }
            return;
        }
        if (withGlobals) (void)player.host()->handOverGlobalSignals(); // #290: what a handler made it send at the very end
        else if (player.endWaited_ != player.play_ && !player.leaving_ && (player.host()->deliveries() & (kLbDeliveryGameIo | kLbDeliveryGlobals)))
        {
            player.endWaited_ = player.play_;
            try
            {
                endsLeft.push_back(player.id_);
                return;
            }
            catch (...) {} // no memory: it ends without them
        }
        const auto later = std::exchange(inEnd, false);
        player.closePlay(PlayState::Finished, FinishReason::Ended, Result::Ok, false);
        inEnd = later;
    });
    heldEnds.clear();
    heldEnds.swap(endsLeft);
}

auto Stage::Impl::give(const Record& record, StageEvent& out) -> bool
{
    out = {};
    out.kind = currentKind = record.kind;
    auto* player = find(record.player);
    out.player = player;
    out.user = record.user;
    out.effect = record.effect;
    out.play = record.play;
    switch (record.kind)
    {
    case StageEventKind::State:
    {
        const auto& signal = stateRecords[record.payload];
        // A handler may have ended the effect since: then its own Gone says it all.
        if ((signal.type != StateSignalType::Gone || signal.instance) && !options.signals->find(signal.effect)) return false;
        out.state = signal.type;
        out.gone = signal.reason;
        out.instance = signal.instance;
        return true;
    }
    case StageEventKind::Instance:
        if (!player || player->leaving_ || isDropped(record.effect)) return false;
        currentLife = lives[record.payload];
        out.instance = currentLife.instanceId;
        out.lifecycle = &currentLife;
        return true;
    case StageEventKind::Signal:
    case StageEventKind::Property:
    {
        if (!player || player->leaving_ || isDropped(record.effect)) return false;
        const auto& payload = signals[record.payload];
        const auto& sender = payload.event.identity;
        if (sender.instanceId)
        {
            // A handler has forced this instance: that takes back what it has sent.
            if (player->host() == payload.host && (payload.host->deliveries() & kLbDeliveryEvents)) gatherLives(*player, *payload.host, record.play);
            for (const auto& item : forced)
                if (item.player == player && item.play == record.play && item.scope.instanceId == sender.instanceId &&
                    std::memcmp(item.scope.containerId, sender.containerId, 16) == 0)
                    return false;
        }
        currentPayload = record.payload;
        currentSignal = signals[currentPayload];
        out.instance = currentSignal.event.instance;
        out.signal = &currentSignal.event;
        out.host = currentSignal.host;
        return true;
    }
    case StageEventKind::Error:
    case StageEventKind::Finished:
    {
        if (!player || player->leaving_ || !(player->heard_ & stageEventBit(record.kind))) return false;
        const auto& end = told[record.payload];
        out.result = end.result;
        out.finish = end.reason;
        out.playsAgain = player->play_ != record.play;
        currentMessage = end.message;
        out.message = currentMessage.c_str();
        return true;
    }
    default: return false;
    }
}

auto Stage::nextEvent(StageEvent& out) noexcept -> bool
{
    auto& stage = *impl_;
    if (!stage.takesCalls() || !stage.open) return false;
    stage.drawing = false;
    if (stage.depth > 1) return false;
    stage.inHandler = stage.inEnd = false;
    try
    {
        for (;;)
        {
            while (stage.head < stage.queue.size())
            {
                const auto record = stage.queue[stage.head++];
                if (!stage.give(record, out)) continue;
                stage.inHandler = true;
                stage.inEnd = record.phase != 0;
                return true;
            }
            if (stage.telling == Impl::Telling::Before)
            {
                stage.telling = Impl::Telling::Effects;
                stage.collectStates();
                continue;
            }
            if (!stage.gathered.empty())
            {
                stage.queue.insert(stage.queue.end(), stage.gathered.begin(), stage.gathered.end());
                stage.gathered.clear();
                continue;
            }
            const auto global = [&] {
                while (stage.options.globals && stage.options.globals->nextSignal(stage.currentGlobal))
                {
                    const auto found = stage.effects.find(stage.currentGlobal.effect);
                    auto* player = found == stage.effects.end() ? nullptr : stage.find(found->second.player);
                    if (stage.isDropped(stage.currentGlobal.effect) ||
                        (player && player->leaving_)) continue;
                    out = {};
                    out.kind = stage.currentKind = StageEventKind::GlobalSignal;
                    out.effect = stage.currentGlobal.effect;
                    out.instance = stage.currentGlobal.instance;
                    out.global = &stage.currentGlobal;
                    if (found != stage.effects.end())
                    {
                        out.player = player;
                        out.user = found->second.user;
                        out.play = found->second.play;
                    }
                    return true;
                }
                return false;
            };
            if (stage.telling == Impl::Telling::Ends) return false;
            stage.inHandler = global();
            if (!stage.inHandler)
            {
                if (stage.gatherLast()) continue;
                stage.closeEnded(true);
                stage.inHandler = global();
            }
            if (stage.inHandler) return true;
            stage.telling = Impl::Telling::Ends;
            stage.dropped.clear();
            if (stage.options.signals)
            {
                (void)stage.options.signals->collect();
                auto signal = StateSignal{};
                while (stage.options.signals->nextGone(signal)) stage.states.push_back(signal);
            }
            stage.collectEnds(true);
        }
    }
    catch (...)
    {
        return false; // no memory: what waits comes with the next frame
    }
}

auto Stage::eventProperty(NameId name, double values[16], std::uint8_t& width, EventPropertyPort* port) const noexcept -> Result
{
    const auto& stage = *impl_;
    width = 0;
    if (!stage.takesCalls()) return Result::Busy;
    if (stage.currentKind == StageEventKind::GlobalSignal)
        return stage.options.globals->signalProperty(stage.currentGlobal, name, values, width, port);
    if (stage.currentKind != StageEventKind::Signal || !stage.currentSignal.host) return Result::InvalidArgument;
    const auto& current = stage.currentSignal;
    if (current.layout) return current.layout->read(name, stage.keptLanes.data() + current.lane, values, width, port);
    return current.host->eventProperty(current.event, name, values, width, port);
}

} // namespace liberafx
