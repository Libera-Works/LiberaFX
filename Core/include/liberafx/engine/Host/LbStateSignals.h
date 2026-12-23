#pragma once

// The State Signal (#352, docs/design/sound.md §2): what a running game learns about its effects without a node: an effect
// or an instance in it is gone, and an effect is hidden, shown, paused or goes on. One place for the whole game.
//
// Threads: the owner thread, between advances (heard() may be read from any).

#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

class SpawnableHost;

// A receiver ignores types and reasons that it does not know: there may be more later.
enum class StateSignalType : std::uint8_t { Gone, Hidden, Shown, Paused, Resumed };
enum class GoneReason : std::uint8_t {
    None,        // not a Gone
    Ended,       // it ran out by itself, also after Finish or a Stop with a Signal
    Stopped,     // Stop, Force, Restart, another package
    OwnerGone,   // the object, the level or the scene it was on
    Failed,      // it cannot go on
    SwitchedOff, // an instance only: quality, distance or the budget
};

struct StateSignal final {
    std::uint64_t effect = 0;   // SpawnableHost::effectId
    std::uint64_t instance = 0; // the instance that is gone; 0: the effect, with everything in it
    StateSignalType type{};
    GoneReason reason{};
};

class LIBERA_RUNTIME_CORE_API StateSignals final {
public:
    static Result create(std::shared_ptr<StateSignals>& out) noexcept;
    StateSignals(const StateSignals&) = delete;
    StateSignals& operator=(const StateSignals&) = delete;

    // Whether somebody listens. Nothing is made while nobody does; a state that holds is told to who comes later.
    void setHeard(bool heard) noexcept;
    bool heard() const noexcept { return heard_.load(std::memory_order_relaxed); }

    // The effect of this ID, or null once its Play is over.
    SpawnableHost* find(std::uint64_t effect) const noexcept;

    // Once per frame, after the advances: compares each effect with what was told last. Then the game gets nextState until
    // there is none, the Signals that its effects sent, and nextGone. An effect that goes meanwhile is told in the next frame.
    // InsufficientWork: no memory; what is missing comes with the next call.
    Result collect() noexcept;
    bool nextState(StateSignal& out) noexcept; // Hidden, Shown, Paused, Resumed
    bool nextGone(StateSignal& out) noexcept;

private:
    friend class SpawnableHost;
    struct Entry final {
        std::uint64_t effect = 0;
        SpawnableHost* host = nullptr; // null: gone, and told
        bool hidden = false, paused = false; // as told
    };
    struct Queue final {
        std::vector<StateSignal> items;
        std::size_t head = 0, end = 0; // of what this frame delivers
        void clear() noexcept;
    };

    StateSignals() = default;
    Result join(SpawnableHost& host) noexcept;
    void leave(SpawnableHost& host, GoneReason reason) noexcept; // None: without a word
    void leave(Entry& entry, GoneReason reason) noexcept;
    Entry* entryOf(std::uint64_t effect) noexcept;
    void makeRoom(std::size_t more); // for a Gone of every effect, and `more`
    void compact() noexcept;
    bool next(Queue& queue, StateSignal& out) noexcept;

    std::vector<Entry> entries_; // by effect ID
    std::size_t left_ = 0;       // entries without a host
    Queue states_, gones_;
    std::atomic<bool> heard_{false};
};

} // namespace liberafx
