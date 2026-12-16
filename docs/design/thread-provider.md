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

## 2. C++ API (`liberafx/platform/LbThreads.h`)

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

## 6a. Scheduling order: a static weight, then measured time (user, 2026-12-16)

The user asked for a cost weight known at compile time in the package, used for the first frames, then replaced by
the measured time of each effect.

- **Static weight.** The compiler writes one cost weight per effect into the package (format version stays 1): per
  CPU system, the VM instructions of its stages × the expected live particles (spawn rate × mean lifetime, plus
  bursts, capped by capacity), plus a fixed amount per renderer, topology and Field; GPU systems count only their
  dispatch. The formula is in this note's appendix once built.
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
  nodes × instances and their particles. The package does not carry a compiled weight yet (see Leftovers).
- Each host keeps the EWMA (weight 1/4) of its effect-world advance time (`SpawnableHost::measuredAdvanceSeconds`).
  The world learns seconds per work unit from the measured effects (EWMA). Every effect's cost is then in seconds:
  its own EWMA, or its work × seconds per work unit when it is new. The parallel phase sorts by that cost (LPT; the
  lanes claim the next effect). An effect is big when its cost is at least `bigEffectWork` work units and more than
  one lane's share of the frame.
- `EffectWorldOptions::schedule`: `Adaptive` (default), `Static` (work estimate only), or `None` (frame order). The
  native test runs all three and compares them bit for bit. On a loaded machine their timings were within noise
  (120 fixture effects, 7 workers: 58 to 66 ms).
- `EffectStatistics::scheduleWork` / `scheduleCostNs` (C++ only for now).
- **Leftovers.** The compiled static weight in the LFXP (a header flag and a u64, written by
  `SpawnableGroupPackageBinary`, with the formula above). Exposing the weight and measured time through the C ABI
  statistics, the engines' statistics and MCP. A timing comparison on an idle machine.

## 7. Shutdown

- Form A: nothing to stop; the world never calls the function after it is destroyed.
- Form B: the engine calls `stop()` (wakes all workers, `workerMain` returns), joins its threads, then destroys the
  object. A world or host that still uses a stopped `WorkerThreads` runs serially. Releasing before stop is refused
  (`Busy`) while a worker is inside `workerMain`.

## 8. Not in scope

The prepared-host pool's preparation threads and its grower / reaper (`LbSpawnableHostPool.cpp`, load time, not per
frame) and the execution debugger's pipe thread (editor only) still use their own threads; moving the pool's
preparation onto `Threads` is a follow-up.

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
- Done: §6a adaptive schedule (EWMA). Leftover: the compiled weight in the package (see §6a).
