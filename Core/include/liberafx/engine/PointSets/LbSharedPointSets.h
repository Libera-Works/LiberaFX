#pragma once
// #201 Shared Point Sets (docs/design/shared-point-sets.md): points that publishers (the game, later playing effects)
// put under a shared name in the shared effect world, and that every effect reading the name gets as a Point Set.
#include "liberafx/engine/Math/LbNameId.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace liberafx {
namespace shared_points {
inline constexpr std::size_t kLbMaxSharedNames = 4096;          // names a world holds
inline constexpr std::size_t kLbMaxSharedPublishers = 4096;     // publishers a name holds
inline constexpr std::size_t kLbMaxSharedPublisherPoints = 65536; // points one publisher puts under a name
inline constexpr std::size_t kLbMaxSharedSlots = 262144;        // slots one read holds
inline constexpr std::size_t kLbMaxSharedAttributes = 0x3ffe;   // attributes a schema has (the numbers of user columns, and Alive)
inline constexpr std::size_t kLbMaxSharedReadNames = 64;        // names one read gathers
inline constexpr std::size_t kLbMaxSharedNameBytes = 512;
// A point that disappears keeps its slot (Alive = 0, last position) this many advances before the slot is free again.
inline constexpr std::uint32_t kLbSharedPointSlotGrace = 120;
// The reserved attribute every reader may ask for: lanes (1 present / 0 gone, 0, 0, 0).
inline constexpr const char* kLbSharedAliveAttribute = "Alive";

// A valid shared name: 1..512 UTF-8 bytes, '/'-separated, no empty segment, no control characters.
LIBERA_RUNTIME_CORE_API bool validName(const char* name) noexcept;

// #367 (docs/design/shared-point-sets.md §5a): the attributes with a fixed name, which a read converts from the publisher's
// axes and units into the effect's. The effect's package says it; the numbers are the package's, so they never change.
enum class AttributeConversion : std::uint8_t {
    None = 0,     // any other name: as published
    Normal = 1,   // x, y, z: axes only; becomes the point's own normal and has no user column
    Velocity = 2, // x, y, z: axes and units
    Rotation = 3, // a quaternion x, y, z, w: axes and handedness
    Radius = 4    // units only
};
inline constexpr std::uint32_t kLbAttributeConversions = 5;

struct ReadAttribute final {
    NameId name;
    std::uint32_t column = 0;
    AttributeConversion conversion = AttributeConversion::None;
};

// What one Point Set of a loaded effect reads (Point Set table kind 12): the names it gathers, in order, and for each
// attribute it reads, the user column (0..kLbMaxUserColumns-1) the value lands in. `key` is the Point Set's identity in
// the host's supplied sets (pointSetSharedKey). All names are shared names (LbSharedName.h).
struct Read final {
    NameId key;
    std::vector<NameId> names;
    std::vector<ReadAttribute> attributes;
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
