#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): the C++ reference of the GpuParticle PrepareSpawn kernel.
// A GPU system with an event spawn owns its ring on the GPU: SpawnState (16 words) holds the head, this step's range,
// the births, the frame that last took events, the dropped children, the set, K and the events taken.
namespace liberafx::gpu::event_spawn {

inline constexpr std::uint32_t kLbEventSpawnStateWords = 16u;
inline constexpr std::uint32_t kLbEventSpawnMaxPerEvent = 1024u;
inline constexpr std::uint32_t kLbEventSpawnMaxEvents = 65536u;
// SpawnCount on Simulate: read the range from SpawnState[1], [2].
inline constexpr std::uint32_t kLbEventSpawnFromState = 0xffffffffu;

enum : std::uint32_t
{
    kLbEventSpawnHead = 0u,
    kLbEventSpawnStart = 1u,
    kLbEventSpawnCount = 2u,
    kLbEventSpawnBirths = 3u,
    kLbEventSpawnStamp = 4u,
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

// One PrepareSpawn: `installedEvents` = the installed Event Points set's points written, `hostCount` = SpawnCount,
// `frameIndex` = the FrameIndex constant of the step. Same integer steps as the kernel (unsigned wrap included).
inline void prepare(State& state, std::uint32_t installedEvents, std::uint32_t hostCount, std::uint32_t capacity,
    std::uint32_t frameIndex)
{
    if (capacity == 0u) return;
    const auto stamp = frameIndex + 1u;
    auto events = 0u;
    if (state[kLbEventSpawnStamp] != stamp)
    {
        events = std::min(installedEvents, kLbEventSpawnMaxEvents);
        state[kLbEventSpawnStamp] = stamp;
    }
    const auto perEvent = std::min(state[kLbEventSpawnPerEvent], kLbEventSpawnMaxPerEvent);
    const auto want = events * perEvent + std::min(hostCount, capacity);
    const auto count = std::min(want, capacity);
    const auto head = state[kLbEventSpawnHead] % capacity;
    state[kLbEventSpawnStart] = head;
    state[kLbEventSpawnCount] = count;
    state[kLbEventSpawnHead] = (head + count) % capacity;
    state[kLbEventSpawnBirths] += count;
    state[kLbEventSpawnDropped] += want - count;
    state[kLbEventSpawnEvents] += events;
}

} // namespace liberafx::gpu::event_spawn
