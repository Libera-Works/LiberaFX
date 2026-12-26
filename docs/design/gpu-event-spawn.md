# Indirect GPU spawn from GPU events (#212)

Status: design (2026-12-15). Builds on `event-points.md` §6 (GPU Event Points), `gpu-point-set-sources.md` (snapshot →
install) and the GPU particle ring (`GpuParticle.lsl`, SpawnStart / SpawnCount).

A GPU particle system spawns **K children per GPU event** of another GPU system (or itself) **on the GPU**: the event
count never crosses the bus. Authoring is the same as on the CPU: the child's **Emission** adds **Point Set Count
(Events so far) × K** of an Event Points set to its Requested total, and its Spawn picks its event with **Point Set
Sample (vertex, index = Floor(Spawn Index ÷ K))**.

## 1. Decisions

| Question | Decision | Why |
|---|---|---|
| Authoring | No new node. In the Emission graph of a **GPU** system, `Point Set Count (Events so far)` of an Event Points set whose source is a GPU system, times a constant K (or alone, K = 1), added into the Requested total, is lowered to an **event spawn** of the program: `eventSpawn { set, perEvent: K }`. The term leaves the host emission graph (it becomes 0 there). Any other use of that count stays the #175 compile error. | The CPU fireworks graph moves to GPU unchanged. The count is linear in the total, so "K per event" is exactly what the CPU computes. |
| Where the count comes from | The child's own Point Set block: the Event Points set is installed into the child every frame (`GpuPointSetInstall`, header word 0 = points written = this snapshot's events). | It is the #140 path: no readback, no new buffer between systems. |
| Who owns the ring | A per-system **SpawnState** buffer (16 uints), only for programs with an event spawn. A one-thread kernel **PrepareSpawn** runs before the Spawn packet and decides the step's range on the GPU. Programs without an event spawn keep the CPU ring (constants), unchanged. | The CPU cannot know the range any more. Keeping the old path for the others leaves every existing system bit-identical. |
| How Simulate sees it | The engine sets `SpawnCount = 0xffffffff` on Simulate: the range is then `SpawnState[1]`, `SpawnState[2]`. Spawn Index, the Uniform curve pick and the alive check use that range. | No new constant: the 128-byte block is full (Godot push constants). |
| Order of children | Event children first: spawn index `s < K·n` belongs to event `Floor(s ÷ K)` (snapshot order: Emit Event copies, then deaths, each in slot order, `event-points.md` §6). Then the host's own count `c` (`SpawnCount` given to PrepareSpawn). | Same rule as the CPU (`Spawn Index ÷ K`); with no host rate it is exactly the CPU sample. |
| When | Readers see the previous frame: the snapshot is taken before any system steps, so events of frame f spawn children in frame f + 1, as on the CPU (`event-points.md` §1). PrepareSpawn consumes an install once: the engine sets bit 31 of `SpawnCount` (`kLbEventSpawnTakeEvents`) on the first step after the scope installed the frame's Event Points; other steps take 0 events, and neither does a root system once the game called Finish (`game-api.md` §6.5). (FrameIndex counts steps, not frames, so it cannot guard this.) | Same delay as the CPU path; no double spawn on sub-steps. |
| Cap and overflow | `want = K·n + c`; `count = min(want, capacity)`; `want − count` is added to `SpawnState[5]` (dropped children). n ≤ 65536 (the GPU Point Set cap), K ≤ 1024 (compile error above). A slot still alive in the range is skipped, as with the CPU ring. | Bounded, deterministic, never waits. Each engine reads the word back without waiting (one read at a time, only after a step that took events) and adds what is new to the statistics counter `gpuEventSpawns` (#399, `limits-and-costs.md`). |
| Spawnable Groups | Each group is a scope of its own: a system in it counts the events that the group's own GPU systems make. The names are looked up in one place (`GpuPointSetSources.GpuEventSets`, `MakesEvents`), which `PointSetCountBinding` uses too. A count of another scope's events is a compile error that names both systems. Broken links and spray are made only outside of the groups; the compiler names the group. | The Point Sets belong to the effect, but every scope publishes and installs its own events, and Core asks for a publisher in the same scope. |
| Determinism | n comes from the deterministic Count → Scan → Write snapshot; PrepareSpawn is one thread; the range follows. Same events and same host count give the same children in the same slots. | No atomics in the decision. |
| Seeds (#213) | A particle's id is the #213 birth order: births before this step + its place in the range + 1. With the GPU-decided range, births before this step = `SpawnState[3] − SpawnState[2]` (PrepareSpawn has already added the range), read in place of the host's `SpawnTotal` (`LiberaGpuRangeBornBefore`). | The seed input is one word, owned by the GPU in this mode. |
| Not combined with | GPU Constraints (their links count births on the host) and the editor's private recorded frames (`GpuRecordedReceipt`): compile error / not supported. | Both need the host to know the range. Follow-up if wanted. |

## 2. Package and ABI

- GPU program delivery: `eventSpawn: { set: <scope Point Set index>, perEvent: K }` (optional). Core checks: the set is a
  GPU Event Points set (table kind 9 with events) of the scope, 1 ≤ K ≤ 1024, no constraints.
- `LiberaGpuProgramInfo` gains `eventSpawnSet, eventSpawnPerEvent` at the end (flag `LIBERA_GPU_PROGRAM_HAS_EVENT_SPAWN`).
  Format versions stay 1.
- The child must hold the set in its Point Set block: the compiler adds the set to the program's read sets.

## 3. SpawnState (16 uints, engine-created per system, zeroed with `[6] = set`, `[7] = K` on load and restart)

| Word | Meaning |
|---|---|
| 0 | head: next ring slot |
| 1, 2 | this step's start and count |
| 3 | total births (wraps) |
| 4 | steps that took events |
| 5 | dropped children (total) |
| 6, 7 | set, K |
| 8 | events taken (total) |

`gpu_event_spawn::prepare` (Core) and `GpuEventSpawn.Prepare` (C#) are the references of the kernel.

## 4. Engines

Per step of a system with an event spawn, before the Spawn packet: bind SpawnState, dispatch `PrepareSpawn` (1 thread)
with `SpawnCount = c` (the host's count; `| 0x80000000` on the first step after the install), then Simulate (both packets) with
`SpawnCount = 0xffffffff`. The install of the Event Points set into the child happens before (as for every reader).

## 5. Tests

- Native: `gpu_event_spawn::prepare` (counts, wrap, cap and drops, the take flag).
- .NET `--gpu-event-spawn`: the lowering (K, K = 1, the error for other uses, K > 1024, constraints), the package field,
  Core load, the C# reference equals Core's.
- Engines: the check graph `ParticleSamples.GpuEventRockets` (GPU rockets die → GPU sparks, 24 per rocket). Each engine reads back SpawnState and
  the sparks: the births equal 24 × the deaths of the previous snapshots, and every spark starts at its rocket's death
  position (the CPU `Fireworks` rule).

## 6. Status

Implemented in all three engines (#212). Checks: native `liberafx_gpu_event_spawn_tests`, .NET `--gpu-event-spawn`,
Unreal `Libera.Runtime.GpuEventSpawn`, Unity `LiberaGpuEventSpawnVerification`, Godot `gpu_event_spawn_smoke`. Each
engine reads SpawnState and the sparks after 90 frames at 60 fps: 8 events taken, 192 births, none dropped, 192 sparks
in 8 groups of 24, group i at rocket i's death (0.5 i − 1.75, 2 (0.3 + 0.05 i), 0), as the CPU event spawn gives.
The helper functions are named `LiberaGpuRange*` (not `LiberaGpuSpawn*`), because the Unreal backend already names
the `SpawnStart` / `SpawnCount` constants `LiberaGpuSpawnStart` / `LiberaGpuSpawnCount`.
