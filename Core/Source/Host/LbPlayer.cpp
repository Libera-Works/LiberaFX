// The plays of one component (LbPlayer.h).
#include "LbStageInternal.h"
#include "liberafx/engine/Live/LbLiveGame.h"

#include <algorithm>
#include <utility>

namespace liberafx {

Player::Player(std::shared_ptr<Stage> stage, std::uint64_t user) : stage_(std::move(stage)), user_(user), id_(++stage_->impl_->ids)
{
    stage_->impl_->players.emplace(id_, this);
}

Player::~Player()
{
    leaving_ = true;
    if (host_) stage_->impl_->dropped.push_back(host_->effectId());
    releaseHost(GoneReason::OwnerGone);
    stage_->impl_->forget(*this);
}

auto Player::over() const noexcept -> bool { return host() && (host_->rootFinished() || host_->stopped()); }

auto Player::state() const noexcept -> PlayState
{
    if (state_ != PlayState::Playing) return state_;
    return host_->rootEnding() || over() ? PlayState::Ending : PlayState::Playing;
}

auto Player::effectTime() const noexcept -> double
{
    return state_ == PlayState::Playing || state_ == PlayState::Finished ? host_->timeSnapshot().effectTime : effectTime_;
}

auto Player::openPlay() noexcept -> Result
{
    auto& stage = *stage_->impl_;
    try
    {
        // closePlay must not fail, so its room is made here: an end, a host and a dropped effect for each player, and once more when it goes.
        const auto room = [&](auto& list) {
            const auto needed = list.size() + 2 * stage.players.size();
            if (list.capacity() < needed) list.reserve(needed * 2);
        };
        room(stage.ends);
        room(stage.retired);
        room(stage.dropped);
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
    open_ = true;
    ++play_;
    order_ = ++stage.orders;
    effect_ = 0;
    elapsed_ = effectTime_ = 0;
    lastResult_ = Result::Ok;
    lastMessage_.clear();
    mistakes_.clear();
    return Result::Ok;
}

auto Player::firstMistake(GameCallKind call, NameId name, Result why) noexcept -> bool
{
    if (std::any_of(mistakes_.begin(), mistakes_.end(), [&](const Mistake& told) { return told.name == name && told.call == call && told.why == why; }))
        return false;
    try { mistakes_.push_back({name, call, why}); }
    catch (...) { return false; }
    return true;
}

void Player::releaseHost(GoneReason reason) noexcept
{
    auto host = std::exchange(host_, nullptr);
    if (!host) return;
    auto& stage = *stage_->impl_;
    host->endPlay(reason);
    if (const auto entry = stage.effects.find(host->effectId()); entry != stage.effects.end())
    {
        entry->second.over = true;
        entry->second.later = stage.inEnd;
    }
    // It leaves the world now, and is used again when what this frame draws has been drawn.
    if (auto* world = host->linkedEffectWorld()) world->forgetInstance(host.get());
    if (const auto slots = stage.slots.find(this); slots != stage.slots.end()) slots->second.clear();
    stage.retired.push_back({std::move(host), world_});
}

void Player::closePlay(PlayState next, FinishReason reason, Result why, bool drop) noexcept
{
    auto& stage = *stage_->impl_;
    if (host_ && drop) stage.dropped.push_back(host_->effectId());
    if (std::exchange(open_, false) && !leaving_)
    {
        auto end = stage_detail::WaitingEnd{id_, user_, effect_, order_, play_, reason, why, stage.inEnd, {}};
        try { end.message = lastMessage_; }
        catch (...) {}
        stage.ends.push_back(std::move(end));
    }
    if (next == PlayState::Finished)
    {
        // The last values can still be read.
        host_->endPlay(GoneReason::Ended);
        if (const auto entry = stage.effects.find(effect_); entry != stage.effects.end())
        {
            entry->second.over = true;
            entry->second.later = stage.inEnd;
        }
    }
    else releaseHost(reason == FinishReason::Failed ? GoneReason::Failed : GoneReason::Stopped);
    if (next == PlayState::Idle) elapsed_ = effectTime_ = 0;
    state_ = next;
    paused_ = false;
}

auto Player::play(bool& needsHost) noexcept -> Result
{
    needsHost = false;
    if (!stage_->impl_->takesCalls()) return Result::Busy;
    if (leaving_) return Result::NotReady;
    if (state_ == PlayState::Playing || state_ == PlayState::Loading) return setPaused(false);
    if (state_ != PlayState::Idle) closePlay(PlayState::Idle, FinishReason::Stopped, Result::Ok, true); // it is told already
    if (const auto result = openPlay(); result != Result::Ok) return result;
    state_ = PlayState::Loading;
    needsHost = true;
    return Result::Ok;
}

auto Player::begin(std::shared_ptr<SpawnableHost> host) noexcept -> Result
{
    auto& stage = *stage_->impl_;
    if (!stage.takesCalls()) return Result::Busy;
    if (!host || leaving_) return Result::InvalidArgument;
    const auto refuse = [&](Result why) {
        host->endPlay(GoneReason::None);
        if (state_ == PlayState::Loading) failPlay(why, nullptr);
        return why;
    };
    if (stage.options.signals)
        if (const auto result = host->setStateSignals(stage.options.signals); result != Result::Ok) return refuse(result);
    // Its first step sends global Signals before it is in a world.
    if (stage.options.globals)
        if (const auto result = host->setGlobalGameIo(stage.options.globals); result != Result::Ok) return refuse(result);
    const auto effect = host->effectId();
    try
    {
        stage.effects.emplace(effect, stage_detail::EffectEntry{});
        if (stage.options.scopes) stage.slots.try_emplace(this);
    }
    catch (...)
    {
        return refuse(Result::InsufficientWork);
    }
    if (state_ != PlayState::Loading)
    {
        closePlay(PlayState::Idle, FinishReason::Stopped, Result::Ok, true); // it takes the place of what played
        if (const auto result = openPlay(); result != Result::Ok) return result;
    }
    host_ = std::move(host);
    effect_ = effect;
    stage.effects[effect] = {id_, user_, order_, play_, false, false};
    state_ = PlayState::Playing;
    host_->setPaused(paused_);
    const auto started = host_->advance(0, 0);
    if (started == Result::Ok || started == Result::QueueRejected) return Result::Ok; // a full queue: the first frame goes on
    failPlay(started, nullptr);
    return started;
}

auto Player::fail(Result why, const char* message) noexcept -> Result
{
    if (!stage_->impl_->takesCalls()) return Result::Busy;
    if (why == Result::Ok || !open_) return Result::InvalidArgument;
    failPlay(why, message);
    return why;
}

void Player::failPlay(Result why, const char* message) noexcept
{
    lastResult_ = why;
    try { lastMessage_ = message && *message ? std::string(message) : why == Result::NotReady ? "The effect has no package, or an empty one." : host::resultName(why); }
    catch (...) { lastMessage_.clear(); }
    closePlay(PlayState::Failed, FinishReason::Failed, why, false);
}

auto Player::stop(NameId signal) noexcept -> Result
{
    if (!stage_->impl_->takesCalls()) return Result::Busy;
    if (signal && state_ == PlayState::Finished) return Result::Ok; // nobody is there to take it; the last values stay
    if (signal && state_ == PlayState::Playing)
    {
        if (over()) return Result::Ok; // Finished with this frame or the next
        auto outcome = StopOutcome::Killed;
        const auto result = host_->stopWithSignal(signal, outcome);
        if (result != Result::Ok) return result;
        if (outcome != StopOutcome::Killed) return Result::Ok; // the effect ends by itself
    }
    const auto ended = host() && host_->rootFinished() && !host_->stopped(); // in this frame, or by finish(0)
    closePlay(PlayState::Idle, ended ? FinishReason::Ended : FinishReason::Stopped, Result::Ok, true);
    return Result::Ok;
}

auto Player::finish(double seconds) noexcept -> Result
{
    if (!stage_->impl_->takesCalls()) return Result::Busy;
    if (state_ == PlayState::Loading) return stop();
    if (state_ != PlayState::Playing) return Result::Ok;
    try { return host_->finish(seconds); }
    catch (...) { return Result::InsufficientWork; }
}

auto Player::setPaused(bool paused) noexcept -> Result
{
    if (!stage_->impl_->takesCalls()) return Result::Busy;
    if (paused == paused_ || (state_ != PlayState::Playing && state_ != PlayState::Loading)) return Result::Ok;
    paused_ = paused;
    if (state_ != PlayState::Playing) return Result::Ok; // Loading goes on; the effect then starts paused
    host_->setPaused(paused);
    if (!paused) host_->skipGlobalSignals(); // #290: those of the pause pass by unheard
    return Result::Ok;
}

auto Player::dropEvents() noexcept -> Result
{
    if (!stage_->impl_->takesCalls()) return Result::Busy;
    leaving_ = true;
    return Result::Ok;
}

auto Player::hold(bool on) noexcept -> Result
{
    if (!stage_->impl_->takesCalls()) return Result::Busy;
    if (auto* playing = host())
        if (const auto result = playing->holdGlobals(on); result != Result::Ok) return result;
    if (held_ && !on) followHost();
    held_ = on;
    return Result::Ok;
}

// The host has advanced without the stage.
void Player::followHost() noexcept
{
    if (!host()) return;
    const auto time = host_->timeSnapshot();
    if (time.realTime > elapsed_) elapsed_ = time.realTime;
    effectTime_ = time.effectTime;
}

} // namespace liberafx
