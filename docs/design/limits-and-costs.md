# Limits and costs (#128, #94 §6)

Status: implemented 2026-12-11 in Core, the editor, MCP and Godot; Unreal and Unity glue written, not built yet.
User page: `docs/site/limits-and-costs.md`.

## Goals

1. Every limit has one class and one id, cited wherever it is hit (compile errors, editor diagnostics, runtime warnings).
2. Per effect and per system: CPU time, GPU time where measurable, particles, vertices, bytes, and counters of every
   drop, truncation and skip. Nothing is thinned out silently.
3. One C ABI query, additive only; each engine exposes it; the editor shows it; MCP reads it.

## Registry

`Editor/Assets/Limits/Limits.json` is the single source:

- `classes`: `temporary` (lifted later), `guard` (a feature that does not exist yet), `constraint` (memory, API, index
  or capacity). Display names: "temporary limit", "feature not available yet", "real constraint".
- `limits`: id, class, title, value (text), optional `diagnostics` (GPU compiler codes such as `Capacity`,
  `BackendBudget`, `BackendOpcode`) and engines.
- `counters`: in native slot order: id, kind (drop, truncation, skip), limit id, source (runtime or engine), title.

`Tools/Write-LimitsHeader.py` writes `Core/include/liberafx/engine/Host/LbLimits.generated.h` (`--check` in CI). The editor
loads the JSON (`Editor/Models/Graph/LimitRegistry.cs`); `LimitRegistry.Cite(id)` appends ` [limit <id>: <class>]` to a
message and `CiteDiagnostic(code)` does it for GPU compiler diagnostics. The converter links the same class and embeds
the JSON. The `--limits` test checks that the native registry (C ABI) matches the JSON.

## Counters

