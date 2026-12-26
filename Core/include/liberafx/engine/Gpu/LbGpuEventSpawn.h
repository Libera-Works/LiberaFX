#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): the C++ reference of the GpuParticle PrepareSpawn kernel.
// A GPU system with an event spawn owns its ring on the GPU: SpawnState (16 words) holds the head, this step's range,
// the births, the steps that took events, the dropped children, the set, K and the events taken.
namespace liberafx::gpu::event_spawn {

inline constexpr std::uint32_t kLbEventSpawnStateWords = 16u;
inline constexpr std::uint32_t kLbEventSpawnMaxPerEvent = 1024u;
inline constexpr std::uint32_t kLbEventSpawnMaxEvents = 65536u;
// SpawnCount on Simulate: read the range from SpawnState[1], [2].
inline constexpr std::uint32_t kLbEventSpawnFromState = 0xffffffffu;
// SpawnCount bit 31 on PrepareSpawn: the first step after the scope installed this frame's Event Points takes them.
inline constexpr std::uint32_t kLbEventSpawnTakeEvents = 0x80000000u;

enum : std::uint32_t
{
    kLbEventSpawnHead = 0u,
    kLbEventSpawnStart = 1u,
    kLbEventSpawnCount = 2u,
    kLbEventSpawnBirths = 3u,
    kLbEventSpawnTakes = 4u,
    kLbEventSpawnDropped = 5u,
    kLbEventSpawnSet = 6u,
    kLbEventSpawnPerEvent = 7u,
    kLbEventSpawnEvents = 8u
};

using State = std::array<std::uint32_t, kLbEventSpawnStateWords>;

// The state an engine uploads on load and restart.
inline auto initialState(std::uint32_t set, std::uint32_t perEvent) -> State
{
    auto state = State{};
    state[kLbEventSpawnSet] = set;
    state[kLbEventSpawnPerEvent] = perEvent;
    return state;
}

// One PrepareSpawn: `installedEvents` = the installed Event Points set's points written, `spawnCount` = the SpawnCount
// constant (the host's own count, | kLbEventSpawnTakeEvents on the step that takes the events). Same integer steps as
// the kernel (unsigned wrap included).
inline void prepare(State& state, std::uint32_t installedEvents, std::uint32_t spawnCount, std::uint32_t capacity)
{
    if (capacity == 0u) return;
    auto events = 0u;
    if ((spawnCount & kLbEventSpawnTakeEvents) != 0u)
    {
        events = std::min(installedEvents, kLbEventSpawnMaxEvents);
        ++state[kLbEventSpawnTakes];
    }
    const auto perEvent = std::min(state[kLbEventSpawnPerEvent], kLbEventSpawnMaxPerEvent);
    const auto want = events * perEvent + std::min(spawnCount & ~kLbEventSpawnTakeEvents, capacity);
    const auto count = std::min(want, capacity);
    const auto head = state[kLbEventSpawnHead] % capacity;
    state[kLbEventSpawnStart] = head;
    state[kLbEventSpawnCount] = count;
    state[kLbEventSpawnHead] = (head + count) % capacity;
    state[kLbEventSpawnBirths] += count;
    state[kLbEventSpawnDropped] += want - count;
    state[kLbEventSpawnEvents] += events;
}

// #399 what the statistics add when SpawnState[5] was read back: `seen` is the last value read of the same state. The word
// wraps as the kernel's does; a restart makes a new state, whose reader starts at 0.
inline auto droppedSince(std::uint32_t& seen, std::uint32_t read) -> std::uint32_t
{
    const auto more = read - seen;
    seen = read;
    return more;
}

} // namespace liberafx::gpu::event_spawn
