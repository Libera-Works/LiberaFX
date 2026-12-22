#pragma once
// #201 Shared Point Sets (docs/design/shared-point-sets.md): points that publishers (the game, later playing effects)
// put under a shared name in the shared effect world, and that every effect reading the name gets as a Point Set.
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace liberafx {
namespace shared_points {
inline constexpr std::size_t kLbMaxSharedNames = 4096;          // names a world holds
inline constexpr std::size_t kLbMaxSharedPublishers = 4096;     // publishers a name holds
inline constexpr std::size_t kLbMaxSharedPublisherPoints = 65536; // points one publisher puts under a name
inline constexpr std::size_t kLbMaxSharedSlots = 262144;        // slots one read holds
inline constexpr std::size_t kLbMaxSharedAttributes = 15;       // attributes a schema has (user columns minus Alive)
inline constexpr std::size_t kLbMaxSharedReadNames = 64;        // names one read gathers
inline constexpr std::size_t kLbMaxSharedNameBytes = 512;
// A point that disappears keeps its slot (Alive = 0, last position) this many advances before the slot is free again.
inline constexpr std::uint32_t kLbSharedPointSlotGrace = 120;
// The reserved attribute every reader may ask for: lanes (1 present / 0 gone, 0, 0, 0).
inline constexpr const char* kLbSharedAliveAttribute = "Alive";

// A valid shared name: 1..512 UTF-8 bytes, '/'-separated, no empty segment, no control characters.
LIBERA_RUNTIME_CORE_API bool validName(const char* name) noexcept;

// What one Point Set of a loaded effect reads (Point Set table kind 12): the names it gathers, in order, and for each
// attribute it reads, the user column (0..kLbMaxUserColumns-1) the value lands in. `key` is the Point Set's identity in
// the host's supplied sets (pointSetSharedKey).
struct Read final {
    std::string key;
    std::vector<std::string> names;
    std::vector<std::pair<std::string, std::uint32_t>> attributes;
};

// Diagnostics for one name, as of the last advance.
struct NameStats final {
    std::size_t publishers = 0;         // accepted publishers
    std::size_t points = 0;             // points of the accepted publishers, without the absent ones
    std::size_t rejectedPublishers = 0; // attribute names that do not match the name's schema
    std::size_t droppedPoints = 0;      // points past the slot limit of a read
    std::size_t missingAttributes = 0;  // attributes readers asked for that the name's schema lacks
    std::size_t readers = 0;            // effects that read the name at the last advance
    bool explicitSchema = false;
};
} // namespace shared_points
} // namespace liberafx