| Slot | Id | Counted by |
| --- | --- | --- |
| 0-2 | cpuSpawns, cpuEvents, cpuSignals | CPU Particle worlds (#109 drops), kept for ended scopes |
| 3 | fieldTruncations | `bindWorldFields` when a Field leaves sources out (Max Sources) |
| 4 | particleFieldTruncations | `bindWorldFields` for a Particle Field gather beyond 65536 points |
| 5 | fluidDrops | engine glue: fluids the pool cap refused (`addEngineCount`) |
| 6 | visibilitySkips | engine glue: render data builds skipped as not visible (#135) |

| 7 | qualityStopSpawns | spawns of a Spawnable Group stopped at the quality tier (#254) |
| 8 | signalValueRejects | Signal firings with a value past the limit per frame |
| 9, 10 | groupInstanceRejects, groupMemoryRejects | spawns left out because the group ran as many instances as it may, or its memory was used up (#376); `instanceLimitReport` names the group that left out the most |

The C struct has 16 counter slots; `counterCount` says how many are used. A new counter is appended to the JSON, the
enum in `LbStatistics.h` (static_assert against the generated count) and the C enum.

## Runtime

- `SpawnableHost::statistics(EffectStatistics&, std::vector<SystemStatistics>*)`: CPU worlds of the root and every live
  template instance, merged per system id; retired scopes keep their drops and truncations. Advance time is measured
  around `advanceImpl` (last, max, total, count). Pool reuse resets everything.
- `reportEngineStatistics(EngineStatistics)`: gauges of the last frame (GPU capacity and bytes, GPU time when valid,
  vertices, instances, render bytes), replaced by each report.
- `addEngineCount(counter, n)`: only engine counters; runtime counters return InvalidArgument.
- C ABI `liberafx/Statistics.h`: structs start with `structSize` and grow only at the end.

## Names of the groups (#376)

A package has one table of names, so that a message can say "Rocket / Burst" and not an id: header flag `16384`
(`kLbPackageHeaderGroupNames`), per template one length byte and UTF-8, after the value routes and before the asset
identity. A template stores its own name only; the owners come from `parentContainerId`. An Effect node is a template, so
its name is in the chain. At most 255 bytes, cut between two characters; control characters become spaces. Both readers
refuse broken UTF-8, control characters and a table without any name.

`SpawnableHost::groupName(containerId, out)` and `libera_spawnable_host_copy_group_name` build the text when somebody asks.
Without a name they give the id as text. The table is kept once per loaded package, never per host or instance, and no step
reads it.

## What happens at each limit of a host (#376)

An advance can not be repeated half way: a Signal that has run would run again. So no limit may make it fail in the
middle. Either the queue grows, or what is past the limit is left out and counted.

| Limit | Past it |
| --- | --- |
| Running instances of a group; memory for them | the new instance is left out and counted. Its Signal counts as handled, no owner waits for it, its Destroy and On Destroy do not fire |
| Spawns that wait in a group's pool | the queue grows; what then finds no room is counted as above |
| Events of a pool, of the host, of the game I/O (root and instances) | the queue grows. When `eventCapacity` or more wait for the game, the next advance returns `QueueRejected` before it does anything. Once: when the game has read something since, the next one goes on, also when its answers caused as many events again |
| Signals that wait at a Delay; starts that wait for their time | the list grows |
| Different end times inside one frame (128) | later ends of that frame happen at its end |
| Waiting work due at one time; what one step starts, ends or tells after another at that time (the Destroy of a group starts the next one, whose Life Time is 0) | 65536 rounds (`kLbMaxScheduledRounds`); past that `InstructionBudgetExceeded`. No graph an author can make gets there: a chain is as long as its groups. These were 128 until #290 |
| Instructions per evaluation | still an error that ends the effect: work that starts itself without end |
| Real lack of memory | still an error |

### Start sizes

The lists and queues of a host start with room for 8 (or for the prepared instances, if fewer) and double when they are
full; a slot chunk holds at most 32 instances, so an instance never moves. The start size is what the memory limit of a
group counts, not `eventCapacity`. A step that needs no more room allocates nothing. What has grown stays: a host that
goes back to its engine's pool keeps its room for the next user, because the same effect usually needs it again.

### Many instances

The limit is 4096 instances a group and host (`kLbMaxInstancesPerGroup`), which is also the default: it only stops an
effect that starts groups faster than they end. Nothing in the format or in the code needs that number. Cycles per
instance, measured on one PC (2026-12-22), a group with a Life Time and nothing else:

| Running | A spawn by a game Signal | A step | A step in which all end | Memory |
| --- | --- | --- | --- | --- |
| 256 | 6,000-8,500 | 530-950 | 1,800 | 1.0 KiB |
| 1,000 | 7,300-10,000 | 640-1,140 | 1,900 | 1.0 KiB |
| 4,000 | 11,000-15,000 | 820-1,280 | 1,900-3,000 | 1.0 KiB |

The step that takes a new block of 32 slots or doubles a list costs 0.1 to 0.2 ms at 4,000 instances. What keeps the
cost per instance flat: a list closes a gap from its nearer end (`LbRunningList.h`), an instance counts its children, and
an owner is found by its tag, which only grows. Still over all instances: a Signal of the root or of the game looks once
for instances that are over, and each different time at which a Delay runs out looks for the next one (at most 128 a frame).

Groups of the samples need 1.7 to 12 KiB an instance (median 1.8), so 4 MiB hold 2,340 instances of the median group and
346 of the largest. In the sum over them: values 26 %, defaults 29 %, event masks 17 %, node states 7 %, the Signal queue
3 %; the rest is the slot itself (648 bytes). Of the values, 39 % are only passed on inside one evaluation, 29 % come from
constants and never change, and 32 % must stay.

**Not in the group's memory limit:** its CPU particles. A world with room for 10 particles takes about 31 KiB, so 1,000
instances take 31 MB and 4,000 take 125 MB. Only the number of instances bounds that.

**GPU particles** do not depend on the limit either. Every engine keeps one pool for each GPU Particle program, which
starts small and doubles (Unreal: one buffer up to 1 GiB; Unity and Godot: more and more chunks of at most 256 MiB each).
A system that finds no place in it gets buffers of its own, so only the graphics memory bounds them.

## GPU

The GpuParticle kernel binds 4 UAVs (Particles, CustomData, Registers, Trace) and 8 SRVs (Instructions, VolumeFields,
WorldFieldData, FieldMappings as read-only `buffer`s, plus FlowMap0-3). That is 8 of Unreal's 64 SRVs and 4 of
Unity D3D11's 8 UAVs, so there is room for a counter buffer later; the live GPU count is not read back yet (guard
`gpu-particle-counts`) and GPU capacity is the authored capacity. A GPU Particle reads at most 4 textures
(`gpu-texture-slots`, compile error `TextureSlots`): authored textures, Fluid 2D and Flow Map fields, Fluid 3D volume
fields (one slot each for their mapping rows) and Scene Depth. FieldMappings holds 4 rows per slot, then the Owner
Discontinuity rows 16-21 (22 rows, 352 bytes). Fluid 3D draws from half4 3D textures copied from the simulation
(docs/design/fluid-3d.md section 5.1). GPU time per effect is not measured (guard
`gpu-time-per-effect`); Unreal adds engine-wide `stat gpu` scopes (LiberaFX GPU Simulate, Render Graph, Fluid 3D).

## Engines

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| API | `GetStatistics` (Blueprint, `FLiberaEffectStatistics`) | `Statistics`, `LiberaFxLimits.All()` | `get_statistics()` |
| Tools | `stat LiberaFX`, `stat gpu` scopes | profiler marker `LiberaFX.Advance`, Window > LIBERA FX > Statistics | `liberafx_statistics_overlay.gd` |
| Engine report | GPU slots and bytes, CPU instances, render bytes, visibility skips | visibility skips | GPU slots and bytes, fluid bytes, ribbon vertices, CPU instances, fluid drops, visibility skips |
| Warnings | once per counter, with the limit | same | same |

Gaps: fluid drops are only logged in Unreal and Unity (counted on the render thread or in the pool); Unity's GPU
runtimes are separate components, so their capacity is not reported to the host.

## Editor and MCP

The editor has no renderer: **Preview → Statistics and limits → Measure** compiles the document, plays it on the native
runtime (`EditorNativeHostSession`) for N seconds at 60 fps and shows CPU time, systems and counters
(`Editor/Services/Preview/EffectStatisticsMeasurement.cs`). The Limits expander lists the registry. MCP: `libera_limits`,
`libera_statistics(seconds)`.

#271 CPU cost on this machine (`Editor/Services/Preview/EffectCpuCostMeasurement.cs`): after the statistics run, the editor plays
the package twice more inside a native effect world, on one thread and on min(8, logical cores) lanes (Form B worker
threads the editor starts, docs/design/thread-provider.md), each with a 1 s warm-up that is not counted (an effect that
ends within it is timed over its whole life). It times each frame's `libera_effect_world_advance` (mean, p95, max) and
reads the host's cost timing (`Core/Source/Host/LbCostTiming.h`, C ABI `libera_spawnable_host_set_cost_timing` /
`libera_spawnable_host_cost_timing`). The timing is per host, opt-in and off by default (one thread-local read and a
branch per scope; no clock reads in games). Sections are exclusive (a scope inside another counts in its own only):
Particles (`CpuParticleWorld::advance` minus its Point Set part), Children (`spawnRoute`, `finishRetiredInstance`),
Field/Topology (self World Field capture and settle, the effect world's shared capture and settle and shared Point
Sets as this host's share, every reader's binding, Point Sets, Constrain Points and Point Set topologies). Parts inside
it (#298): World Fields, and inside that the lingering wind and the Simulation Fields' steps. The rest ("Spawn, Signals and the
rest") is the frame's wall time minus the three. Field reads and writes inside particle stages count as Particles.
The shared timeline is held (`EditorPlayback.Hold`) while it runs; one measurement at a time. Numbers are for
before/after comparison on the same quiet machine; rendering, GPU and the engine hand-off are not included.

## Next

- Count fluid drops per effect in Unreal and Unity.
- Report Unity GPU runtime capacity to the host when the component owns its GPU runtimes.
- GPU time per effect when an engine offers per-scope timestamps without kernel changes.
