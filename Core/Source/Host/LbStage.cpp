// The frame of a running game (LbStage.h).
#include "LbSpawnableHostInternal.h"
#include "LbStageInternal.h"

#include "liberafx/engine/Host/LbFrameInputs.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace liberafx {
using namespace stage_detail;

Stage::Stage(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
Stage::~Stage() = default;

auto Stage::create(const StageOptions& options, std::shared_ptr<Stage>& out) noexcept -> Result
{
    out.reset();
    try
    {
        auto impl = std::make_unique<Impl>();
        impl->options = options;
        out = std::shared_ptr<Stage>(new Stage(std::move(impl)));
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

auto Stage::advancing() const noexcept -> bool { return !impl_->takesCalls(); }

auto Stage::setGlobals(std::shared_ptr<GlobalGameIo> globals) noexcept -> Result
{
    if (!impl_->takesCalls()) return Result::Busy;
    impl_->options.globals = std::move(globals);
    return Result::Ok;
}

auto Stage::find(std::uint64_t effect) const noexcept -> Player*
{
    const auto found = impl_->effects.find(effect);
    return found == impl_->effects.end() || found->second.over ? nullptr : impl_->find(found->second.player);
}

auto Stage::add(EffectWorld& world, Player& player, const StageAdd& add) noexcept -> Result
{
    auto& stage = *impl_;
    if (!stage.takesCalls()) return Result::Busy;
    if (player.stage_.get() != this) return Result::InvalidArgument;
    auto* host = player.host();
    if (!host || player.held_ || player.added_ || (player.paused_ && !player.over())) return Result::NotReady;
    if (!std::isfinite(add.delta) || add.delta < 0 || !std::isfinite(add.timeScale) || add.timeScale < 0 ||
        !std::isfinite(player.elapsed_ + add.delta))
        return player.fail(Result::InvalidArgument, "The time of the frame or the time scale is not a number from 0 on");
    if (!host->supportsSharedExecution()) return Result::Busy; // a debugger
    if (host->timeSnapshot().timeScale != add.timeScale)
        if (const auto result = host->setTimeScale(add.timeScale); result != Result::Ok) return player.fail(result, nullptr);
    try { stage.added.push_back({&player, &world, add}); }
    catch (...) { return Result::InsufficientWork; }
    stage.added.back().values.delta = stage.frameLength(add.delta);
    player.added_ = true;
    return Result::Ok;
}

void Stage::Impl::freeRetired() noexcept
{
    if (!allTold()) return; // an event that waits may still ask for a property
    retired.erase(std::remove_if(retired.begin(), retired.end(),
                                 [this](const Retired& item) { return !item.world || item.world == world; }),
                  retired.end());
}

auto Stage::Impl::begin(EffectWorld& at, double delta) noexcept -> Result
{
    if (open) close();
    world = &at;
    worldDelta = delta;
    freeRetired();
    items.clear();
    stepBegin = 0;
    stepped = false;
    if (allTold())
    {
        queue.clear();
        head = 0;
        signals.clear();
        lives.clear();
        told.clear();
        stateRecords.clear();
        keptLanes.clear();
        forced.clear();
    }
    telling = Telling::Before;
    for (auto& end : ends) end.later = false;
    for (auto& entry : effects) entry.second.later = false;
    open = true;
    depth = 1;
    try { collectEnds(false); }
    catch (...) { return Result::InsufficientWork; }
    return Result::Ok;
}

void Stage::Impl::close() noexcept
{
    closeEnded(false);
    open = false;
    depth = 0;
    inEnd = inHandler = false;
    world = nullptr;
}

void Stage::Impl::sortNewItems() noexcept
{
    std::sort(items.begin() + static_cast<std::ptrdiff_t>(stepBegin), items.end(),
              [](const StageItem& a, const StageItem& b) { return a.player->order_ < b.player->order_; });
    for (auto index = stepBegin; index < items.size(); ++index)
    {
        auto& player = *items[index].player;
        player.itemBefore_ = player.item_ < stepBegin && items[player.item_].player == &player;
        player.item_ = index;
    }
}

auto Stage::beginFrame(EffectWorld& world, double worldDelta, StageItem*& items, std::size_t& count) noexcept -> Result
{
    auto& stage = *impl_;
    items = nullptr;
    count = 0;
    if (!stage.takesCalls()) return Result::Busy;
    if (!std::isfinite(worldDelta) || worldDelta < 0) return Result::InvalidArgument;
    if (const auto result = stage.begin(world, stage.frameLength(worldDelta)); result != Result::Ok) return result;
    try { stage.items.reserve(stage.added.size()); }
    catch (...) { return Result::InsufficientWork; }
    auto left = std::size_t{};
    for (const auto& added : stage.added)
    {
        auto* player = added.player;
        if (added.world != &world)
        {
            stage.added[left++] = added;
            continue;
        }
        player->added_ = false;
        if (!player->host() || player->held_ || (player->paused_ && !player->over())) continue; // the game has stopped it since
        const auto holds = player->paused_ || added.values.flags == kLbFrameHold; // paused and over: only its end is told
        const auto delta = holds ? 0 : added.values.delta;
        stage.items.push_back({player, player->user_, player->host(), ticks::add(player->elapsed_, delta), delta, Result::NotReady, player->play_,
                               holds ? kLbFrameHold : added.values.flags, added.values.scene});
    }
    stage.added.resize(left);
    stage.sortNewItems();
    items = stage.items.data();
    count = stage.items.size();
    stage.drawing = true;
    return Result::Ok;
}

auto Stage::beginStep(EffectWorld& world, Player* const* players, std::size_t playerCount, double delta, std::uint32_t flags,
                      StageItem*& items, std::size_t& count) noexcept -> Result
{
    auto& stage = *impl_;
    items = nullptr;
    count = 0;
    if (!stage.takesCalls()) return Result::Busy;
    if ((playerCount && !players) || !std::isfinite(delta) || delta < 0) return Result::InvalidArgument;
    for (auto i = std::size_t{}; i < playerCount; ++i)
    {
        if (!players[i] || players[i]->stage_.get() != this || std::find(players, players + i, players[i]) != players + i)
            return Result::InvalidArgument;
        if (!players[i]->host()) return Result::NotReady;
        if (players[i]->held_ || !players[i]->host()->supportsSharedExecution()) return Result::Busy;
    }
    delta = stage.frameLength(delta);
    // Drawing can call the game too (a node or component that is made): a step now would take the items away from the engine.
    if (stage.open && stage.drawing) return Result::Busy;
    // Inside a handler the frame that is told goes on.
    const auto inside = stage.open && stage.inHandler;
    if (inside)
    {
        if (&world != stage.world) return Result::Busy;
        stage.worldDelta = delta;
        ++stage.depth;
        stage.stepBegin = stage.items.size();
        stage.stepped = false;
    }
    else if (const auto result = stage.begin(world, delta); result != Result::Ok) return result;
    try
    {
        stage.items.reserve(stage.items.size() + playerCount);
        for (auto i = std::size_t{}; i < playerCount; ++i)
        {
            auto& player = *players[i];
            stage.items.push_back({&player, player.user_, player.host(), ticks::add(player.elapsed_, flags == kLbFrameHold ? 0 : delta),
                                   flags == kLbFrameHold ? 0 : delta, Result::NotReady, player.play_, flags, 0});
        }
    }
    catch (...)
    {
        if (inside) --stage.depth;
        return Result::InsufficientWork;
    }
    stage.sortNewItems();
    items = stage.items.data() + stage.stepBegin;
    count = playerCount;
    stage.drawing = true;
    return Result::Ok;
}

auto Stage::advance() noexcept -> Result
{
    auto& stage = *impl_;
    if (!stage.takesCalls()) return Result::Busy;
    if (!stage.open || !stage.world || stage.stepped) return Result::NotReady;
    struct Mark final {
        std::atomic<bool>& on;
        explicit Mark(std::atomic<bool>& flag) noexcept : on(flag) { on.store(true, std::memory_order_release); }
        ~Mark() { on.store(false, std::memory_order_release); }
    } mark{stage.advancing};
    try
    {
        stage.keepWaitingProperties();
        stage.frames.clear();
        stage.frameItems.clear();
        for (auto index = stage.stepBegin; index < stage.items.size(); ++index)
        {
            auto& item = stage.items[index];
            // The engine may have failed it while it wrote the inputs.
            if (!item.player || item.player->play_ != item.play || item.player->host() != item.host || !item.host->supportsSharedExecution()) continue;
            item.player->world_ = stage.world;
            stage.frames.push_back({item.host, item.time, item.delta, Result::NotReady, item.flags, item.scene});
            stage.frameItems.push_back(index);
        }
        if (stage.frames.empty())
        {
            stage.stepped = true;
            stage.world->passTime(stage.worldDelta);
            stage.world->skipGlobalSignals();
            return Result::Ok;
        }
        const auto together = std::min(stage.frames.size(), stage.world->stats().maximumEffects);
        if (const auto result = stage.world->advance(stage.frames.data(), together, stage.worldDelta); result != Result::Ok) return result;
        stage.stepped = true;
        for (auto index = together; index < stage.frames.size(); ++index)
        {
            auto& frame = stage.frames[index];
            frame.result = frame.flags == kLbFrameHold ? Result::Ok
                : frame.flags == kLbFrameAllSteps ? frame.host->advanceBy(frame.delta) : frame.host->advance(frame.time, frame.delta);
        }
        for (auto index = std::size_t{}; index < stage.frames.size(); ++index)
        {
            auto& item = stage.items[stage.frameItems[index]];
            item.result = stage.settle(item, stage.frames[index].result);
        }
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

// Takes out what the host has to tell, and moves the clock of the play or ends it.
auto Stage::Impl::settle(StageItem& item, Result result) -> Result
{
    auto& player = *item.player;
    auto& host = *item.host;
    for (auto attempt = 0; result == Result::QueueRejected && attempt < host::kLbQueueRejectedRetries; ++attempt)
    {
        const auto from = signals.size();
        gather(player, host, item.play);
        keepProperties(from, host);
        result = item.flags == kLbFrameAllSteps ? host.advanceBy(0) : host.advance(item.time, item.delta);
    }
    gather(player, host, item.play);
    if (result == Result::Busy) return result; // held by somebody else: it goes on with the next frame
    // A Force of the whole effect or a Stop with a tag, before this step or in it: over, and what waited is dropped.
    if (host.stopped() && (result == Result::Ok || result == Result::NotReady))
    {
        if (result == Result::Ok) player.elapsed_ = item.time;
        player.closePlay(PlayState::Finished, FinishReason::Stopped, Result::Ok, true);
        return Result::Ok;
    }
    if (result != Result::Ok)
    {
        player.failPlay(result, nullptr);
        return result;
    }
    player.elapsed_ = item.time;
    player.effectTime_ = host.timeSnapshot().effectTime;
    return result;
}

auto Stage::endFrame() noexcept -> Result
{
    auto& stage = *impl_;
    if (!stage.takesCalls()) return Result::Busy;
    if (!stage.open) return Result::NotReady;
    stage.drawing = false;
    if (stage.depth > 1) --stage.depth;
    else stage.close();
    return Result::Ok;
}

auto Stage::forgetWorld(const EffectWorld& world) noexcept -> Result
{
    auto& stage = *impl_;
    if (!stage.takesCalls()) return Result::Busy;
    if (stage.open && stage.world == &world) stage.close();
    stage.added.erase(std::remove_if(stage.added.begin(), stage.added.end(),
                                     [&](const Added& item) {
                                         if (item.world != &world) return false;
                                         item.player->added_ = false;
                                         return true;
                                     }),
                      stage.added.end());
    for (auto& item : stage.retired)
        if (item.world == &world) item.world = nullptr;
    for (auto& entry : stage.players)
        if (entry.second->world_ == &world) entry.second->world_ = nullptr;
    return Result::Ok;
}

auto Stage::scopes(const StageScopeChange*& changes, std::size_t& count, Player* player) noexcept -> Result
{
    auto& stage = *impl_;
    changes = nullptr;
    count = 0;
    if (!stage.takesCalls()) return Result::Busy;
    try
    {
        if (player && player->host()) stage.gatherLives(*player, *player->host(), player->play_);
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
    // Those of a play that is over, and those that began and ended (gatherLives), are left out.
    stage.changes.erase(std::remove_if(stage.changes.begin(), stage.changes.end(),
                                       [](const StageScopeChange& item) {
                                           return !item.player || item.play != item.player->playNumber() || !item.player->host();
                                       }),
                        stage.changes.end());
    stage.changesOut.swap(stage.changes);
    stage.changes.clear();
    ++stage.batch;
    changes = stage.changesOut.data();
    count = stage.changesOut.size();
    return Result::Ok;
}

void Stage::Impl::forget(Player& player) noexcept
{
    const auto in = [&](auto& list) {
        for (auto& item : list)
            if (item.player == &player) item.player = nullptr;
    };
    if (player.itemBefore_) in(items); // steps by hand
    else if (player.item_ < items.size() && items[player.item_].player == &player) items[player.item_].player = nullptr;
    in(changes);
    if (player.added_) added.erase(std::remove_if(added.begin(), added.end(), [&](const Added& item) { return item.player == &player; }), added.end());
    forced.erase(std::remove_if(forced.begin(), forced.end(), [&](const Forced& item) { return item.player == &player; }), forced.end());
    slots.erase(&player);
    players.erase(player.id_);
}

} // namespace liberafx
