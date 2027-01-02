---
title: Limits and Costs
---

[Home](index.md) · [Connect & Deliver](production-workflow.md) · [SDK & Runtime Reference](engine-integration.md)

# Limits and costs

LIBERA FX tells you what an effect costs and which limit it hit. It never thins work out silently: every dropped spawn, truncated Field and skipped draw is counted, and the count names the limit behind it.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Three kinds of limit

Every limit belongs to one class. Compile errors, the editor's diagnostics and the engines' runtime warnings end with the limit id and its class, for example `[limit render-scope-draws: temporary limit]`.

| Class | Meaning | What to do |
| --- | --- | --- |
| **temporary limit** | A size LIBERA FX chose for now; it will be raised later. | Split the work (more scopes, fewer draws in one scope) until it is lifted. |
| **feature not available yet** | The feature does not exist yet in this engine or this place. | Use another node or another engine; the limit is removed when the feature arrives. |
| **real constraint** | Memory, an engine or graphics API limit, an index size or the capacity you set. | Lower the work or raise the capacity or the platform profile's limit. |

The editor's **Preview** pane lists every limit under **Statistics and limits → Limits**. AI clients read the same list with `libera_limits`.

| Limit id | Class | Value |
| --- | --- | --- |
| `cpu-particle-capacity` | real constraint | Capacity of each Particle card on the CPU: at most 1,000,000 particles, and at most 512 MiB at full capacity (the particle columns, plus a VM per particle for a Spawn or Update stage that does not run batched, plus neighbour, path and constraint data when used). A system over it does not start: the play call returns *InsufficientWork*. |
| `cpu-particle-signal-queue` | real constraint | The system's signal queue capacity (memory only when the system has signal inputs) |
| `field-max-sources` | real constraint | Max Sources of the Field; 4,096 points for a [Derived or Line Velocity Field](fields.md) |
| `particle-field-points` | real constraint | 65536 particles per Particle Field |
| `gpu-point-set-points` | real constraint | 65536 points and 65536 segments per GPU Particle Points / Topology Points |
| `event-points-per-frame` | real constraint | 4096 events per CPU particle system or constrained Point Set each frame (Event Points); later ones are dropped and counted |
| `event-names` | real constraint | 8 event names per CPU or GPU particle system; Emit Events without a name count as one (Event Points) |
| `game-signal-values-per-frame` | real constraint | 256 firings of [signals with a value](game-io.md#signal-values) per effect each frame unless the platform profile's `signalValuesPerFrame` sets another number (1 to 65536); the next returns *QueueRejected*, runs nothing and is counted (`signalValueRejects`) |
| `signal-properties-per-effect` | real constraint | 65,536 numbers (512 KiB) per effect and 1,048,576 (8 MiB) per Global Game I/O store of [Output Properties whose Signals](game-io.md#signal-properties) the game has not taken; a Signal beyond it arrives without them and is counted (`signalPropertyDrops`, for the store `droppedProperties`) |
| `global-signals-waiting` | real constraint | 1,024 Global Game I/O Signals from the game wait for a world that does not advance, or for an effect that cannot hear them all in one frame. The newest stay; older ones are dropped and counted (`droppedSignals` in the statistics of the store) |
| `group-instances` | real constraint | 4096 running instances per Spawnable Group, all of them in one effect together (**Max Active Per Template** sets a lower limit). A spawn past it is left out and counted; the effect goes on. |
| `group-memory` | real constraint | 4 MiB for the instances of a Spawnable Group by default, their particles not counted. A spawn that finds no memory left is left out and counted; the effect goes on. |
| `vertex-animation-size` | real constraint | 8192 rows of 1024 texels, 4096 frames, 262144 vertices, 1048576 triangles and 65536 pieces per model that moves from a texture |
| `field-grid-cells` | real constraint | 64 cells along an axis, 32768 in all |
| `sdf-grid-cells` | real constraint | 256 cells along an axis, 262144 cells in all shapes of one [SDF Field](fields.md#surfaces-sdf-field) |
| `fields-per-effect` | real constraint | 256 Fields |
| `constraint-shapes` | real constraint | 8 [Constraint Shapes](constraints.md#constraint-shapes) per Constraint |
| `fluid-memory-cap` | real constraint | `fluidMemoryMiB` of the platform profile ([Quality and platform limits](scalability.md)) |
| `fluid-light-grid-cells` | real constraint | The [light on a Fluid 3D](fluid.md#light): 64 cells along an axis, 32768 in all, at most 512 KiB. A larger fluid gets softer shadows. Without light there is no grid and no cost |
| `gpu-particle-capacity` | real constraint | Capacity of each Particle card on the GPU |
| `gpu-registers` | real constraint | 512 register words per compiled GPU stage (a Float takes 1, a Float3 3; words are reused once a value is no longer read, constants take none) |
| `gpu-texture-slots` | real constraint | 4 textures per Particle card on the GPU (Scene Depth takes one; Fields take none) |
| `unreal-srv-64` | real constraint | 64 shader resource views per stage (a Particle card on the GPU uses 8) |
| `unity-d3d11-uav-8` | real constraint | 8 unordered access views per compute kernel on D3D11 (a Particle card on the GPU uses 4) |
| `generated-draw-bindings` | real constraint | 64 generated draw textures per scope |
| `gpu-particle-stride` | real constraint | 512 bytes per GPU particle, custom attributes included |
| `gpu-work-budget` | temporary limit | 256 MiB per GPU program |
| `effect-gpu-memory` | real constraint | 512 MiB of graphics memory for what is live in one effect. An effect that needs more stops, and the log names the effect, what it wanted and the limit. **What counts:** GPU particles with their Render Graphs, ribbons, Constraints and Point Sets, fluids, and Procedural Models, Materials and Textures without the pixels of the textures. They share the 512 MiB, in every engine. What several instances of the effect show, such as one model, counts once. One scope may have 64 MiB of procedural resources. **What does not count:** the pixels of Procedural Textures, your own textures, meshes and materials, CPU particles, and what an engine needs for drawing, such as sorting. There is no limit on the number of fluids. The export checks each scope alone, with the numbers of Core: particles, registers, packets, Trails and other topologies, the tables that are read back, and fluids. One that needs more than the limit is an error, one that needs more than half of it a warning. It does not check the sum of the scopes, how many instances run at once, or procedural resources. A scope with C++ nodes or GPU operators of the project gets the error, but no warning. |
| `render-scope-draws` | temporary limit | 128 draws per render scope |
| `gpu-programs-per-scope` | temporary limit | 16 GPU programs per scope |
| `gpu-ribbon-draws` | temporary limit | 8 Ribbon renderers per Particle card on the GPU |
| `gpu-interpolated-points` | real constraint | 1,048,576 points of one GPU ribbon after [Interpolate](particle-topology.md#interpolate) (capacity x points of the rule x Pieces per link) |
| `gpu-ribbon-mesh` | real constraint | 65,536 quads of one GPU ribbon with an **Engine Material**, in Unreal with a Procedural Material too (capacity x points of the rule x Pieces per link, twice that for a cross ribbon). What is past it is not drawn, and the log says so once for each effect |
| `procedural-texture-size` | real constraint | 8,192 pixels a side for a [Procedural Texture](procedural-resources.md), 512 MiB of graphics memory; a device can have a lower limit |
| `pixel-program-rows` | real constraint | 65,536 rows (about 32,000 steps) in the program of a Procedural Texture or Material; the number of nodes is not limited |
| `repeated-picture` | real constraint | [Repeat](procedural.md#repeat-picture) in a Procedural Texture: 256 cells a side, 100,000 steps, 64 pictures |
| `material-textures` | real constraint | 12 different textures in one [Procedural Material](procedural-resources.md); the same texture in two places counts once |
| `picture-line-pieces` | real constraint | 4,096 lines from point to point in one [Distance to Lines](procedural-resources.md#lines) node |
| `procedural-model-size` | real constraint | 65,536 vertices and 131,072 triangles in one [Procedural Model](procedural-resources.md#merge-and-copy-to-points), or 16,384 and 32,768 when it changes while playing, and 32 MiB of memory. The message names the node. The number of nodes has no limit of its own |
| `procedural-resources` | temporary limit | 64 procedural resources per scope |
| `composite-field-steps` | temporary limit | 8 chained Composites |
| `render-config-size` | temporary limit | 4 MiB of render configuration per scope |
| `package-size` | real constraint | 512 MiB for one effect: the editor writes no larger package, and no engine imports one |
| `live-preview-size` | real constraint | 128 MiB for one effect that the live preview shows in an engine, the same in every engine. A larger effect can be exported and imported |
| `gpu-particle-counts` | feature not available yet | The live GPU particle count is not read back |
| `gpu-time-per-effect` | feature not available yet | GPU time is measured for the whole frame only |
| `rule-graph-tier` | feature not available yet | Rule graphs read the High quality tier |

<a id="sorting-cost"></a>

### Sorting cost

**Sort particles** on a Sprite or Model renderer on the CPU ([Draw smoke back to front](cpu-particles.md#sort-particles))
sorts that renderer's particles every frame on the CPU. It allocates nothing once the particle count stops growing.
Measured on one core ([Sort method](cpu-particles.md#sort-method)):

| Particles | Exact | Cells (8 per axis) | Buckets (512) |
| --- | --- | --- | --- |
| 10,000 | 0.55 ms | 0.10 ms | 0.04 ms |
| 100,000 | 6.9 ms | 1.2 ms | 0.47 ms |
| 1,000,000 | 93 ms | 16 ms | 16 ms |

On a Sprite or Model renderer on the GPU the sort runs on the GPU. **Exact**: one pass for the keys and
log2(N)·(log2(N)+1)/2 short passes, where N is the capacity rounded up to a power of two (136 passes for 65,536), plus
8 bytes per entry. **Cells** and **Buckets**: five passes whatever the capacity, plus 4 bytes per particle and a few
kilobytes of counts. **No** costs nothing. Sorting orders whole
particles, so it cannot fix crossed quads or particles that cut through each other
([What sorting cannot fix](cpu-particles.md#sort-particles)).

### Large transparent sprites

A [Procedural Material](procedural-resources.md) works out its picture again for every pixel, so a large transparent sprite, or many that overlap, costs more with every operation in it: when the look allows it, leave the sprite renderer's **Material** pin unconnected. The sprite is then a plain square in its colour, the cheapest picture there is.

### Scene depth for CPU particles

**Collide Scene Depth** ([Collide with what the camera sees](cpu-particles.md#collide-with-the-scene-depth)) costs
nothing until an effect in the engine world uses it. Then the engine adds one small compute pass after its depth
pass (at most 256 × 256 texels) and an asynchronous readback of at most 256 KiB a frame; nothing waits for the GPU.
On the CPU, Core copies the image (at most 1024 × 1024 floats from a custom engine) once per advance, and each
collision test reads three to five texels.

<a id="effect-nodes"></a>

### Effect nodes

Each placed [Effect node](groups.md#effect-nodes) is one more Spawnable template in the package. Effect nodes that
play the same file at the same revision share one copy of its programs: the second and later ones add only their
pins and routes, a few hundred bytes. An Effect node you Make Unique, or one whose
effect has Effect nodes of its own or uses engine assets (models, materials, textures) stores its own copy. Each running instance costs what the other effect costs on its
own. Effect nodes nest at most 4 deep.

<a id="first-shader-compile"></a>

### First shader compile

An engine compiles each LIBERA FX shader the first time it is needed in a project (in Unity, when the package
is first imported or a shader variant is first used) and keeps the result, so later runs start at once. On
Unity 6.3 (D3D11), measured on a new project on one development PC, the whole package takes about
1.5 minutes: the GPU particle compute shader about 30 seconds, the Fluid 2D and Fluid 3D force kernels 2 to 3 seconds each,
every other kernel under 5 seconds, and all graphics passes (every sprite variant included) about 30 seconds
together. Unity 7.0 takes about the same. Times scale with the PC. The time is paid once per
project's shader cache (Unity's `Library` folder); deleting that folder pays it again.
In a Godot game, each player's PC pays for the compute shaders once ([first GPU play](engine-integration.md#godot-first-gpu-play)).

### How a graph is compiled {#how-a-graph-is-compiled}

When you export, the converter shortens each CPU particle stage before it writes it. It reads the graph's data flow,
not particular nodes, so it works the same way however a graph is built:

- A particle attribute (or the particle's age) read in several places is read once.
- A calculation that appears twice with the same inputs is done once.
- A copy whose result nothing uses is dropped. A calculation that could stop the particle with an error stays, so
  errors happen where they did.

The particles come out bit for bit the same as without these steps. There is no node to avoid and no way of wiring
that is faster for its own sake: build the graph that reads well. Live preview and the debugger keep every node as
it is.

## What is counted {#what-is-counted}

| Counter | Kind | Limit |
| --- | --- | --- |
| `cpuSpawns` | spawns dropped | `cpu-particle-capacity` |
| `cpuEvents` | Event Points left out: deaths, emitted events and broken links beyond 4096 in one frame | `event-points-per-frame` |
| `cpuSignals` | particle signals dropped: the queue into the particles was full, or there was no memory | `cpu-particle-signal-queue` |
| `fieldTruncations` | Field binds that left sources out | `field-max-sources` |
| `particleFieldTruncations` | Particle Field gathers beyond 65536 particles | `particle-field-points` |
| `fluidDrops` | fluids that did not run | `fluid-memory-cap` |
| `visibilitySkips` | render data builds skipped because the draw was not visible | — (not a loss: [Draw order](draw-order.md#bounds)) |
| `qualityStopSpawns` | spawns dropped while their Spawnable Group is stopped at the quality tier | — (as set: [When off](quality-lod.md#when-off)) |
| `signalValueRejects` | signal firings with a value rejected over the per-frame limit | `game-signal-values-per-frame` |
| `groupInstanceRejects` | spawns left out because the Spawnable Group already ran as many instances as it may | `group-instances` |
| `groupMemoryRejects` | spawns left out because the memory for the group's instances was used up | `group-memory` |
| `signalPropertyDrops` | Output Signals that came without their Output Properties, because too many were unread | `signal-properties-per-effect` |
| `rendererMissing` | draws left out because the project's renderer they name is not registered in the engine, once per effect or instance that starts; the log names the renderer | — |
| `gpuEventSpawns` | GPU particles that spawn from GPU Event Points (the end of a particle, or the spray of water) and were not born, because one step asked for more than the Capacity of their system. Not counted: a particle that was not born because an older one still lives in its place. That happens when more particles live at once than the Capacity | `gpu-particle-capacity` |

The first time an effect drops or truncates work, the engine logs one warning per counter with the limit, and the effect keeps running.

<a id="measure-in-the-editor"></a>
## Measure in the editor

The editor has no renderer of its own, so it measures the CPU side by running the compiled effect in the editor's runtime:

1. Open the **Preview** pane and find **Statistics and limits**.
2. Set the seconds to run (2 s by default) and press **Measure**.
3. Read the CPU time per frame (last, average, slowest), the CPU particles, their capacity and memory per system, and every counter that is not zero with its limit. A system's memory grows with its live particles, in steps of 64 up to the capacity, and is kept while the effect plays (a prepared playback holds the full capacity from the start).
4. Read which path each system's Spawn and Update ran on. A CPU particle stage normally runs on the **batch path** (blocks of 32 particles, about ten times faster). A stage that cannot gets a line such as `Update: interpreter (reason: a custom node with state, set-up or clean-up)` with the node that caused it when one node does. The reasons: a Logical node the batch path does not take (Loop Clock, Signal Capture, a Previous Value whose Reset the particle's own Signals reach), a custom node with state, a particle node the batch path does not take yet, a Signal node the batch path does not take or a very long Signal flow, a Particle Input bound to a custom node, events or signals that arrived in that step, a wrong value that the batch path could not put right by itself (only the block of 32 particles that has it), and Spawn, which runs in blocks only when Update does. Replacing or moving that node is the way to speed the system up.
5. <a id="gpu-children"></a>Read whether each Particle card on the GPU inside a Spawnable Group runs its instances together. The engines simulate every live instance of one template in **one dispatch per step** (a hundred hits of one effect cost about as many GPU passes as one), with each instance's time, delta, seed, step count and matrices as data, so different time speeds still run together. A system that still runs per instance gets a line such as `GPU Sparks (Hit): one dispatch per instance (topology: ...)`. The reasons are current limits of the batch that are being extended, not nodes to avoid: GPU topologies (Ribbon renderers, custom topology), constraints, GPU event spawn and Event Points, publishing a GPU Point Set, Particle Fields and field readback, a texture slot that reads a fluid of the same instance, and reading World Fields or Point Sets. All three engines batch the same way: a batching system keeps its particles in the **shared GPU pool** of its program, one pool for every effect and package that runs that program, and each pool steps once per compute stage a frame for all of them. The line `Shared GPU pools: Sparks (Hit) 20.0 KiB a running system` gives the memory one running system takes there. A pool that empties is kept 2 seconds, so an effect spawned and destroyed every few frames (hits, footsteps) reuses it instead of allocating again. MCP `libera_statistics` returns the same as `gpuBatch` (`storage`, `slotBytes`), with the reason per engine in `engines`.
6. <a id="unmerged-draws"></a>Read which renderers do not merge. Effects of one template share their material, so many of them can be drawn together ([Draw batching](engine-integration.md#draw-batching)). A line such as `Not merged: Sparks: /Game/M_Spark: animated material parameter Glow: ...` means the graph drives a parameter of an Engine Material: every effect then keeps its own material, and its draws stay separate. A constant parameter, or the particle colour, keeps them together. MCP `libera_statistics` returns the same as `unmerged`.
7. <a id="unwritten-attributes"></a>If a custom attribute of a Particle card on the GPU reads 0, look for a line such as `GPU Sparks: nothing writes Heat, so it is not stored and reads 0`. Write the attribute in the **Spawn** or **Update** graph. Until then it takes no memory. MCP `libera_statistics` returns the same as `gpuUnwrittenAttributes`.
8. <a id="gpu-instructions"></a>Read how much the GPU runs for each particle, in lines such as `GPU Sparks: Spawn 15, Update 17, Render Graph 36 instructions per particle` (the numbers are an example). The counts are those of the exported package. The Render Graph runs for every drawn particle, also for particles running on the CPU; a system with several renderers shows one number for each. Use the count to compare two versions of a graph, not as a time: one noise costs far more than one addition. An effect exported by an older version may hold more instructions; export it again. MCP `libera_statistics` returns the same as `gpuInstructions`.
9. Optional, budgets: enter a runtime profile (`.lfxprofile`) in **Budget profile** before **Measure** to play the effect under its budget. The card then says whether it would be hidden or stopped, from when, and which limit it is over (world or its budget group), with the use against each limit ([Quality and LOD](quality-lod.md#budget)). Budgets are opt-in: without a profile nothing is limited.
10. Read **CPU on this machine**, below.

<a id="cpu-on-this-machine"></a>
### CPU on this machine

After the numbers above, **Measure** times the effect's CPU side in the same runtime a game uses, inside an effect world, without opening an engine:

- It plays the effect for 1 s first and does not count that (the warm-up), then times the seconds you set, frame by frame. An effect that ends within the warm-up is timed over its whole life instead, and the card says so.
- It does this twice, side by side: on **1 thread** (the effect's own cost, as when a busy game gives it one thread) and on **up to 8 threads** (the editor hands its threads to the runtime as a game does; see [Threads](custom-engine.md#threads)).
- For each: the milliseconds a frame (mean, 95th percentile, slowest) and where they go: **Particles** (the CPU particle systems' steps, Field reads and writes inside them included), **Spawn, Signals and the rest** (the parent graph, Spawn and Signal routing, scheduling), **Spawnable children** (starting and ending child instances) and **Field/Topology** (World Fields, Point Sets and their topologies). When the effect has World Fields, their part of Field/Topology has its own line, and inside it the **Lingering wind** (Fields with Linger) and the **Simulation Fields** (the steps of their velocity grids).
- The CPU particles a frame, the **compiled weight** (the cost the compiler estimated for the effect, used to order effects before they are timed) next to the measured time, and the machine (CPU name and logical cores).

What it is for: comparing before and after a change on the same machine. It does not include rendering, the GPU or the engine's hand-off of the results, and a console or another CPU gives other numbers. Close other heavy programs first. While it runs the timeline is paused (connected engine previews stand still, and the transport says **Measuring CPU cost**); it plays on afterwards.

What one prepared playback holds besides its particles:
- A system whose spawn or update graph keeps state per particle also keeps a small interpreter state per particle slot (a few hundred bytes plus that graph's working memory), so a large capacity of such a system costs megabytes per playback. Graphs without per-particle state keep nothing per slot.
- A procedural Point Set that is not animated and reads no Engine Texture is built once and shared by every playback of the effect; animated ones, Engine Meshes and Point Sets that read Engine Textures are per playback.
- Signal queues, spawn queues and Game IO event queues exist only when the effect can fill them.

GPU particles, fluids and drawing cost are measured in the engines, below.

## Read the numbers in an engine

The same numbers come from the runtime in every engine, plus what only the engine knows (GPU particle slots and bytes, instances, ribbon vertices).

- **Unreal:** `Get Statistics` on the Libera Effect component (Blueprint), `stat LiberaFX` in the console, and `stat gpu` for the engine-wide GPU time of LiberaFX GPU Simulate, Render Graph and Fluid 3D.
- **Unity:** `LiberaFxEffect.Statistics`, the profiler marker **LiberaFX.Advance**, and **Window → LIBERA FX → Statistics**. `LiberaFxLimits.All()` lists the limits.
- **Godot:** `get_statistics()` on a `LiberaFxEffect` returns a Dictionary. Add `liberafx_statistics_overlay.gd` (in the add-on folder) to a `CanvasLayer` for an on-screen overlay while you test.

When many effects play over the game's threads, two more numbers say how the effect world orders this one: its **schedule weight**, the cost the compiler wrote into the package and used until the effect has been timed, and its **schedule time**, the measured advance time inside the world, smoothed over frames (Unreal `ScheduleWeight` / `ScheduleMs`, Unity `ScheduleWeight` / `ScheduleMs`, Godot `schedule_weight` / `schedule_ms`, MCP `libera_statistics` `schedule`, whose time comes from the one-thread run of [CPU on this machine](#cpu-on-this-machine)). They only change the order, never the result; see [Threads](custom-engine.md#threads).

Prepared playback pools (hosts, idle hosts, growth, refused acquires and bytes) are read per world: see [Prepare playback](engine-integration.md#prepared-playback). A refused acquire is counted as `exhausted` there; the effect then plays on an ordinary host.

Per-effect GPU time is not measured in any engine (`gpu-time-per-effect`); use the engine's GPU profiler. See [Engine differences](engine-differences.md) for what each engine fills in.

## For tools: the C ABI

`liberafx/Statistics.h` declares `libera_spawnable_host_set_cost_timing` and `libera_spawnable_host_cost_timing` (`LiberaCostTiming`: the CPU cost measurement's sections, off by default: off, the runtime reads no clocks), `libera_spawnable_host_statistics`, `libera_spawnable_host_counters` (the counters only, without allocating: read it when `libera_spawnable_host_take_statistics_turn` says so, a few times a second, to warn about the first drop of each kind; the engines do), `libera_spawnable_host_system_statistics`, `libera_spawnable_host_report_engine_statistics`, `libera_spawnable_host_add_engine_count`, `libera_limit_count`, `libera_limit_info` and `libera_statistics_counter_info`. Every struct starts with `structSize`; fields are only ever added at the end. `LiberaSystemStatistics` also gives each stage's path (`spawnFallback`, `updateFallback`: `LIBERA_CPU_BATCH_FALLBACK_NONE` for the batch path, otherwise the reason; the node that caused it; particle evaluations on each path), and `libera_cpu_batch_fallback_name` gives a reason's stable name. `LiberaEffectStatistics` also says how the instances of one Spawnable Group (a launcher's hits) advanced together (#264): `groupFallback` is `LIBERA_CPU_GROUP_FALLBACK_NONE` when they ran on the game's threads, otherwise why they ran one after another (one thread given, too few particles, a project custom node not declared worker-safe in its policy, with the node in `groupFallbackNode`), with the largest group's `groupWorlds` and `groupLanes` and the counts `groups` and `serialGroups`; `libera_cpu_group_fallback_name` gives the reason's stable name. Prepared pools: `libera_prepared_cache_stats` (`LiberaPreparedCacheStats`, also `structSize`) and `libera_spawnable_host_pool_stats` in `liberafx/Playback.h` and `liberafx/LiberaFX.h`.
