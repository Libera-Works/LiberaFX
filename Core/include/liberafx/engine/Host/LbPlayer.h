#pragma once

// The playback of one component (#574, docs/design/playback-object.md): its state, its plays and the host that plays now. The
// engine's component keeps its properties and passes each call of the game on.
//
// Threads: the owner thread of the stage. While the stage advances, every call returns Busy and changes nothing.

#include "liberafx/engine/Host/LbGameCall.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace liberafx {

class EffectWorld;
class Stage;

enum class PlayState : std::uint8_t {
    Idle,     // nothing plays
    Loading,  // the game has started it, and begin() has not come yet
    Playing,
    Ending,   // nothing new is emitted, what lives goes on
    Finished, // over by itself; the last values can be read
    Failed,
};
enum class FinishReason : std::uint8_t { Ended, Stopped, Failed };

class LIBERA_RUNTIME_CORE_API Player final {
public:
    // user: what the engine knows the component by; it comes back with every event.
    Player(std::shared_ptr<Stage> stage, std::uint64_t user);
    // The object is gone: Gone says OwnerGone, and nothing else is told about it. An engine that advances on another thread waits for
    // the advance first; the C interface does it by its lock.
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    std::uint64_t user() const noexcept { return user_; }
    // The kinds of event that somebody listens to (stageEventBit); the others are not made. State Signals have a switch of
    // their own for the whole game (StateSignals::setHeard).
    void setHeard(std::uint32_t kinds) noexcept { heard_ = kinds; }
    std::uint32_t heard() const noexcept { return heard_; }

    // The game starts the effect. What plays goes on, and a pause ends. needsHost: a new play has begun, in the state Loading;
    // the engine now makes the host and calls begin(), or fail(), or waits for a library and calls one of them later.
    Result play(bool& needsHost) noexcept;
    // The host of the play, with everything that the engine sets before the first step. Its start step runs here; its events
    // come with the next frame. While another effect plays, this one takes its place, as a new play. A result other than Ok:
    // the play has failed, or, for InsufficientWork before the start step, nothing has changed.
    Result begin(std::shared_ptr<SpawnableHost> host) noexcept;
    // What only the engine finds wrong: a mesh that is missing. The error comes with the frame. NotReady without a message: the effect
    // has no package.
    Result fail(Result why, const char* message) noexcept;
    // Without a name, or when nothing hears the Signal: over at once. What waits of its Signals is dropped.
    Result stop(NameId signal = {}) noexcept;
    Result finish(double seconds = kLbFinishWithoutTime) noexcept;
    Result setPaused(bool paused) noexcept;
    // The game has marked the object for deletion: nothing more is told about it but its Gone, which comes when it is destroyed.
    Result dropEvents() noexcept;
    // A debugger holds the host on a thread of its own: the player stays out of the frames, and Stage::gather takes out what its steps
    // bring. false: no step may still be running; the play goes on from the time that the host has reached.
    Result hold(bool on) noexcept;

    PlayState state() const noexcept;
    bool paused() const noexcept { return paused_; }
    std::uint32_t playNumber() const noexcept { return play_; } // 1 for the first
    std::uint64_t effectId() const noexcept { return effect_; } // of the play that runs or has ended last; 0: none yet
    // Stays after an end and after an error; 0 after a stop.
    double effectTime() const noexcept;
    double realTime() const noexcept { return elapsed_; }
    Result lastResult() const noexcept { return lastResult_; }
    const std::string& lastMessage() const noexcept { return lastMessage_; }
    // Null: nothing plays.
    SpawnableHost* host() const noexcept { return state_ == PlayState::Playing ? host_.get() : nullptr; }
    // Also the one that has finished, for its last values.
    SpawnableHost* valueHost() const noexcept { return host_.get(); }
    // #647: a call of the game has got something wrong with this name (isGameCallMistake). true: this play has not had the same mistake
    // in the same call with the name, so the log says it (gameCallProblem). Such a mistake ends nothing and is no error of the play.
    bool firstMistake(GameCallKind call, NameId name, Result why) noexcept;

private:
    friend class Stage;
    Result openPlay() noexcept;
    void failPlay(Result why, const char* message) noexcept;
    void closePlay(PlayState next, FinishReason reason, Result why, bool drop) noexcept;
    void releaseHost(GoneReason reason) noexcept;
    void followHost() noexcept;

    std::shared_ptr<Stage> stage_;
    std::shared_ptr<SpawnableHost> host_;
    std::string lastMessage_;
    struct Mistake final { NameId name; GameCallKind call; Result why; };
    std::vector<Mistake> mistakes_; // that the log has told of in this play
    const EffectWorld* world_ = nullptr; // that advanced it last, only to compare
    std::uint64_t user_ = 0, id_ = 0, effect_ = 0, order_ = 0;
    std::uint32_t lastRound_ = 0, endWaited_ = 0; // plays: whose last Signals are taken, whose end has waited a frame for them
    std::size_t item_ = 0; // its last place in the items of the frame
    double elapsed_ = 0, effectTime_ = 0;
    std::uint32_t play_ = 0, heard_ = 0;
    Result lastResult_ = Result::Ok;
    PlayState state_ = PlayState::Idle; // Ending is only in the answer
    bool over() const noexcept; // its effect has ended, or a Force or a tag has stopped it
    bool paused_ = false, open_ = false, held_ = false, leaving_ = false, added_ = false;
    bool itemBefore_ = false; // it has another place before that
};

} // namespace liberafx
