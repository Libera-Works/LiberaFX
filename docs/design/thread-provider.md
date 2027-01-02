# Threads come from the game (#251)

Status: design 2026-12-16 (batch 6). Decided with the user on 2026-12-16 (issue #251). Builds on #151 part 3
(`cpu-particle-speed.md`: one CPU particle system's Update on several lanes) and on the shared effect world
(`LbEffectWorld.h`), which every engine already uses to advance all its effects in one call a frame.

## 1. The rule

**LIBERA FX never creates simulation threads.** The game (the engine integration) hands it the threads it may use,
in one of two forms:

| Form | What the engine gives | For |
| --- | --- | --- |
| **A. One parallel-for function** | `parallelFor(user, count, task, context)`: run `task(context, i)` once for every `i` in `0 … count-1`, on any threads, and return when all have run. Plus `lanes`: how many threads it may run at once (the caller included). | engines with a job system: Unreal (`ParallelFor`), Godot (`WorkerThreadPool` group task), custom engines |
| **B. Engine-made workers** | A `WorkerThreads` object made with a worker count. The engine starts that many threads of its own; each calls `workerMain(i)` (C: `libera_worker_threads_main`), which blocks and runs LIBERA FX work until `stop()`. Core then provides the parallel-for itself on those threads. | Unity (the C# side cannot hand a native parallel-for), engines without a job system |

Neither given: everything runs on the calling thread (one lane). There is no Core thread pool any more: the
process-wide lane pool of #151 (`kLbCpuParticleCorePoolDefault`) and the EffectWorld's own `std::thread`s are
removed. The game decides how many threads LIBERA FX uses, their cores, priority and names (they are the engine's
threads, so they show in its profiler).

Why one function and not "enqueue a job": everything LIBERA FX runs in parallel is a fork-join inside one call
(all effects of a frame, or the particle ranges of one system's Update). With a parallel-for the engine writes no
fire/wait/withdraw logic, and the end of the call is the join, so no result can be missed.

## 2. C++ API (`liberafx/engine/Host/LbThreads.h`)

```cpp
using ParallelTask = void (*)(void* context, std::uint32_t index) noexcept;
using ParallelForFunction = void (*)(void* user, std::uint32_t count, ParallelTask task, void* context) noexcept;
struct Threads final {
    std::uint32_t lanes = 1;              // threads the parallel-for may use at once, the caller included; 1 = serial
    ParallelForFunction parallelFor = nullptr;
    void* user = nullptr;
};
void parallelFor(const Threads&, std::uint32_t count, ParallelTask, void* context) noexcept; // serial when not set
class WorkerThreads final {               // form B
    static Result create(std::uint32_t workers, std::unique_ptr<WorkerThreads>& out) noexcept; // 1..15 engine threads
    void workerMain(std::uint32_t index) noexcept; // engine thread index (0..workers-1); returns after stop()
    void stop() noexcept;                  // wakes every worker; workerMain returns; parallel-for runs serial after
    Threads threads() const noexcept;      // lanes = workers + 1 (the caller helps)
};
```

- `EffectWorldOptions::threads` replaces `workers` and `scheduler`; `SpawnableHostOptions::threads` replaces
  `cpuParticleWorkers`, `cpuParticleScheduler` and `cpuParticleCorePool`. `cpuParticlesPerLane` stays.
- The parallel-for of form B: the caller publishes the batch, wakes the workers and runs tasks itself; a worker
  that wakes in time joins, takes tasks from the shared counter and leaves. The caller waits only for workers that
  actually joined, so a worker the engine has not started yet (or that is busy elsewhere) never stalls a frame.
  One batch at a time (a second concurrent caller runs its batch serially).
- `JobScheduler` stays only where a job really is asynchronous (`Instance::updateAsync`, the execution debugger).

## 3. C ABI

```c
typedef void (LIBERA_INTEROP_CALL *LiberaParallelTask)(void* context, uint32_t index);
typedef void (LIBERA_INTEROP_CALL *LiberaParallelFor)(void* user, uint32_t count, LiberaParallelTask task, void* context);
typedef uint64_t LiberaWorkerThreadsHandle;
libera_worker_threads_create(uint32_t workers, LiberaWorkerThreadsHandle* out);
libera_worker_threads_main(LiberaWorkerThreadsHandle, uint32_t index);   /* blocks on the engine's thread */
libera_worker_threads_stop(LiberaWorkerThreadsHandle);
libera_worker_threads_release(LiberaWorkerThreadsHandle);                 /* after every main has returned */
```

- `libera_effect_world_create(maximumEffects, LiberaWorkerThreadsHandle workerThreads)`: the second argument was
  `workers` (Core threads); it is now form B's handle (0 = one lane).
- `LiberaEffectWorldOptions` (`libera_effect_world_create_ex`): `workers` → `lanes`, `enqueue` / `enqueueContext` →
  `parallelFor` / `parallelForUser` (form A), plus `workerThreads` (form B). Prerelease: no old layout reader.
- `LiberaSpawnableHostOptions`: the #151 fields `cpuParticleWorkers` / `cpuParticleThreadPool` become `lanes`,
  `parallelFor`, `parallelForUser`, `workerThreads` (a host advanced on its own; hosts in an effect world use the
  world's threads).
- A world or host keeps a reference to its `WorkerThreads`; release it only after them.

## 4. Work units: one flat parallel-for, never nested

`EffectWorld::advance` (unchanged order of the frame: gather inputs, Field capture, advance, publish) runs the
hosts in up to three phases, each one flat parallel-for or serial loop; a phase never starts a parallel-for from
inside another:

1. **Small effects in parallel.** Every worker-safe host whose work estimate (`simulationWorkEstimate`) is below
   the big-system threshold is one task of one parallel-for, smallest first (rotation among equals, as today). A
   host in this phase runs its systems on one lane.
2. **Big effects, one at a time, with lanes.** A worker-safe host above the threshold (`2 × cpuParticlesPerLane`
   live particles, i.e. one that would use at least two lanes) is advanced on the calling thread with the world's
   threads as its lanes: its large Update stages are the parallel-for (#151 part 3). With a single big effect this
   is exactly #151; with 100 small ones it is phase 1 alone.
3. **Owner-affine hosts** (callbacks that are not worker-safe) on the calling thread, in frame order, with lanes as
   in phase 2 (the lane kernels run no host callbacks).

A host's lanes split one Update stage into slot ranges, and every Update stage joins before the next, so the
particle ranges of a big system cannot share one parallel-for with whole effects without turning `advance` into
resumable stages. The three phases give the same thing without nesting: every lane is busy in each phase, and a
frame of many small effects pays one join.

## 5. Determinism

Within one `advance` the hosts are independent (each reads the frame-start Field snapshot and its own state; the
World Field publish happens after the join). Lanes are bit-identical for any lane count (#151). So the results are
bit-identical for any thread count and either form. Tests: 120 effects (fountains of different sizes, two of them big
enough for lanes) advanced for 120 frames with serial, form A (2 and 8 lanes, a test parallel-for on std::threads)
and form B (1 and 7 workers): every particle of every effect equal bit for bit, plus the lifecycle counts.

## 6. Engines (the gather point)

All three already gather every effect of a world into one `EffectWorld::advance` a frame (Unreal
`LiberaSharedEffectWorld.cpp`, Godot `LiberaSharedEffectWorld` node, Unity `LiberaFxSharedSimulation`); only the
thread source changes. The order against camera, draw and game events stays as it is: the advance runs where it runs
today, after game logic of the frame and before render data is published; events are dispatched after the join on
the engine thread.

| Engine | Form | Lanes | Where |
| --- | --- | --- | --- |
| Unreal | A: `ParallelFor` on the task graph (the game thread helps) | task graph workers + 1, at most 16; `libera.Threads.Lanes` console variable (0 automatic, 1 off) | `LiberaSharedEffectWorld.cpp`; a component's own host (not shared) gets the same threads |
| Godot | A: `WorkerThreadPool::add_native_group_task` + `wait_for_group_task_completion` (the main thread waits) | processor count, at most 16; project setting `libera_fx/threads/lanes` (0 automatic, 1 off) | `LiberaSharedEffectWorld` |
| Unity | B: `LiberaFxWorkerThreads` starts background `System.Threading.Thread`s named `LiberaFX Worker n` that call `libera_worker_threads_main`, stopped and joined on quit and domain reload | `LiberaFxWorkerThreads.WorkerCount` (default processor count − 1, at most 7; 0 = one lane), set before the first effect plays | `LiberaFxSharedSimulation` |
| Custom | A or B | the game's | `custom-engine.md` |

**One task for each lane in Unreal (#394, 2026-12-27).** `ParallelFor` puts several indices into one task when it is asked for more
indices than there are workers. The effect world advances on a worker and asks for workers + 1 lanes. So on a PC with up to 15
workers each task got two lanes, one after the other, and the last task was kept for the thread that called. With 5 workers the
simulation ran on two threads and three were idle. `RunParallelFor` now says `EParallelForFlags::Unbalanced` when there are fewer than two
indices for each worker: one task for each index. `Libera.Runtime.ThreadLanes` checks that more than half of the lanes run at once.

500 fountains with 1,000 live particles each, packaged game on a quiet machine, two rounds, ms per frame (round 1 / round 2). Measured with
one task for each index in every call:

| | Cores | Before | One task for each index |
| --- | --- | --- | --- |
| Game thread | 6 | 28.5 / 28.3 | 23.8 / 23.8 |
| Render thread | 6 | 6.6 / 6.5 | 9.2 / 9.2 |
| Game thread | 16 | 21.6 / 22.1 | 22.4 / 22.8 |

On 16 cores only the packing of the sprites changed (64 jobs, one task each instead of two in a task), so calls with many indices keep the
engine's own grouping. The render thread waits longer on 6 cores because all workers are busy; the game thread still decides the frame.

Still open: a big effect alone in the world cuts its particles into as many equal parts as there are lanes. On a worker that is one part
more than there are threads, so one thread does two parts.

## 6a. Scheduling order: a static weight, then measured time (user, 2026-12-16)

The user asked for a cost weight known at compile time in the package, used for the first frames, then replaced by
the measured time of each effect.

- **Static weight.** The compiler writes one cost weight per effect into the package (format version stays 1). The
  formula as built is in §6b.
- **Measured time.** Each host keeps a smoothed time of its own advance (EWMA). After the first frames it replaces
  the weight.
- **Use.** Phase 1 hands out tasks longest-first from a shared counter (the lanes pull the next index), and the same
  cost decides which effects are big enough for phase 2. Order and lane assignment never change a result (the hosts
  are independent): the bit-equality test also runs with shuffled and reversed orders. Measured time is used only for
  scheduling, never for anything that changes output (unlike #233's budget, which counts only).
- Statistics and MCP show the weight and the measured time per effect.

**As built (2026-12-16).**
- Before an effect is measured, its cost is the run-time work estimate `SpawnableHost::simulationWorkEstimate()`: the
  parent program's nodes, plus live CPU particles (reserved capacity before the first advance), plus each template's
  nodes × instances and their particles. A package with a compiled weight (§6b) is ordered by that weight instead.
- Each host keeps the EWMA (weight 1/4) of its effect-world advance time (`SpawnableHost::measuredAdvanceSeconds`).
  The world learns seconds per work unit and seconds per weight unit from the measured effects (EWMA). Every effect's
  cost is then in seconds: its own EWMA, or, when it is new, its weight × seconds per weight unit (work × seconds per
  work unit when the package has no weight). The parallel phase sorts by that cost (LPT; the
  lanes claim the next effect). An effect is big when its cost is at least `bigEffectWork` work units and more than
  one lane's share of the frame.
- `EffectWorldOptions::schedule`: `Adaptive` (default), `Static` (the compiled weight, or the work estimate without
  one; never measured time), or `None` (frame order). The
  native test runs all three and compares them bit for bit. On a loaded machine their timings were within noise
  (see §9 for ms per frame).
- `EffectStatistics::scheduleWork` / `scheduleWeight` / `scheduleCostNs`, also at the end of the C ABI
  `LiberaEffectStatistics` (written when `structSize` reaches them), in Unreal `FLiberaEffectStatistics`
  (`ScheduleWeight`, `ScheduleMs`), Godot `get_statistics()` (`schedule_weight`, `schedule_ms`), Unity
  `LiberaFxEffectStatistics` (`ScheduleWeight`, `ScheduleMs`) and MCP `libera_statistics` (`schedule.work`,
  `schedule.weight`, `schedule.measuredMs`; measuredMs is 0 there, as the editor plays one effect without a world).
- **Timing on a quiet machine (#259).** `liberafx_thread_provider_tests <batch fixtures> --schedule-timing 15`
  under the measuring lock: form B, 7 workers (8 lanes), the three orders interleaved over 15 rounds, median (fastest
  to slowest) ms per frame for the whole world:

  | Set | Adaptive (measured time) | Static (weight only) | Frame order |
  | --- | --- | --- | --- |
  | 120 mixed CpuFountain effects (100 to 10000 particles) | 0.250 (0.236–0.278) | 0.275 (0.249–0.319) | 0.271 (0.254–0.327) |
  | 119 small + one 10000-particle effect last, no big phase | 0.202 (0.200–0.208) | 0.202 (0.199–0.208) | 0.268 (0.263–0.279) |

  With one heavy effect last in frame order, any cost order starts it first and the frame is 25 % shorter; the
  compiled weight alone is enough there. With many mixed effects only the measured time helps (8 % over frame
  order); the weight alone is no better than frame order there. A likely reason (not measured separately): the
  test plays each effect at a time scale of 0.5 to 1.5, which changes its cost, and the weight does not see that.
  Adaptive stays the default.

## 6b. The compiled cost weight (as built)

- Package: header flag `kLbPackageHeaderCostWeight` (128); a u64 follows the seeds, before the asset identity.
  Never 0 when present (the reader rejects 0); a package without the flag has no weight. Written by
  `SpawnableGroupPackageBinary`, read by it and by `loadSpawnablePackage` (`SpawnablePackage::costWeight`); the host
  gives it as `SpawnableHost::costWeight()`.
- Formula (`Converter/Cpu/PackageCostWeight.cs`, over the lowered graph, every level): 1 per node, and per CPU
  Particle system its capacity × ⌈stage nodes / 8⌉ (at least 1) plus its stage nodes. It is in the unit of the work
  estimate (nodes + particles): a typical system weighs about its capacity. Rate and lifetime are graph-driven
  (Emission stage, Update program), so the capacity, the most particles a system can hold, stands for them; GPU
  systems count only their nodes, because their work is not on the CPU threads.
- Only the order uses it, never a result. Tests: `--package-cost-weight` (.NET: formula, round trip, the flag left
  out without a weight, and the native statistics and MCP report carry it); `liberafx_thread_provider_tests` with
  fixtures reads `CpuFountain-N.weight` (written next to each fixture by the compiler) and checks that the loaded
  package, the host and the scheduler's statistics carry that weight.

## 7. Shutdown

- Form A: nothing to stop; the world never calls the function after it is destroyed. A pool waits for its background
  job (growth, freeing) in its destructor, so the background function's thread may finish it after the frame.
- Form B: the engine calls `stop()` (wakes all workers, `workerMain` returns), joins its threads, then destroys the
  object. A world or host that still uses a stopped `WorkerThreads` runs serially. Releasing before stop is refused
  (`Busy`) while a worker is inside `workerMain`. `stop()` runs the background jobs still queued on the stopping
  thread, so a pool waiting for one never hangs; after `stop()` no job is taken (the pool does that work itself).

## 8. The prepared-host pools on the game's threads (#259, as built)

Core starts no thread of its own anywhere now; `liberafx_no_core_threads` (a source check of `Core/Source`) fails
when one appears. The only exception is the execution debugger's pipe thread (editor only), marked in the source.

- `Threads` has an optional background function, `background(user, task, context)`: it runs `task(context, 0)` once
  on another thread, later, and returns false when it will not (Core then does that work itself). C ABI:
  `LiberaThreads.runInBackground` (`Playback.h`), a struct with `structSize`.
- `SpawnableHostPoolOptions::threads` (C ABI `libera_spawnable_host_pool_create_ex`; for every pool of a prepared
  cache `PreparedPlaybackCache::setThreads`, `libera_prepared_cache_set_threads`). The parallel-for prepares hosts
  (at most `preparationWorkers` lanes); the background function grows the pool (a chunk, when fewer than a quarter of
  one stay free) and frees the hosts `trim` removed. Without a parallel-for, preparation runs on the owner thread;
  without a background function, growth happens in the acquire that finds no host free and freeing in `trim`.
- Form B fills the background function itself: `WorkerThreads` queues the job and an idle worker runs it (a frame's
  batch first). A queued job always runs: `stop()` runs those left.
- Engines: Unreal `FLiberaTaskScheduler::GetGameThreads` (a `UE::Tasks` background task) for its prepared cache;
  Godot `godotThreads` (a `WorkerThreadPool` task, collected once finished) for `prewarm`; Unity its
  `LiberaFxWorkerThreads` handle for the prepared cache and `NativePreparedHostPool`.
- Tests: `liberafx_spawnable_host_pool_tests` (`gameThreads`: growth and freeing as jobs on the game's threads,
  never the owner's; a refused job grows in the acquire; a pool destroyed during a job waits; form B),
  `liberafx_prepared_execution_tests` (parallel preparation on the game's workers) and
  `liberafx_interop_playback_tests` (`libera_prepared_cache_set_threads`, `libera_spawnable_host_pool_create_ex`).

### 8a. What is read once for an effect (#394, 2026-12-27)

A start read the whole package again: the render configurations and the GPU programs are texts, and some of them were read up to
four times in one start. For the largest sample that was 5 of the 5.4 ms that Core needed. Now an `EffectPlan`
(`liberafx/engine/Host/LbEffectPlan.h`) is a loaded package with what was read from it. Nothing in it changes, and every host and
engine component of the effect shares it.

- **Found by the bytes of the package.** `EffectPlans::get` compares all of them, so a package that was changed or loaded again with
  other bytes never gets the old plan.
- **Any thread.** Packages load side by side. A thread that asks for one that another is loading waits for it. A text is read by
  the first that asks for it, under the plan's lock.
- **It goes with its last user.** The list of plans owns none of them. The asset of an effect holds the plan that it was
  played with, until its bytes change or it goes: the asset in Unreal and Unity (`libera_effect_plan_hold`), the package resource in
  Godot (`plan`).
- **All that an engine reads from a package at a start comes from it**: the draws, the GPU programs and the procedural resources of a
  scope, and the Signals and properties (`EffectPlan::gameIoPorts`). The questions of the C interface about the bytes of a package find
  the held plan, too; `packageReadings` counts the readings for the tests. The identity for the step debugger is made when one connects. Unity asks with the host and the scope (`libera_spawnable_host_render_description`, `libera_spawnable_host_gpu_payload`).
- **`Prewarm` reads it all.** `EffectPlan::readAhead` (`libera_effect_plan_read_ahead`, any thread) reads what a start will ask for,
  and the asset holds it. Until 2026-12-27 `Prewarm` made the hosts only, so the first start after it read every text on the game thread.
- **The asset reads it when it is loaded** (#589, 2027-01-02). In a game each engine calls `EffectPlans::readAtLoad` (`libera_effect_read_at_load`) where it loads
  the asset of an effect: `PostLoad` in Unreal, `OnEnable` in Unity, in Godot the property `import_checked`, which comes last. One of the game's threads reads the
  package, the Signals and properties, the CPU particles with the project's nodes, the draws and the GPU programs, and the asset holds them. So `Prewarm` is for hosts and for
  what the engine makes, not for reading.
  - Core holds the rule of the lifetime, so an engine never waits: the work has its own copy of the bytes (the one that the list of plans keeps) and knows its owner
    weakly. An asset that goes before a thread came to it is not read.
  - A start that comes while the package is read waits for the rest (`EffectPlans::get`). Before, both read it.
  - Without a thread that takes the work it is done at the load. So also on a thread of Godot that loads resources: it is no thread that a game waits for.
  - Unity's workers start for it before a game may have set `WorkerCount`. Until an effect plays, a new count starts them again.
  - The editors do not read at load: they load every effect of a project, and few of them play.
  - The first reading also makes the tables that Core has once in a process (its nodes, its GPU instructions), so no first play makes them.
  - An effect with soft libraries has only its package read: what it plays is another package, known when they are bound.
  - It takes memory for each effect that is loaded and does not play: the plan with a copy of the package's bytes. Not measured yet.
- **A render configuration is parsed once** for its three readings (host, draws, GPU programs); the parsed tree goes when all three
  have had it. Before, a first start parsed it three to four times.
- **Two readings of a package** (#652). A large package is mostly the data of its libraries, and most of its reading was the SHA-256 that
  compares each of them with its key. An engine's import makes that check once (`packageMayBeImported`), so the asset's own bytes are read
  without it: `EffectPlans::getImported`, `libera_effect_plan_hold_imported`. Everything else is checked as before. Bytes from
  elsewhere, such as a live preview and a custom engine's file, take `EffectPlans::get` and
  `libera_effect_plan_hold`, which check everything; whoever does not choose gets those. Unity and Godot keep with the asset that its import
  has checked it (`importChecked`, `import_checked`; other bytes drop it); in Unreal `SetPackageBytes` checks every package.
- **Effects with soft libraries** (#589). What they play is another package: that of the asset with the key of a library in each slot.
  `EffectPlans::bind` (`libera_effect_plan_bind`) makes it from the plan that the asset holds, in one reading for all slots and without a hash: only the keys
  of the slots are other bytes. The plan of the asset knows what was bound to it by the keys of the libraries, so the next start with the same
  libraries reads, writes and hashes nothing. The asset holds both plans. Before, each start read the package twice for each slot, made the SHA-256 of each
  library and of all that is embedded, and read the result once more.
  - The key of a library is made when the library is registered, that is when the engine loads its asset. To keep it from the import is not built.
  - The first start with a library still reads the bound package on the game thread, unless the game calls `Prewarm`.
- A text that cannot be read is not kept: the next start says the same error again. When the project's own GPU operators change, the
  programs are read again.

Measured in the editor program of Unreal, on a PC that was not quiet, call of the start in ms (median):

| | Before | With the plan |
| --- | --- | --- |
| 1 start, component kept | 1.2 | 0.8 |
| 20 starts, component kept | 9.1 | 3.1 |
| 20 starts, prepared hosts | 9.0 | 4.0 |
| 20 starts, new components | 11.5 | 7.9 |

Measured in Godot, on a PC that was not quiet, call of `play()` in ms (median of 20 starts, two rounds). Before: the plan held only
while the effect plays, and the draws read at each start.

| | One after the other | 20 in one frame |
| --- | --- | --- |
| LightningStrikeToon | 41.9 and 39.4, now 7.9 and 10.1 | 48.2 and 27.2, now 3.6 and 4.2 |
| LightningStrike | 13.4 and 13.2, now 3.3 and 4.2 | 9.9 and 9.8, now 2.6 and 3.9 |
| GpuPointSetBand | 4.0 and 3.7, now 2.1 and 3.8 | 3.2 and 3.1, now 2.5 and 3.0 |

The same in the editor of Unity (play mode, call of `Play()`). Before: the start read the texts each time.

| | One after the other | 20 in one frame |
| --- | --- | --- |
| LightningStrikeToon | 42.2 and 43.3, now 12.6 and 13.3 | 35.1 and 39.1, now 9.9 and 12.3 |
| LightningStrike | 19.4 and 19.8, now 10.0 and 10.3 | 14.6 and 16.8, now 6.6 and 7.0 |
| GpuPointSetBand | 4.5 and 4.7, now 3.1 and 2.9 | 4.2 and 4.4, now 2.7 and 2.5 |

**The first start** of LightningStrikeToon (851 KiB, of which 802 KiB are one render configuration), in the editor of Unity, another
effect played before it, PC not quiet, two runs each, ms:

| | Without `Prewarm` | After `Prewarm` | `Prewarm` itself |
| --- | --- | --- | --- |
| Before the plan | 53 and 84 | 71 and 47 | 20 and 14 |
| With the plan, not read ahead | 48 and 49 | 49 and 44 | 13 and 11 |
| Read ahead by `Prewarm` | 50 and 53 | 13 and 14 | 38 and 37 |
| The text parsed once | 32 and 25 | 44 and 22 (the 44 had a stop of 38 ms outside of our reading) | 13 and 20 |

An earlier measurement said that the first start in Unity had become slower with the plan (117 to 133 ms); it did not show again.

Where the first start without `Prewarm` goes now, of 25 to 32 ms: about 14 to 16 reading the package (parsing the text alone is about 9),
9 to 10 making Unity's objects, the rest the host and the first step. Later starts take 13 to 18, nearly all of it Unity's objects.
GpuPointSetBand is different: 28 to 44 ms after `Prewarm`, 3 to 5 later. Its texts take 2 ms; the rest is the first use of its compute
shaders and buffers, which `Prewarm` does not make ready in Unity.

The first start in Godot, three runs each, and in the editor program of Unreal (a fountain, two runs), ms:

| | Without `Prewarm` | After `Prewarm` | Later starts |
| --- | --- | --- | --- |
| Godot, LightningStrikeToon | 14 to 16 | 4.7 to 4.8 | 6 to 11 |
| Godot, LightningStrike | 7 to 8 | 2.4 to 3.1 | 1.4 to 2.5 |
| Godot, GpuPointSetBand | 99 to 128 | 54 to 59 (first use of its compute shaders) | 0.8 to 1.7 |
| Unreal, fountain | 0.9 and 1.7 | 0.6 and 0.7 | 0.7 to 0.9 |

**Still open:** a game should parse no text at all (#589): the exporter writes what the readings give. That saves the parsing and
most of the reading.

Tests: `liberafx_effect_plan_tests`, `liberafx_damaged_library_tests` (every part of the library data damaged, read without the keys), and `plans()` in `liberafx_spawnable_package_tests` (same bytes, changed bytes, eight threads at
once, the end of the last user), which needs compiled packages. `liberafx_interop_gpu_payload_tests` compares what a host gives with
what the text itself gives, for each scope of the compiled packages.

## 9. Progress (2026-12-16, branch feat/251-threads)

- Done: Core (`LbThreads`, `WorkerThreads`, C ABI, EffectWorld phases). An effect is big when its work is ≥
  `bigEffectWork` **and** more than one lane's share of the frame's worker-safe work. Many similar effects stay in the
  parallel phase, because one effect per lane beats lanes inside each effect. `EffectWorldStats` gives the
  time of each phase.
- Done: native `liberafx_thread_provider_tests`. Without fixtures it runs 120 built-in effects; with the batch fixtures
  it runs 120 CpuFountain effects. Each set is bit-identical on 1 thread, form A with 2 and 8 lanes, and form B with
  1 and 7 workers, in order, reversed and shuffled.
- Done: Unreal `ParallelFor` (`libera.Threads.Lanes`) and `Libera.Runtime.ThreadProvider`. 100 Fountain-1000 effects:
  EffectWorld advance 3.6 → 1.07 ms. The serial per-component `RefreshRendering` hand-off (about 16 ms) is #256.
- Done: Godot WorkerThreadPool (`libera_fx/threads/lanes`) and `thread_provider_smoke`. World advance 4.75 → 0.54 ms.
- Done: Unity form B (`LiberaFxWorkerThreads`, used by the shared simulation, the preview world and host options)
  and `LiberaThreadProviderVerification`.
- Done: §6a adaptive schedule (EWMA), §6b compiled weight in the package, weight and measured time in the C ABI,
  engine statistics and MCP.
- Native, 120 CpuFountain fixture effects (100 to 10000 particles, about 50 500 live at the last frame), ms per frame
  after 20 warm-up frames, whole world: 1 lane 1.08; form A 2 lanes 0.56, 8 lanes 0.21 to 0.23; form B 7 workers
  (8 lanes): adaptive 0.23, static weight 0.27, frame order 0.25 (a busy machine; the three are within noise).

## 10. The render hand-off and the async advance (#256, as built)

Measured first (Unreal 5.9, 100 Fountain effects, ~100k live particles, steady state: 180 frames fill the effects, the next
150 are timed). Times are ms per frame (`Libera.Runtime.ThreadProvider`, `LiberaHandoffTimings`):

| | Post-tick | Advance | Complete (render hand-off) |
| --- | --- | --- | --- |
| Before, 1 thread | 14.9 | 2.6 | 12.3: stage 12.0 (sprite read 5.4, pack 1.8, Procedural Material upload 0.9, prelude 0.7, submit 0.26), statistics 0.2 |
| Before, automatic threads (31 lanes) | 10.8 | 0.45 | 10.35 |
| After, automatic threads | 2.8–4.1 | 0.42–0.49 | 2.4–3.6: prepare 1.2–2.0 on the game's threads, stage 1.0–1.4 on the game thread |
| After, async advance | 0.02–0.04 (gather and start) | on a task | wait 0.44 (nothing else ran), complete 2.3, at the end of the frame |

- **Prepare (Unreal).** `PrepareRender` runs `PackCpuSprite` for every advanced component in one flat parallel-for after the
  advance: it reads the particles, packs them for the GPU sprite chain, lays out the Procedural Material texture's bytes, and
  computes the auto-bounds box and reach with the unconnected draw context (the same arithmetic as the game thread). The
  game thread takes the prepared data for LOD Fade variant 0 when instance, system and count match; other variants and
  draws with a connected Draw Matrix row or a Render Texture slot pack on the game thread as before (#236/#249). Material
  parameters are set only when the texture or material changes. `libera.Threads.PrepareRender 0` is the reference: the test
  checks that the render data handed on is the same on 1, 2 and 8 threads.
- **One preparation in Core (#394).** Reading and packing were one loop per engine, and Unreal's ran one item per
  component, so one effect with hundreds of instances was one long job. `CpuSpritePreparer`
  (`liberafx/engine/Renderer/LbCpuSpritePrepare.h`) now does it for any engine: the engine lists the draws of all effects and
  instances (host, scope, system, render program, matrices) with the places their data go, and Core reads, packs and
  computes the position box and the reach on the threads it is given. It cuts the draws into jobs of about equal work, at
  most four for each thread and none under 1,024 particles of work; a draw counts as 32 particles more, and one of more
  than 8,192 particles is spread over several jobs. One small draw starts no job. Each particle has its own place and the
  boxes are combined in particle order, so the bits do not depend on the threads. Core touches no engine object, keeps none
  of the pointers after the call, and allocates only while its tables grow. With the engine stay: which draws are prepared,
  the destination buffers, upload, materials, batching and submission. Unreal is the first user; Godot and Unity still
  prepare each draw on the main thread.
- **Async advance (Unreal).** `libera.Threads.AsyncAdvance` (default 1) in a game world's tick: a tick function
  starts the advance on a task at the start of `TG_PostUpdateWork`. Effects tick in `TG_DuringPhysics`, and Point Sources and
  Field Sources in `TG_PostPhysics`, so everything that the advance reads is there. When an effect queued later than that in the
  last frames, it starts at the post-actor-tick broadcast. (Until #394 the function ran in `TG_StartPhysics`, before the
  effects had queued.) The
  game thread waits at `OnWorldPreSendAllEndOfFrameUpdates` (or the next tick start) and completes the components there:
  the same frame. `JoinAdvance` at the top of every component and world glue entry point waits first. Effects that queue
  after an early start complete the started frame, then advance in a second shared advance (one frame; the next frames
  start after the actors' tick). A frame with a host that is not worker safe advances on the game thread. Core:
  `EffectWorld::claimOwnerThread()` / `libera_effect_world_claim_owner_thread` move the owner to the task and back; the C ABI
  keeps checking hosts against the world's creating thread.
- **Godot.** Steady state, 100 Fountain effects, Forward+: the whole `advance_together` call is 2.4–2.6 ms per frame on
  automatic threads (world advance 0.36–0.38). A parallel particle read before the completions was tried and measured
  2.40 → 2.59 ms (no gain), so it was not kept. An async advance gains nothing there either: the shared world completes
  in the last `_process`, and nothing of the game runs between it and drawing.
  The shared world's `queue` checked for a duplicate by searching the pending list (up to ~500k comparisons a frame with
  1,000 players); it now compares a pass stamp on the player. With 1,000 small effects queued by their own `_process`,
  Godot's process time is 62–67 ms per frame either way (old check 134.5 in its first run, an outlier, and 62.2 in its second;
  stamp 66.2–66.7): the search was not what costs there. The per-player `_process` and completion are (#257).
- **Unity.** Not changed. Reads go through the C ABI's registry lock, so a parallel read needs a batched native read first.
  The shared world completes in `LateUpdate`, right before rendering, so an async advance has little game work to overlap.
- **One big effect (#266).** One effect drawing a fountain at each of 100 Point Source points (~100k live particles in one
  CPU system) cost 20–25 ms per frame on the game thread: its simulation ran in lanes (the big phase), but the prepare
  step ran `PackCpuSprite` as one item per component, so the whole draw was read and packed on one thread. Now
  the preparation splits a draw into pieces of 8,192 particles on the game's threads; each piece reads 256 particles at a
  time into its own small buffers and packs them at once (no frame-sized scratch arrays), and the pieces' boxes and
  reaches are combined in particle order, so the bits do not depend on the thread count. `Libera.Runtime.BigEffect`
  checks particles and render data on 1, 2 and 8 threads against one thread with the render data read on the game thread.
  Unreal 5.9, steady state, under the measure lock (ms per frame, post-tick): one thread 11.5–12.4, 2 threads 5.3,
  8 threads 3.1 (big phase 1.2, prepare 1.8). The simulation alone, native (`EffectWorld` with worker threads, ms per
  frame): ~10k live 0.32 / 0.20 / 0.09, ~100k 3.16 / 2.41 / 0.82, ~500k (capacity 1,000,000) 16.6 / 12.4 / 4.2 on 1 / 2 / 8
  threads. Godot and Unity read a component's particles on one thread as before (Unity reads through the C ABI's lock).
- **The 1,000,000-capacity effect (#267).** It never started: the CPU system's memory check charged every slot a VM for
  both stages (the VM and its work memory), over the 512 MiB system limit at 1,000,000, whatever the
  memory budget. Stages the batch path runs keep one shared VM, so the check now charges a per-slot VM only for a stage
  that does not batch. A system still over the limit is refused with InsufficientWork (`cpu-particle-capacity` in
  limits-and-costs).
- **Many effects vs one effect + points (#256 scaling run):** many separate effects are bound by the render thread and
  the GPU (each effect is its own draw with its own GPU sprite work, #265); one effect plus points stays at the cost of an
  empty scene up to 500 places.

### 10a. On a par with the engine's own particles (#394)

**Goal (user, 2026-12-26):** in Unreal, many effects cost the same as with the engine's own CPU particles, whole frame and game
thread, within 10 %. A project lead has to be able to decide for LIBERA FX.

**What is compared.** 500 fountains with 1 or 1,000 live particles each (`Tools/Benchmarks/Unreal/LiberaEngineComparison`):

- `same` (new): the engine's own particles as the *same* fountain. `CreateAssets` builds it from `engine-fountain-spec.json`: same
  lifetime, size, speeds, gravity, fade, rate, additive blend, one texture times the particle colour. In a picture of 500 x 1,000 its
  mean colour is within 2 % of ours and it lights the same share of the pixels (37.7 % and 37.6 %).
- The template column (kept, so that old numbers stay readable): the engine's fountain template, which has another look. It costs more on the
  GPU than the same fountain (3.7 against 2.8 ms with 500,000 particles, on a shared machine), so it hid a part of the gap there.
- `effects`, `points`, `signals`: ours, as before. `-corelimit=7` runs all of them with 6 worker threads.

**Measured on a quiet machine** (builds of 2026-12-23, template column, 30 worker threads, ms per frame, 500 x 1,000):

| | Whole frame | Game thread | Render thread | GPU |
| --- | --- | --- | --- | --- |
| Engine's own particles (template) | 13.4 | 9.4 | 13.4 | 3.5 |
| 500 effects | 18.9 | 18.5 | 17.2 | 7.1 |
| 1 effect, 500 Signals | 14.3 | 12.6 | 14.3 | 7.2 |

**Where the time without a name went.** 4.9 ms of the 500 effects and 3.2 ms of the Signals were the own time of the engine's
"send all end of frame updates". Scopes on every part of an effect's completion now name it. No part is large by itself: it is
work of 1 to 4 µs that is done once for each effect or each draw. Shares of the completion of 500 x 1 effects (traced on a shared
machine: only the shares count):

| Part, once for each | Share |
| --- | --- |
| draw: the Procedural Material written into the draw's material | 20 % |
| effect: what `StageUpdate` does around the draws (scopes, visibility, views, LOD) | 21 % |
| draw: frame, member and batch key | 20 % |
| effect: statistics | 10 % |
| draw: the Render View | 8 % |
| effect: `Procedural->Update` | 8 % |
| effect: broadcast and events | 7 % |
| effect: the rest | 5 % |

**Done:**

- A draw's Procedural Material is written only when the binding changed (`FLiberaProceduralScope::BindMaterial`). It was about 14
  parameter writes for each draw and frame, each one a search by name.
- A CPU sprite carries the 96 bytes of material values for each particle only when its material reads them: a Custom value, or the
  time of a particle's own effect. Colour, age, lifetime and Random come with the instance anyway. That is 46 % of the bytes that
  the preparation writes, and one more copy of them on the render thread. Core packs the same particle words either way.
- The batch key mixes eight bytes at once instead of a CRC of each value. The traces show no clear gain: most of its time is the
  first look at the material's values in the frame.

Before and after the second step, traced on a shared machine (so only a hint): the game thread waits 3.2 ms instead of 6.1 ms for the
preparation of 500 x 1,000 effects, and 3.3 instead of 5.5 ms with Signals. `Libera.Runtime.DrawBatching` checks that a material that
stays the same is not written again, that values nobody reads are not made, and that the pictures of batched and separate draws are the same.

**Arrays that are kept from frame to frame (#388).** In the editor they had shown no gain: its allocator keeps the pages. A packaged
game has another allocator, which gives large blocks back to Windows and takes them again. So the particles, custom values and material
values of a CPU sprite or model draw now stay with the draw, in two or three frames that take turns (`TLiberaKeptData`,
[limits-and-costs.md](limits-and-costs.md)). Core decides which draws are one without taking memory, too (`LbDrawBatches.h`).

Memory trace of a packaged game, 500 effects x 1,000 particles, 6 cores, mean of 10 frames (counts, so a busy machine does not matter):

| | Allocations a frame | MB a frame | Blocks of 60 KB and more |
| --- | --- | --- | --- |
| No effect | 4,540 | 3.0 | 25 |
| New arrays in each frame | 8,008 | 98.8 | 1,464 |
| Kept arrays | 5,456 | 5.9 | 53 |

What is left above the empty scene is mostly the engine's tick of 500 components (about 500) and small objects of the render graph. A draw that fades between levels of detail or is drawn for
each view alone still makes its own copies.

Time on a quiet machine, the same packaged game (2026-12-27; both rounds, ms per frame). The fix is the one of §6: each lane of the
advance is a task of its own.

| | 6 cores: game thread | render thread | all threads | 16 cores: game thread | render thread | all threads |
| --- | --- | --- | --- | --- | --- | --- |
| Before | 26.9 / 27.3 | 6.4 / 6.5 | 77 / 77 | 21.5 / 20.9 | 9.3 / 9.6 | 171 / 171 |
| The fix | 23.2 / 23.1 | 9.1 / 9.0 | 82 / 81 | 22.3 / 20.8 | 9.6 / 9.3 | 173 / 170 |
| The fix and kept arrays | 16.0 / 16.1 | 8.9 / 8.9 | 64 / 64 | 14.5 / 14.2 | 10.4 / 10.4 | 140 / 139 |
| Engine's own particles, the same fountain | 6.8 / 6.8 | 12.3 / 12.4 | 61 / 61 | 7.3 / 7.0 | 12.9 / 12.5 | 125 / 120 |

The render thread pays for a part of it: 2.6 ms on 6 cores (the fix) and about 1 ms on 16 cores (the kept arrays). The fix changes nothing
that can be seen on 16 cores, where its two rounds are 1.4 ms apart. With one particle for each effect the kept arrays change little
(6 cores: 6.5 to 6.4 ms; the engine's own particles take 3.3 ms). The GPU time stays (6.2 ms, the engine's own particles 2.8 ms).

Where the 2.6 ms come from (traces of the packaged game on 6 cores, before and with the fix): the render thread does not work more
(3.4 and 3.8 ms a frame), it waits longer for tasks of its own render graph (3.2 and 6.1 ms). The engine counts that wait as render
thread time. With the fix our lanes run on all five workers at that moment, and the small set-up tasks of the graph wait behind them.
It does not make the frame longer as long as the game thread is the slower one: the render thread is idle for 19 ms of these 29.
The 1 ms on 16 cores was not traced.

### 10b. Tried and not taken: one pass per world in Unreal (#394, E3)

The engine updates each component through a task of its own: 500 tasks a frame for 500 effects. One tick function per world that
visits the effects in a loop was built, with the order of the visits in Core, and its tests passed. It is not in the product, because a
packaged game got no faster.

500 fountains, packaged game on a quiet machine, 2026-12-27, two rounds, game thread in ms per frame (round 1 / round 2):

| Live particles in each effect | Cores | A tick for each effect | One pass per world | Engine's own particles |
| --- | --- | --- | --- | --- |
| 1 | 16 | 6.2 / 6.7 | 6.0 / 6.8 | 4.4 to 4.8 |
| 1 | 6 | 7.5 / 7.2 | 9.6 / 7.3 | 3.2 to 4.2 |
| 1,000 | 16 | 19.6 / 21.5 | 20.6 / 21.5 | 6.6 to 7.0 |
| 1,000 | 6 | 25.4 / 27.5 | 28.4 / 28.1 | 6.5 to 7.2 |

The rounds differ by up to 2.1 ms, and the build with a tick for each effect always ran first. So the table does not show that the pass is
slower; it shows no gain that would pay for a second way to be updated. The time is in the work done for each effect, not in the
engine's tasks around it. Try it again only when that work has become much smaller.

### 10c. Tried and not taken: a thread packs the sprites of the effect it has just advanced (#394, step 2)

After the advance, a second round of threads packs the particles of all effects for the GPU. In the trial the thread that had advanced an
effect packed its particles too, while they were still in its cache. Core ran a hook after each effect, and the game thread took the
data when the effect had not changed since.

500 fountains with 1,000 live particles each, packaged game on a quiet machine, 2026-12-27, ms per frame (round 1 / round 2, in opposite order).
Both columns have one task for each lane:

| | Cores | Second round | Packed by the same thread |
| --- | --- | --- | --- |
| Game thread | 6 | 23.8 / 23.8 | 23.5 / 23.5 |
| Render thread | 6 | 9.2 / 9.2 | 13.8 / 13.7 |
| Game thread | 16 | 22.4 / 22.8 | 22.0 / 21.2 |
| Processor time, all threads | 16 | 176 / 177 | 150 / 149 |

The particles in the cache do save processor time on 16 cores. The game thread gains almost nothing, because it already helps in the second
round and only waits in the trial. For that the render thread gets slower on 6 cores, and there is a second way to prepare a draw, with its rules for
effects that the game changes meanwhile. Before the lanes of the advance had a task each, the trial cost 5 ms on 6 cores: both rounds then ran on two
threads.

The code is on the branch `perf/394-lane-sprites`.

## 11. Godot: compute shaders compiled once per process (#268, as built)

Every `shader_compile_spirv_from_source` in the Godot integration goes through `cachedSpirv`
(`src/Gpu/LiberaFxGodotShaderCache.*`): the same source text on the same RenderingDevice is compiled to SPIR-V once
per process, and later players reuse the bytecode. The procedural-texture chain also shares its shader, pipeline,
sampler and 1×1 white texture (`procedural_gpu_detail::Shared`), because every Spawnable instance with a procedural
texture made its own. `LIBERAFX_GODOT_SHADER_CACHE=0` turns the cache off for before/after measurements; the test hook
`_test_shader_cache` returns the compile and hit counts (`shader_cache_smoke`).

Forward+, 1000 ElementHits launchers each taking their first hit in one frame (each hit creates a Spawnable instance
with a procedural texture). Before: that frame took 11.5 s (2000 procedural shader compiles, shared machine). With the
SPIR-V cache alone it took 2.36 s; with the shared procedural shader it takes 0.43 s under the measuring lock (#269),
cache on or off, and no shader compiles. What remains is each instance's own procedural texture: its storage buffer,
image and uniform set, plus a render-thread `force_sync` on creation. Creating the 1000 waiting players takes about
1.05 s either way, and their first frame about 9 ms: no shader is compiled at creation. A second GPU player of a package
compiled 6 compute shaders before and compiles none now. Unity (#272) used to clone its procedural ComputeShader per texture (`LiberaFxProceduralResources.cs`), and in the
editor each clone compiled on its own (#253). Now every procedural texture dispatches the one shipped ComputeShader and
binds its buffer, output and inputs right before each dispatch; `Dispatch` takes them as they are at that moment.

`force_sync` is a wait only in a project with `rendering/driver/threads/thread_model` = Separate, which Godot 4.8 calls experimental. With the
default, Safe, there is no render thread: `call_on_render_thread` runs the task at once on the main thread. In a project with Separate an effect with GPU
particles waits at its start, and again in every frame in which it steps (`PackageGpuRenderer::advance`).

**Between starts of the game (#311, as built).** `sharedCompute` keeps the driver's binary of each program in
`user://libera_fx/compute_shaders` (`src/Gpu/LiberaFxGodotComputeFiles.*`), because on Direct3D 12 the step from SPIR-V
to that binary is most of the first GPU play. Godot has no call for this: `shader_create_from_spirv` translates each time,
the setting `rendering/shader_compiler/shader_cache` keeps the engine's built-in shaders only, and a second start of the
same project translated everything again.

- Key: SHA-256 of our format number, Godot's version and commit, the rendering driver, the device's vendor and name, its
  pipeline cache UUID, the graphics driver's version and the source text. Raise the format number when the file's layout or
  the way the binaries are made changes.
- File: magic, key, SHA-256 of the binary, its length, the binary. All four are checked before the device sees a byte. A
  file that fails is deleted and the program compiled. A binary that the device refuses is deleted and compiled once.
- Written beside the target and renamed. The first failed write ends writing for the process; nothing is reported.
- Cleaning: the first write of a process deletes files that no start used for 30 days. A file in use gets a new time once
  a day. Files of another key are not deleted at once, because a PC may switch between two drivers or two games' versions.
- Test projects have the setting off, so runs do not depend on each other; `compute_files_smoke` turns it on in a folder of
  its own.
- The fluids, Post Process, Scene Depth, the copies of the render target layers and the compute topologies go through
  `sharedCompute` too. None of them frees a program: only the cache does. The topologies' local device releases its own
  before it is deleted. `shared_programs_smoke` ends one user of each kind while another goes on.
- Not covered: the three programs with a vertex and a fragment stage (the drawn Fluid 3D volume, render target sprites, the
  layer composite and its depth), which `sharedCompute` does not make.
`LiberaFxProceduralCacheVerification`, a part of `LiberaFxAssetKeepsVerification`, checks that later textures make no ComputeShader object and keep
their own pixels, and the Slash, Shockwave and Beam captures are identical to before. Under the measuring lock, the frame
in which 1000 ElementHits launchers take their first hit is 60 ms before and 59.5 ms after in the editor's play mode:
unlike Godot, a Unity clone of a compiled ComputeShader cost little there. The gain is no per-texture shader object, and no
per-clone compile in the editor (#253). Unreal uses global shaders, compiled once. Materials made per instance (Unity `new Material(shader)`,
Unreal `UMaterialInstanceDynamic::Create`) compile nothing: they reuse the parent's compiled shader, and only the
object is created.
