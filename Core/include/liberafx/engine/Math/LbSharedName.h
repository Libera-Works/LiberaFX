#pragma once
// #593: names that several effects and the game share: Point Sets and their attributes, slots, Render Views and the tags of
// World Fields. While effects run, only their numbers are compared (docs/design/names.md).
#include "liberafx/engine/Math/LbNameId.h"
#include <cstddef>
#include <string>
#include <string_view>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx
{
// Registers a name and gives its number, which is always the hash. The first text of a number has it. Another text with the
// same number is refused: it gets 0, "no name", so it connects to nothing, and nextNameClash tells both texts once. An empty
// text: 0.
// Any thread. It takes a lock, so it is for a load or for a name that changed; keep the number for the frames. The texts stay
// for the life of the process.
LIBERA_RUNTIME_CORE_API auto sharedName(std::string_view text) noexcept -> NameId;
// The text of a registered number; null for 0 and for a number that no text was registered for. A lock, as above.
LIBERA_RUNTIME_CORE_API auto sharedText(NameId id) noexcept -> const char*;
// The next refused name, for the log; false when there is none. It stays when it is longer than `most`. Every host gives these
// with its own messages (SpawnableHost::nextPointSetMessage).
LIBERA_RUNTIME_CORE_API auto nextNameClash(std::string& message, std::size_t most) -> bool;

// Numbers of shared names, for a call.
struct SharedNames final
{
    const NameId* data = nullptr;
    std::size_t count = 0;
};
} // namespace liberafx
