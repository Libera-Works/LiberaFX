#pragma once

// The playback of a running game (#574, docs/design/playback-object.md): the frame of all its players and one list of events. One
// for each game; its worlds (EffectWorld) are parts of the frame. Core never calls the game: the engine asks for the next event
// and calls its own delegate, so a handler may do anything.
//
// A frame, on the owner thread:
//   add         for each player that ticks, with the delta that is right for it
//   beginFrame  the items: who advances now; the engine writes their inputs
//   advance     on any thread, which must own the world; everything else returns Busy meanwhile
//   scopes      the engine makes and removes its render scopes, and draws
//   nextEvent   until there is none
//   endFrame
//
// The order of the events; each line goes through the players in the order in which they began to play:
//   1. the end of every play that was over before the frame: Error, Gone, Finished
//   2. Hidden, Shown, Paused, Resumed
//   3. for each player its instances that began and ended, then its Signals and changed Output Properties
//   4. global Signals
//   5. the end of every play that the frame or a handler ended, and the Gone of single instances
// What a handler of Gone, Error or Finished ends is told in the next frame.

#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbPlayer.h"
#include "liberafx/engine/Host/LbStateSignals.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace liberafx {

enum class StageEventKind : std::uint8_t {
    State,        // state and gone, as StateSignal; heard by the game as a whole
    Instance,     // lifecycle: a Spawnable instance began or ended
    Signal,       // signal
    Property,     // signal: a changed Output Property
    GlobalSignal, // global; heard by the game as a whole
    Error,        // result and message
    Finished,     // finish and playsAgain
};
constexpr auto stageEventBit(StageEventKind kind) noexcept -> std::uint32_t { return 1u << static_cast<std::uint32_t>(kind); }

struct StageEvent final {
    StageEventKind kind{};
    StateSignalType state{};
    GoneReason gone{};
    FinishReason finish{};
    bool playsAgain = false; // Finished: a handler has started it again, so do not hide or destroy the object
    Result result = Result::Ok;
    std::uint32_t play = 0;
    std::uint64_t user = 0, effect = 0, instance = 0; // user 0: a host that no player has
    // Until the next call of nextEvent. player: null when it is gone.
    Player* player = nullptr;
    const char* message = "";
    const NamedIoEvent* signal = nullptr;
    const SpawnableHost* host = nullptr; // Signal, Property: who sent it, for the names of its ports; the player may have another one now
    const GlobalSignalEvent* global = nullptr;
    const SpawnableHostEvent* lifecycle = nullptr;
};

struct StageAdd final {
    double delta = 0, timeScale = 1; // not finite or negative: the play fails
    std::uint64_t scene = 0;         // EffectFrame::scene
    std::uint32_t flags = 0;         // EffectFrame::flags
};
struct StageItem final {
    Player* player = nullptr; // null: destroyed since
    std::uint64_t user = 0;
    SpawnableHost* host = nullptr;
    double time = 0, delta = 0; // real seconds of the play after this frame, and of the frame
    Result result = Result::NotReady; // after advance
    std::uint32_t play = 0, flags = 0;
    std::uint64_t scene = 0;
};
// A Spawnable instance that began or ended. slot: a small number for the engine's array of render scopes, used again after the end.
// An instance that did both since the last call is left out.
struct StageScopeChange final {
    Player* player = nullptr;
    std::uint64_t user = 0;
    std::uint32_t play = 0, slot = 0;
    bool began = false;
    SpawnableHostEvent event{};
};

struct StageOptions final {
    std::shared_ptr<StateSignals> signals; // null: no State event
    std::shared_ptr<GlobalGameIo> globals; // null: no GlobalSignal event; the worlds have it by themselves
    bool scopes = true;                    // false: scopes() stays empty
};

class LIBERA_RUNTIME_CORE_API Stage final {
public:
    static Result create(const StageOptions& options, std::shared_ptr<Stage>& out) noexcept;
    ~Stage();
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    // The store of the globals, for a game that makes it only for its first effect with one; before the begin of that effect.
    Result setGlobals(std::shared_ptr<GlobalGameIo> globals) noexcept;
    // Whose play has this ID (StateSignal::effect). Null: nobody's, or the play is over.
    Player* find(std::uint64_t effect) const noexcept;
    // NotReady: it does not advance now (nothing plays, it loads, it is paused or held, or it is in the frame already).
    Result add(EffectWorld& world, Player& player, const StageAdd& add) noexcept;
    // worldDelta: the seconds by which the World Fields age. A frame that was not ended is ended first; what it has not told comes
    // before everything else. The items hold until the next beginFrame or beginStep.
    Result beginFrame(EffectWorld& world, double worldDelta, StageItem*& items, std::size_t& count) noexcept;
    // Steps by hand: only these players, also paused ones. Everything after it is as in a frame. Inside a handler it is a part of
    // the frame that is told: nextEvent has nothing then, and what the step brings comes after the handler, at the end of the list.
    // Busy: also from beginFrame or beginStep until the engine asks for events, as it still reads those items.
    Result beginStep(EffectWorld& world, Player* const* players, std::size_t playerCount, double delta, std::uint32_t flags,
                     StageItem*& items, std::size_t& count) noexcept;
    // Not Ok: the world took none of them, and no play has changed. NotReady: also when these items have advanced already.
    Result advance() noexcept;
    // What changed since the last call, in its order, until the next call of the stage. With a player: also what a call of the game
    // has ended just now (Force).
    Result scopes(const StageScopeChange*& changes, std::size_t& count, Player* player = nullptr) noexcept;
    bool nextEvent(StageEvent& out) noexcept;
    // An Output Property of the event that nextEvent gave last, by its name; as SpawnableHost::eventProperty.
    Result eventProperty(NameId name, double values[16], std::uint8_t& width, EventPropertyPort* port = nullptr) const noexcept;
    // For a player on hold, after the engine or its debugger has stepped the host itself: takes out what the host has to tell, with its
    // Output Properties, and moves the clock of the player. It is told by the next list of events, before the instances and Signals of
    // that frame; from a handler, by the list that is told now. An effect that this step has ended is over, and its end is told, with
    // that list too. No time passes in a world. Then ask for the scopes of the player. No step of the
    // host may still be running, and none begins inside a handler: the Signals that wait there still read the host. NotReady: not on
    // hold, or nothing plays. Busy: the stage advances.
    Result gather(Player& player) noexcept;
    Result endFrame() noexcept;
    // The world is about to go. An open frame of it ends; what is not told comes with the next frame of any world.
    Result forgetWorld(const EffectWorld& world) noexcept;
    bool advancing() const noexcept;

    struct Impl;

private:
    friend class Player;
    explicit Stage(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace liberafx
