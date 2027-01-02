# Prepared playback and shared CPU simulation

This source revision connects prepared host pools, a shared simulation executor
and persistent component-wise particle storage. Install matching editor and SDK
builds: the C ABI functions are additive to ABI 1, but older native libraries do
not export the new functions. Package and project formats are unchanged.

## Frame ownership

1. On the engine thread, publish camera, pose, owner matrix, quality, named inputs
   and per-effect time scale.
2. Gather independent effects into one `EffectWorld::advance` call. The world
   shares a bounded worker allowance across those instances. Its default is four
   executing lanes including the calling thread, capped by available hardware.
3. Join simulation, then drain events and update engine geometry/material/GPU
   resources on their required thread. Stop/restart/destruction invalidate a
   pending presentation through the engine adapter's playback identity.

The threads are the game's (#251, [thread-provider.md](design/thread-provider.md)): either one parallel-for
function (Unreal `ParallelFor`, Godot's WorkerThreadPool) or engine threads that run `libera_worker_threads_main`
(Unity's `LiberaFxWorkerThreads`). Core starts no threads. A frame runs in three flat phases:
1. Small effects run as one task each of one parallel-for, longest first.
2. A big effect (more than one lane's share of the frame) runs alone, with the threads as its systems' lanes.
3. Owner-affine effects run last, on the calling thread.

Small collections stay inline below an estimated-work threshold (`minimumParallelWork`). No delta, Signal or particle
step is dropped to satisfy a frame budget.

Scheduling uses one task per host. Hosts are ordered longest first by measured advance time (EWMA), or by the work
estimate until a host is measured (`EffectSchedule`). Equal costs rotate. This is not preemption inside a large host,
nor an asynchronous last-completed-frame presentation mode. One large system's
internal 32-particle blocks still execute on its assigned lane. Engine rendering
and custom callbacks are not made worker-safe by this scheduler.

The shared path accepts nested Spawnables and Core procedural mesh emitters.
One host and all its descendants stay on one exclusive lane, preserving their
Signal and retirement order. Attached execution debug hooks keep the host on
the dedicated debugger path. Whole-effect clocks, seeds/IDs, stable particle
order and coordinate conversion remain per instance.
Unknown/project callbacks join the shared batch on its calling thread after
workers finish. Only explicitly worker-safe callbacks run on workers.
Gathered effects are independent: cross-effect script responses are published
after the gathered simulation phase. Keep control chains that require the old
same-tick producer/consumer order on the immediate path by disabling shared
simulation for those components, rather than treating them as independent jobs.

## Loading and memory

Prepare capacity during level/resource loading.
A pool prepares **16 hosts** by default and grows in chunks up to the profile's
`preparedHostPool` (default 1024, hard cap 65536) within `preparedPoolMemoryMiB`
(#153), with four preparation workers. Explicit capacities and saved component
settings are preserved; change existing saved values when increasing them.

Acquiring from a fixed-size
`NativePreparedHostPool` does not grow it; exhaustion returns `InsufficientWork`. Returning a playback
resets clocks, inputs, matrices/basis, quality, IDs, emission and events while
retaining simulation storage. Configure each new lease before advancing it.

The pools of an effect belong to its loaded asset, which holds `host::PreparedPools`
beside the `EffectPlan` (#135). All who hold the same plan hold the same pools, and a
plan is found by the package's bytes, so an edited asset cannot acquire a stale
instance. A playback keeps its own pool alive until it is returned.
`host::PreparedPlaybackCache` owns no pool: it has their common memory budget (the
only limit), their threads and their totals. Prepared memory scales with capacity and, for each template,
`maxActivePerTemplate` times its child VM and particle storage. Preparation
reserves the complete configured capacity and fails if its generator memory
budget is insufficient; it does not silently reduce that limit. Immutable
program sharing between hosts is still a separate optimization.

Core procedural mesh emitters evaluate their owned model before particle
sampling and publish a read-only surface snapshot. Animated revisions may
allocate a new surface during simulation. Nested routing also retains existing
temporary allocations: allocation-free acquire/return is not a promise that
every hierarchical or animated frame allocates nothing. This support covers
procedural meshes, not external static/skinned mesh bindings.

## Project callback policies

`CustomNodeDescriptor` ABI-1 is unchanged. Native integrations declare a separate
`CustomNodePolicy` matched against the complete descriptor, including context,
function, initialization and cleanup. Only descriptors used by the root, its
templates or their CPU programs affect eligibility.

```cpp
auto options = liberafx::SpawnableHostPoolOptions{};
options.registry = descriptors;
options.registryCount = descriptorCount;
// Assert these properties only if the implementation actually guarantees them.
options.host.customNodePolicies.push_back({descriptors[0], true, false, false});
```

The three booleans are independent:

- `reusable`: state and external resources tolerate cleanup/reinitialization
  between leases. Without it, a used project callback cannot enter a pool.
- `workerSafe`: evaluation and any birth/retirement initialization or cleanup
  may run on a shared worker. Without it, the host runs on the batch's caller
  after all worker jobs have joined, in original owner-host submission order.
- `parallelPreparation`: separate hosts may initialize concurrently, including
  failure cleanup. Without it, the pool prepares on its creating thread.

Unity's native bridge and Godot use the optional `policies`/`policyCount` fields
of `host::ProjectNodeRegistry`. Unreal exposes the two-argument
`FLiberaNativeNodes::Register(descriptors, policies)` overload. Rebuild native
project modules with the matching SDK; callback code and contexts must outlive
all referencing hosts. Existing declarations default to no permissions.
The allocation guarantees cover Core-managed storage. A project callback may
allocate during its own initialization/reset; declaring it reusable does not
make that implementation allocation-free.
The additive C ABI `libera_spawnable_host_execution_capabilities` returns flags
shared batch=1, worker=2, pool reuse=4 and parallel preparation=8. Worker safety
alone is not the condition for joining a mixed shared batch.

CPU positions, velocities, colours, sizes, age/lifetime, real start time and IDs
now live in persistent arrays per component. The interpreter and batch executor
use the same storage. There is no second persistent AoS simulation mirror;
80-byte rendering snapshots are assembled at the read boundary. Slot indices
remain stable so retirement/reuse preserves observable order and particle IDs.

## Unity

`LiberaFxEffect` exposes `usePreparedHosts`, `preparedHostCapacity` and
`preparationWorkers` in its inspector. Assigned scene
effects are prepared in `Awake`, once per package content/options combination.
For dynamically configured effects, call `Prewarm()` during loading. It prepares
hosts only. `LiberaFxPrewarm.Start(effects, camera)` compiles the shaders (#579), one
kernel or one effect per frame: each compute kernel that Core names
(`libera_spawnable_host_gpu_programs`) runs once, and then the effect plays once as a
rehearsal (`LiberaSpawnableHostOptions.rehearsal`), which nobody in the game sees or hears.
Unprepared and unsupported packages use ordinary host creation. A pool starts
with 16 hosts and grows in chunks up to the profile's `preparedHostPool`
(default 1024) within `preparedPoolMemoryMiB` (#153); past those it reports
`InsufficientWork` and the component plays on an ordinary host. Pools shrink only on
Trim (`TrimPreparedPools`, `LiberaFxPreparedPools.Trim`, `trim_prepared_pools`) or,
when the profile sets `preparedPoolIdleTrimSeconds`, after that many quiet seconds.
`NativePreparedHostPool` stays at its given capacity.

A component's `LateUpdate` only puts its effect into the frame. The shared
manager, at execution order 32000, plays the frame of all effects: their inputs,
one advance, their draws, and then the handlers of the game
([playback object](design/playback-object.md)). Every effect takes part. Previews
of the editor and debugging step apart from it. Keep the effect component's script execution order ahead
of this manager if overriding execution orders in the project.

Direct native consumers can use `NativePreparedHostPool.Create`, `Acquire` and
`NativeSpawnableHost.Dispose`. Dispose playbacks and pools on their creating
thread. Pool release returns Busy while playbacks are checked out and retains
the handle for retry. The Unity manager retires its pools after outstanding
playbacks return when it is destroyed.

## Unreal

The Libera Effect component exposes **Use Prepared Hosts**, **Prepared Host
Capacity** and **Preparation Workers** under
`Libera Runtime|Performance`. Call the Blueprint **Prewarm** action
while the game loads; without it, playback memory is created when an effect plays.
It does not prepare shaders.

Game-world components gather simulation after publishing frame inputs. A shared
world service joins UE task jobs at `OnWorldPostActorTick`, then publishes rendering
and after it the events of all effects. Editor/manual preview paths retain their immediate behavior.
World cleanup drops cache ownership; live leases retain their backing pools.
CPU Sprite material bindings remain explicit: provide
`builtin:cpu-particle-alpha` or `builtin:cpu-particle-additive` with the blend,
two-sided, instanced-mesh and Texture-parameter contract in the Unreal usage
guide. Pool preparation does not replace engine resource binding.

## Godot

Prepare a package from a `LiberaFxEffect` in the scene tree during loading:

```gdscript
$LiberaFxEffect.package = preload("res://effects/fountain.lfxp")
var result: int = $LiberaFxEffect.prewarm(8, 4)
if result != 0:
    push_error("Effect preparation failed: %s" % result)
# Later, every effect with this package uses the matching prepared pool.
result = $LiberaFxEffect.play()
```

Normal `_process` playback gathers independent players into one internal
scene-tree world. Its late process priority joins simulation before updating
rendering. Stop or restart invalidates queued work's
presentation identity. Unprepared packages retain ordinary creation. A loader
can prepare a nondefault capacity once; subsequent players share a compatible
pool by package content and host settings. Stop a live playback before replacing
it when no spare pool slot is reserved; a failed replacement preserves the live
playback. Starting a valid new package discards the previous terminal event queue.

## Verification and measurements

Inspect actual playback, rather than assuming preparation implies pool use:
Unity exposes `UsesPreparedStorage` and `LastSimulationBatchSize` on the
component; Unreal exposes `UsesPreparedStorage()` and `LastSimulationBatchSize`.
Godot `get_render_stats()` adds `prepared_host`,
`simulation_shared_frame_effects`, `simulation_workers` and `simulation_world_advance_ms` (#251: the shared world's last advance).

`liberafx_effect_world_tests` accepts compiler-produced CPU package paths. It
checks reused/prepared hosts against the interpreter, external scheduler
acceptance/rejection, owner/debug/duplicate guards, clock scaling, retirement,
Stop/Force and cache eviction. The C ABI pool tests additionally exercise shared
frames with stale handles and invalid reserved flags. The release gate includes
these fixtures under AddressSanitizer.

Extended preparation tests cover repeated nested ownership/capture/retirement,
subtree Force, child CPU storage return, static and animated procedural mesh
emission in canonical and Z-up (X forward) bases, and fresh versus shared/reused snapshots.
`liberafx_prepared_execution_tests` also checks callback policy identity,
independent permissions, mixed owner/worker execution and exact cleanup.
The allocation counter covers acquire/return with active child CPU systems.

Windows acceptance of the extended paths used Unity 7000.0.0a16 with the
isolated D3D11 unlit SRP (eight hosts), Godot 4.7.2/OpenGL (16 players), and
Unreal 5.7's `Libera.Runtime.SharedSimulation` (eight components). Both a
time-varying procedural mesh emitter and a nested CPU-retention fixture used
prepared storage and shared frames. Unity/Godot additionally verified visible
pixels, queued Stop/restart, reuse and framebuffer clearing. Unreal verified
its task/scene integration with explicit alpha/additive material bindings;
this is not a cooked-player or framebuffer-equivalence test.

The existing performance tool accepts `--world-workers 1..16` alongside `--bulk`:
Acceptance and benchmark sources live in the development repository; the source
SDK's default build does not bundle those test/benchmark executables.

```powershell
liberafx_particle_host_benchmarks.exe CpuFountain-aot-1000.lfxp 32 600 --bulk
liberafx_particle_host_benchmarks.exe CpuFountain-aot-1000.lfxp 32 600 --bulk --world-workers 4
```

Use the same fixture, hardware, backend and instance count when comparing.
Worker preparation, host preparation, births, steady simulation, snapshot reads
and drawing are separate costs. Existing [Core-only measurements](particle-performance.md)
do not establish a speed advantage over Niagara or another engine renderer.

## Observed acceptance for this integration

Windows, Ryzen 9 9950X, MSVC Release, 30 warmup frames followed by 600 measured
frames, three alternating runs of the same binary-preoptimized Fountain:

| Workload | Serial simulation (median mean, ms) | Shared four-lane simulation (median mean, ms) | Shared p95 (median, ms) |
| --- | --- | --- | --- |
| 1,000 particles × 32 hosts | 0.2771 | 0.0846 | 0.0969 |
| 10,000 particles × 8 hosts | 0.6735 | 0.1852 | 0.2544 |

All checksums matched. Snapshot extraction is separate: approximately 0.11 ms
for 32,000 particles and 0.27 ms for 80,000. The table excludes drawing, engine
frame work, loading and pool preparation. Four lanes include the calling thread;
this is not a four-thread pool attached to every effect. Raw local results live
in ignored `build/shared-world-benchmarks-final.json`.

- Core CTest: 31 passed; six compiler-fixture-dependent cases skipped by the
  default invocation. Explicit batch/interpreter, pool, C ABI and effect-world
  fixtures passed separately. AddressSanitizer checked the shared/pool paths.
  The allocation counter also covered joined Core frames after preparation.
- Released 2026.11.63 AoS DLL versus the new SoA DLL: seven CPU fixtures matched
  snapshots, timings, events and error outcomes in canonical and Z-up (X forward) bases,
  including pause/slow, retirement and error cases.
- Godot 4.7.2, RX 6700 XT/OpenGL: 16 prepared players shared a frame with at most
  four lanes. A nondefault reservation was shared by newly created players;
  exhaustion, queued Stop/restart identity, reuse and framebuffer clearing passed.
  An event-producing one-slot pool could start subsequent playbacks after its
  previous terminal queue was replaced.
- Unity 7000.0.0a16, RX 6700 XT/D3D11, isolated unlit SRP: eight prepared components
  shared a frame. Queued Stop/restart invalidation, reuse, visible framebuffer
  output and Stop clearing passed. This does not certify Built-in RP or URP.
- Unreal 5.7: the Editor plugin built and
  `Libera.Runtime.SharedSimulation` passed with eight prepared components, UE
  tasks, queued pause clock preservation and Stop/restart identity. The test
  supplies the explicit CPU material binding and does not measure framebuffer
  equivalence or a cooked player.
- MCP authoring transitions, the operator-skill installation/update suite and
  documentation-link checks passed. These checks do not exercise console SDKs.
