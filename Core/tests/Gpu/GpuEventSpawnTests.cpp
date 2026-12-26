// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): Core's reference of the PrepareSpawn kernel. The same
// vectors run against the C# twin in Tests/GpuEventSpawnTests.cs (--gpu-event-spawn).
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"
#include <cstdio>
#include <cstdlib>

namespace spawn = liberafx::gpu::event_spawn;

static void require(bool condition, const char* message)
{
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
}

int main()
{
    auto state = spawn::initialState(3, 24);
    require(state[spawn::kLbEventSpawnSet] == 3 && state[spawn::kLbEventSpawnPerEvent] == 24, "initial state holds the set and K");
    spawn::prepare(state, 2, 5u | spawn::kLbEventSpawnTakeEvents, 512);
    require(state[spawn::kLbEventSpawnStart] == 0 && state[spawn::kLbEventSpawnCount] == 53 && state[spawn::kLbEventSpawnHead] == 53 &&
        state[spawn::kLbEventSpawnBirths] == 53 && state[spawn::kLbEventSpawnEvents] == 2, "2 events x 24 + 5 host children");
    spawn::prepare(state, 2, 1, 512);
    require(state[spawn::kLbEventSpawnStart] == 53 && state[spawn::kLbEventSpawnCount] == 1 && state[spawn::kLbEventSpawnEvents] == 2,
        "a step without the take flag takes no events");
    require(state[spawn::kLbEventSpawnTakes] == 1, "one step took events");
    spawn::prepare(state, 30, spawn::kLbEventSpawnTakeEvents, 512);
    require(state[spawn::kLbEventSpawnStart] == 54 && state[spawn::kLbEventSpawnCount] == 512 && state[spawn::kLbEventSpawnHead] == 54 &&
        state[spawn::kLbEventSpawnDropped] == 30 * 24 - 512, "children are capped at the capacity; the rest are dropped");
    require(state[spawn::kLbEventSpawnBirths] == 53 + 1 + 512, "births count every child");
    auto replay = spawn::initialState(3, 24);
    spawn::prepare(replay, 2, 5u | spawn::kLbEventSpawnTakeEvents, 512);
    spawn::prepare(replay, 2, 1, 512);
    spawn::prepare(replay, 30, spawn::kLbEventSpawnTakeEvents, 512);
    require(replay == state, "the same events give the same ring");
    auto huge = spawn::initialState(0, 1024);
    spawn::prepare(huge, 1000000, spawn::kLbEventSpawnTakeEvents, 1u << 20);
    require(huge[spawn::kLbEventSpawnEvents] == spawn::kLbEventSpawnMaxEvents && huge[spawn::kLbEventSpawnCount] == (1u << 20),
        "events clamp at 65536 and children at the capacity");
    auto seen = 0u;
    require(spawn::droppedSince(seen, 208) == 208 && spawn::droppedSince(seen, 208) == 0 && spawn::droppedSince(seen, 210) == 2,
        "the statistics count each dropped child once");
    seen = 0xfffffffeu;
    require(spawn::droppedSince(seen, 3) == 5, "also when the total wraps");
    std::puts("GPU event spawn: PrepareSpawn reference passed.");
    return 0;
}
