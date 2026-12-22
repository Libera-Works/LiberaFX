#pragma once

#include "liberafx/engine/Host/LbThreads.h"
#include <cstddef>
#include <cstdint>

// #289 (docs/design/instance-tags-and-time.md): game tags are the team's game rules, never the effect designer's effect
// tags (World Field publishing and gathering). Plain strings, no list: the game may keep them as enums, hashes or its
// engine's tags and passes their names. A tag matches a query tag that is equal to it or one of its '.' parents
// ("Battle.Enemy" matches "Battle"). LIBERA FX makes no game judgment: the game picks what to do per tag.
namespace liberafx
{
inline constexpr std::size_t kLbMaxGameTags = 64;      // tags of one instance (package and creation together)
inline constexpr std::size_t kLbMaxGameTagLength = 255; // bytes of one tag

// Which instances an operation acts on. tags: any (default) or all must match; exclude: an instance that matches any
// of these is never taken. An empty tag list matches every instance (exclude still applies).
struct GameTagQuery final
{
    const char *const *tags = nullptr;
    std::size_t tagCount = 0;
    bool matchAll = false;
    const char *const *exclude = nullptr;
    std::size_t excludeCount = 0;
};

enum class GameTagOperation : std::uint8_t
{
    Hide = 0,          // the engines build and draw nothing; the simulation goes on
    HideAndFreeze = 1, // hidden, and its effect time stands still
    Show = 2,          // undoes Hide and HideAndFreeze
    Stop = 3,          // the optional Signal name decides (StopOutcome)
};

// What a Stop with a Signal name did to one instance: an empty name, or an effect without a Signal input of that name
// (a Signal without a value), is killed at once (Stop: particles and spawns end, the engines release its GPU buffers);
// otherwise the Signal is sent once and the effect decides (fade out, or nothing). A Stop while the effect is still
// handling that Signal sends nothing again; a later Stop with an empty name still kills it.
enum class StopOutcome : std::uint8_t
{
    Killed = 0,
    Signalled = 1,
    AlreadySignalled = 2,
};

struct GameTagOperationResult final
{
    std::size_t matched = 0, killed = 0, signalled = 0;
};

// Whether `tag` is `queryTag` or one of its '.' descendants.
LIBERA_RUNTIME_CORE_API bool gameTagMatches(const char *tag, std::size_t tagLength, const char *queryTag) noexcept;
} // namespace liberafx
