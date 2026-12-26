#pragma once
// #581 What an effect tells its author about values that no particle can have (a count below 0, a size that is not a
// number): the effect goes on with 0 or the nearest allowed value and tells it once for each node. Nothing here runs
// while the values are good. docs/design/one-vm-source.md
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {
// One thing to tell: its name for the editor's own text, and the English one for the game's log (LbValueNoteTexts.h).
struct ValueNoteText final {
    const char* key;
    const char* text;
};
class PointSetMessages;
struct SpawnablePackage;
// The notes of one effect, shared by everything that plays its package: a hundred plays tell a wrong node once.
class LIBERA_RUNTIME_CORE_API ValueNotes final {
public:
    using Id = std::array<std::uint8_t, 16>;
    static constexpr std::size_t kLbMostNotes = 64; // more wrong nodes than that are not told
    struct Note final {
        std::vector<Id> nodes; // the node, then those around it, its system and its group (as SpawnableHost::failedNodes)
        const ValueNoteText* text = nullptr;
    };
    ValueNotes() = default;
    ValueNotes(const ValueNotes&) = delete;
    ValueNotes& operator=(const ValueNotes&) = delete;
    // Whether the node was told. Any thread; no lock.
    auto known(const std::uint8_t id[16]) const noexcept -> bool;
    // False when it was told in the meantime, or there is no room.
    auto add(const std::uint8_t id[16], Note note) -> bool;
    auto all() const -> std::vector<Note>;
    // An edit may have put the values right: what is still wrong is told again.
    void forget() noexcept;
private:
    struct Key final { std::atomic<std::uint64_t> low{}, high{}; };
    std::array<Key, kLbMostNotes> keys_;
    std::atomic<std::size_t> count_{};
    mutable std::mutex mutex_;
    std::vector<Note> notes_;
};
// Where a program runs, for its notes. The host keeps it as long as the program.
struct ValueNotePlace final {
    const SpawnablePackage* package = nullptr; // whose valueNotes they are; null tells nothing
    PointSetMessages* messages = nullptr; // where the text goes for the game's log
    const std::uint8_t* system = nullptr; // the particle system, null for a graph of the CPU
    const std::uint8_t* group = nullptr;  // the Spawnable Group, null at the root
};
// Tells `note` about the node nodes[0]. A failed allocation leaves it out.
LIBERA_RUNTIME_CORE_API void tellValue(const ValueNotePlace& place, const std::uint8_t (*nodes)[16], std::size_t count,
    const ValueNoteText& note) noexcept;
}
