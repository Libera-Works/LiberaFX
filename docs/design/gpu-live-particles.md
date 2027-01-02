# GPU simulation and Render Graph over the live particles only (#309)

Status: approved plan (2026-12-20). Stage 1 (§6) is built, timed and kept: 0.1 to 0.2 ms faster in heavy scenes, no difference in
others. **Stage 2 was tried and is not built:** the list makes Update 0.5 to 2.3 ms faster only when the live particles lie scattered
in a heavy system, and 0.2 to 0.8 ms slower in ordinary ones (quiet PC, 2026-12-20). Using it only where it helps (#334) is worked out in §13: it can be done, and it is not worth it today.
Stage 3 waits for a small trial together with #330. The rest of this note is the plan as it was approved.
Continues `gpu-children.md` §8 (pools, #278) and §9 (Godot draws
only the live instances, #295).

## 1. What is dispatched today

One thread per particle **slot**, 64 a group, on all three engines, whatever is alive:

| Pass | Threads | Unreal | Godot | Unity |
|---|---|---|---|---|
| Spawn, one system | Capacity | `LiberaGpuParticleDispatch.cpp`; skipped without spawns | `LiberaFxGodotGpuResources.cpp`; skipped without spawns | `LiberaGpuParticleRuntime.cs`; **always** |
| Update, one system | Capacity | same | same | same |
| Spawn, pool | slots in the round's range × Capacity | `LiberaGpuBatchDispatch.cpp`; **always** | `LiberaFxGodotGpuBatch.cpp`; skipped when no member spawns | `LiberaGpuPool.cs`; **always** |
| Update, pool | the same range | same | same | same |
| Render Graph | Capacity, per system and view | `LiberaGpuRenderPasses.cpp` | `LiberaFxGodotGpuRenderGraphs.cpp` | `LiberaGpuParticleRuntime.cs` (`EvaluateRenderGraph`) |

What a thread of a dead slot does: Spawn reads the particle and leaves unless the slot is in the spawn range. Update
reads the particle (80 bytes when this was measured, 32 to 64 since #225 stage 4) and leaves; it writes nothing, not even an event. The Render Graph reads the particle and
writes zeros into its whole Outputs row (#175: the decal readback and other readers of the whole buffer rely on it).

Unreal's Outputs are new and cleared for every evaluation. Godot's and Unity's stay from frame to frame.

Not in this issue: `RenderGraphBatch` (#265) evaluates CPU particles, which are all alive.

## 2. There is no dead list, and slots do not move

The particles are a ring: the host (or PrepareSpawn, #212) gives a range `SpawnStart`, `SpawnCount` that wraps, and a slot
in it that is still alive is skipped. `seedAlive.y` says whether a slot is alive. Particles die in any order (random
lifetimes, kills), so the live slots are no simple range.

**Nothing of this changes.** Only the list of slots that get a thread changes:

- a particle keeps its slot, so the draw order (ascending slots), the sort, ids, seeds, events (indexed by slot), topology
  and named attributes are what they are today;
- the kernel bodies stay. A thread looks up its slot `i` and then runs today's code with that `i`;
- a thread writes only its own particle, registers and event copies, so the order in which threads run, or the
  group they share, cannot change a value.

So the results are identical by construction, and §8 proves it.

## 3. Where the live count is known

Only on the GPU. The host knows births, not deaths, and with GPU event spawns not even births. A count read back is late
and may not decide what is computed. The set changes at two points of a step: after Spawn (more) and in Update (fewer).

**One list per step, built after Spawn and before Update,** serves both passes:

- Update needs every slot alive after Spawn: exactly the list.
- The Render Graph after that step needs the slots still alive (a subset) and the slots that died in this Update, whose
  rows must become zero: both are in the list, and today's kernel already writes zeros for a dead slot.

A list with a few dead slots too many is always correct; a list that misses a live one never is. Hence the rules:

| Case | Rule |
|---|---|
| First step of a frame | build |
| A further fixed step in the frame with spawns (host count, or any event spawn) | build again |
| A further fixed step without spawns | reuse: Update only removes particles |
| No step (paused), further views | reuse |
| Particles written by anything but a step (restart, live transfer, recorded or restored frames, pool slot newly given) | list invalid: full dispatch until the next build |
| Outputs last evaluated with this list or the one built just before it | live only |
| Outputs last evaluated earlier (hidden for a frame, two builds in one frame), for other particles, or never | full dispatch once: rows of particles that died unseen must become zero. Unreal: not needed, its Outputs start cleared |

The full dispatch is today's code and always valid, so every doubtful case falls back to it. With fixed steps that spawn
more than once a frame, Godot and Unity would always take it for the Render Graph; a clear of Outputs before a live
dispatch is the alternative, to be decided by timing (stage 3).

## 4. The list

A new Shader SDK module for all three engines, `gpu-live-particles`, after the pattern of `gpu-live-instances`:

1. **Mark**: one thread per 32 slots, one bit per live slot. Words never cross two pool systems. A system without a step
   in this round keeps its bits (see below).
2. **Blocks**: the live count of every 128 words (only when there is more than one block).
3. **Finish**: one thread. The total, the indirect arguments of Update, and the running sum of the blocks in place.
   #295's Compact adds up all earlier blocks in every thread; a pool chunk has up to 1,024 blocks, so here it reads one sum.
4. **Systems** (pools only): one thread per pool system: the first entry and the indirect arguments of its Render Graph.
   Entries ascend, so each system's live slots are one contiguous part of the list.
5. **Compact**: the live slots, ascending. Dead slots are not written.

Buffers per pool chunk, or per system with its own storage:

| Buffer | Content | Read as |
|---|---|---|
| Bits | 1 bit a slot and the block sums | storage, in these kernels only |
| List | word 0 the total, then the first entry per system, then the slots (4 bytes each) | read-only storage, in Update and the Render Graph |
| Counters (Unreal, maybe Unity) | the arguments, written as storage | copy source only |
| Arguments | 3 words per dispatch | indirect arguments only |

This is about 4.2 bytes a slot beside at least 80 for the particle; it goes into the pool's bytes in the statistics.

**Entries after the total.** A dispatch runs whole groups, so up to 63 threads have no entry. Old entries stand there, and
running one would update a particle twice. Every kernel therefore first compares its thread with the total in word 0. In a
system's Render Graph dispatch the extra threads meet the next system's entries; the range check of the slot rejects
those.

**Pools with several rounds.** With fixed steps a round may step only some systems. The list is always made for a whole
fixed block of pool slots (a chunk; in Unreal as many slots as fit one dispatch), never for the round's own range:
otherwise a second round would overwrite the part of a system it does not step. Because such a system keeps its bits, its
list still holds what died in its last step, so its Outputs rows become zero. "The list built just before" (§3) counts, per system,
only the builds that marked it.

## 5. The kernels

**Simulate.** The 128-byte constant block (Godot's push constants) has one free word (`Reserved`). `SpawnRange` is the thread
mapping of a dispatch: 0 all slots (today), `0xffffffff`
the spawn range (§6), any other value the first word of the list's entries. The list is one more read-only buffer; the writable ones stay at 5 (the limit is 8). One kernel stays one
kernel: no more shader variants to compile.

**Render Graph.** Its constants have room for two words (the system's first-entry word, 0 = full; the first word of the
entries). Entries are pool slots; the local slot is the entry less the system's base. The blended copy of #250 is at base 0
with the same local slots, and it is alive exactly where the current particle is, so the same list holds.

**Registers.** First version: indexed by slot, as today. Indexing by thread would pack them and may be faster for sparse
systems; no result depends on it, so stage 2 measures both and keeps the faster.

## 6. Spawn: the range is known, no list needed

For a host range, dispatch `ceil(SpawnCount / 64)` groups and let thread n take slot `(SpawnStart + n) mod Capacity`. In a
pool, the free words of each system's last Instances row hold where its threads begin, and a thread finds its system by
binary search. No spawns in a round: no dispatch, as Godot does today. A range decided on the GPU (#212) keeps the full
dispatch.

Built: `SpawnRange` `0xffffffff` (`kLbSpawnRangePass`), row 7.y = the system's first thread; Core's
`gpu_batch::assignSpawnThreads` / `spawnThread` are the reference. `SetGpuLiveOnly(false)` (Unreal),
`_test_set_gpu_live_only(false)` (Godot) and `LiberaGpuPool.LiveOnly = false` (Unity) bring back a thread per slot for
comparisons, and the dispatch counts include thread groups. The tests of the GPU children compare both, single and pooled, also
with a range that wraps around the ring.

This helps full systems too (they pay for the whole buffer to spawn a few), needs no indirect dispatch, and is stage 1.

## 7. Indirect dispatch per engine

| | Call | Notes |
|---|---|---|
| Unreal | `FComputeShaderUtils::AddPass(…, argsBuffer, offset)` | The arguments buffer needs `CreateIndirectDesc` (the engine checks the usage flags), and our kernels write structured buffers, so Finish writes Counters and `AddCopyBufferPass` copies them, as the topology draw does. The List and arguments outlive the graph (the renderers evaluate in others), so they are pooled external buffers of the particle owner. The parameter struct needs the arguments as `RDG_BUFFER_ACCESS(…, IndirectArgs)` |
| Godot | `compute_list_dispatch_indirect` | Arguments buffer with `STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT`, as in #295, in the same compute list after a barrier |
| Unity | `ComputeShader.DispatchIndirect(kernel, args, offset)` | The metaball surface already has a kernel write an `IndirectArguments \| Structured` buffer; the topology copies with `CopyBuffer`. Take the first, the second if a graphics API refuses it |

**The #312 rule (Godot on Direct3D 12).** A buffer read in two different ways in one frame with no write in between can
lose the device. So each buffer above has **one** way of being read: the arguments only as indirect arguments, the total
that kernels need stands in the List, Finish reads nothing back from the arguments, and tests read them back only through
`LiberaFxGodotTestReadback.h`. Particles are read and written as storage, as today.

While reading this: #295's `counts` buffer is read as indirect arguments and then as a copy source (into the MultiMesh
command) with no write in between, the pattern of #312, and `gpu_live_instances_smoke` is not among the smokes that always
run on Direct3D 12. No failure is known. Stage 0 runs that smoke there with the debug layer.

## 8. Tests

Equal means bit for bit, between the live dispatch and the full one in the same build (a test switch, like #295's
`setGpuLiveDraw`), on every engine:

- **Particles, custom data, Render Graph Outputs** (the whole buffers, with the zero rows) after each of N steps: one
  system and pooled (1 / 4 / 16), random lifetimes and kills, ring wraps, a slot still alive in the spawn range, full,
  empty, one alive, capacities that are no multiple of 32 or 64.
- **Rules of §3:** several fixed steps a frame with and without spawns; systems of one pool with different step counts;
  hidden for some frames, then shown; paused; two views; restart; live transfer; a pool slot given to a new effect; the
  fixed-step blend.
- **Systems with more passes:** event points, event spawn, constraints, ribbons and neighbours, sort, particle fields,
  decals, metaballs: their existing engine tests, with the live dispatch on.
- **The list:** a Core function is the reference of Mark to Compact; a native test covers it (block edges, empty, full) and
  the engine tests compare the buffers with it. The argument counts show that only the live groups ran, so a test cannot
  pass because the full path ran.
- **Mutation checks:** without the total check, with the list built before Spawn, and without the fallback for hidden
  frames, a test must fail.
- **Existing:** native, .NET switches for shaders and GPU packages, all GPU smokes, with `gpu_live_instances_smoke`,
  `gpu_children_smoke` and `gpu_pool_scope_smoke` also on Direct3D 12.

## 9. Cost, and full or small systems

Extra work: 3 to 5 small dispatches and their barriers per list, 4 bytes read per slot (with a stride of 80), one lookup
per live thread. Saved: a thread and an 80-byte read per dead slot in Update; a thread, the read and the zeros in each
Render Graph evaluation. A full system saves nothing and pays the extra work, so:

1. **A minimum number of slots per list**, under which the full dispatch stays; #295 needed 1,024 to break even. A pool
   counts as a whole, so many small children share one list.
2. **If a full system is still measurably slower:** Finish writes two sets of arguments, one for the live and one for the
   full dispatch, and gives the one not wanted zero groups (live from about three quarters of the slots on). The GPU
   decides in the same frame. The cost left is Mark, Blocks and Finish.

Measured under the measure lock, before and after, at least twice each, ms per frame, on the three engines with the
existing timings (`Libera.Runtime.GpuChildren.Timings`, `gpu_children_smoke`, `LiberaGpuPoolVerification`):

| Axis | Values |
|---|---|
| Slots a system | 256, 1,024, 4,096, 16,384, 65,536 |
| Alive | 1 %, 25 %, 75 %, 100 % |
| Systems | 1, 16, 60 |

`Tools/Benchmarks/measure-gpu-live.py` runs all of it in one go under the lock, full and live in turns in the same process,
and optionally an older build in turn with it (`--plan live --modes full,spawn`; `spawn` is stage 1, as shipped). The cost of
dead slots is the difference between rows with the same number of live particles and more slots. Only Godot's timing world draws, so only its numbers hold the Render Graph; Unreal's and
Unity's need a drawn case before stage 3. The goal: sparse 60 (100 / 16,384; 1.88 ms in Godot today) clearly
lower, no case slower beyond the spread of paired runs.

## 10. Stages

Each is handed in on its own and useful without the next.

| Stage | Content |
|---|---|
| 0 | The timings of §9 on today's code: how much Spawn, Update and the Render Graph cost over dead slots. The Direct3D 12 check of §7. **If the dead slots cost little on an engine, stop and report.** |
| 1 | Spawn over its range only; no empty Spawn dispatch (§6) |
| 2 | The list and Update, three engines: single systems and pools, the switch, the minimum, the tests |
| 3 | The Render Graph over the same list, with the rule for Outputs |
| 4 | Final timings, limits and statistics |

Afterwards, not part of #309: the instance kernels of Unreal and Unity still write a row per slot and draw it; the same list
could serve them. Godot's draw needs the exact count after Update, so #295 keeps its own list; whether Mark can be shared
is a later question.

## 11. Not chosen

- **Moving live particles together:** changes slots, so draw order, events, topology and trails change too.
- **An append buffer filled by Spawn and Update** (no Mark): its order differs from run to run, it needs two more writable
  buffers (exactly the limit of 8), and pools need one list per system. The order does not change results, so it remains an
  option if Mark turns out to be the main cost.
- **Reusing the last frame's list for Update, plus the spawn range:** saves nothing, as one list a step is enough (§3), and
  Update would need the spawn range, which some programs read.
- **The ring's live arc:** with random lifetimes it is the whole buffer after one lap.
- **A live count read back:** late, and wrong for GPU spawns.

## 12. Decisions (2026-12-20)

1. **"No slowdown when full"** means: paired runs cannot tell the difference from zero. §9.2 is built only if a full system is
   measurably slower.
2. **The instance kernels of Unreal and Unity** (§10, last paragraph) are a separate issue after stage 4.
3. Stage 1 comes before the timings of stage 0, as it is useful by itself.

## 13. The list only where it helps (#334, 2027-01-02)

Status: proposal, **do not build it now**. Nothing here is code. The question of §13.6 is measured after the next release with what exists.

### 13.1 What the list costs and what it saves

A dispatch costs by its thread groups of 64 slots. A group in which one particle lives costs nearly as much as one in which 64 live. So the
list saves the groups that are **busy** now and would not be needed when the living stand together: `idle = busy - ceil(living / 64)`.
It costs one look at every slot, whatever lives. From the quiet runs of 2026-12-20 (60 effects of 16,384 slots: 983,040 slots, 15,360 groups,
ms per frame against stage 1):

| Update, living | Busy groups | Idle | Godot | Unity | Unreal |
|---|---|---|---|---|---|
| heavy, 2 %, scattered | 11,140 | 10,840 | -0.49 | -0.57 | -1.24 |
| heavy, 10 %, scattered | 15,340 | 13,810 | -0.68 | -1.16 | -2.27 |
| heavy, 2 %, side by side | about 310 | about 0 | +0.26 | +0.56 | +0.20 |
| standard, 1 %, side by side | about 155 | about 0 | +0.22 | +0.76 | +0.26 |

The busy groups are worked out, not counted: with a share p alive at random places, 1 - (1 - p)^64 of the groups are busy. The third row is the
price of the list alone. Added to the first two rows it gives what the list saves before its price:

| | Godot | Unity | Unreal |
|---|---|---|---|
| The list, for a group of slots | 0.017 µs | 0.036 µs | 0.013 µs |
| Saved for an idle group of the heavy Update (2 %, 10 %) | 0.069, 0.068 µs | 0.10, 0.12 µs | 0.13, 0.18 µs |
| The list is free when this share of the groups is idle | 25 % | about 33 % | about 10 % |

The two rows of one engine agree, so the model is good enough to choose a limit. All of it is for the heavy Update (curl noise). A standard
Update saves less for each idle group, and how much was not measured. The particle has become smaller since then (80 bytes, now 32 to 64), which
makes both sides cheaper.

### 13.2 What it is worth

- **One effect of 16,384 slots: at most 0.04 ms** (2.27 ms / 60). One of 65,536 slots: about 0.15 ms. The list only pays with several hundred thousand
  slots that are mostly empty **and** scattered **and** have a heavy Update, all at once.
- A system with a steady rate and one lifetime has its living side by side. With lifetimes between half and all of the longest one, more than
  half of the slots live: every group is busy, and under half are idle.
- The nearest neighbour of this work, drawing only the living in Unreal and Unity (#330), was dropped until a real scene needs it, with at most
  1.9 ms in the same 60 x 16,384 scene. This is the same scene and the same size.
- An author who sees such a system has a cure that costs nothing: a smaller Capacity.

### 13.3 What the three engines offer today

| | The engine | Our executor of Core's lists |
|---|---|---|
| Unreal | `FComputeShaderUtils::DispatchIndirect`. The buffer must have the usages `DrawIndirect` and vertex or byte address (checked in `ValidateIndirectArgsBuffer`), so a structured buffer that a kernel wrote is copied first | `LiberaGpuWork.cpp` refuses an indirect dispatch |
| Unity | `CommandBuffer.DispatchCompute` and `ComputeShader.DispatchIndirect` with a buffer and a byte offset: three integers | `LiberaGpuWork.cs` refuses it |
| Godot | `compute_list_dispatch_indirect`; the buffer needs `STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT` | `LiberaFxGodotGpuWork.cpp` does it, for the living instances (#295) |

Core's `Dispatch::indirect` is there, and `groups` holds the full number beside it. So two executors need an addition, and no interface changes.

### 13.4 How it would be built

1. **The list in one pass.** The order of the entries changes no result (§2), so the four passes of §4 are not needed: each thread group looks at
   its 64 slots, takes its place in the list with one atomic addition, writes its entries and raises the group count to what it has. One dispatch
   and one wait. Our estimate of 2026-12-20 for one pass is 0.3 to 0.5 ms less in Godot and Unity, which is most of the price.
2. **Update's own kernel.** The list must not cost anybody else: the plain kernel stays byte for byte as it is, and the one that looks its slot up is a second
   one. That is the real price of the feature: one more interpreter pipeline, and one more shader for each Update that has a shader of its own.
   They must be there before the switch, or the game stops for a moment in the middle of a play.
3. **Counting.** One dispatch over the slots that gives the busy groups and the living, read back late. A late answer is fine: both ways give the
   same bits, so it only decides what is faster. Each system is counted once in 64 frames, in turn. That is about 1/64 of the price of the list, under 0.01 ms
   for a million slots.
4. **The switch.** On when two counts in a row say that at least 4,096 groups and half of all groups of a dispatch are idle; off when one count says less than a
   quarter of them. 4,096 idle groups save 0.3 to 0.7 ms before the price. Between the two limits nothing changes, so it cannot swing. A pool counts as
   a whole.

### 13.5 A full system

It has no idle groups, so it never gets the list. Nor does any dispatch under 4,096 groups (262,144 slots): it is not even counted. A larger
full one pays for the count, 1/64 of a list: far below the spread of our runs (0.03 to 0.1 ms). So the condition "a full system is not slower by anything measurable" can be met.
The condition is not the reason against it. The second kernel for every large Update is, against 0.04 ms for one effect.

### 13.6 What decides, without new code

The timing script already has the pair that answers it: the same living particles and the same Update, once scattered and once side by side. Their
difference is the **most** any list can save:

    python Tools/Benchmarks/measure-gpu-live.py <builds> --cases 16384:2:60:curl,16384:2:60:curlarc,16384:10:60:curl

Build §13.4 when the pair differs by 1 ms or more on two engines **and** a real scene has such a system. Otherwise #334 closes as #330 did.

### 13.7 Not chosen

- **Always the list:** measured, slower for ordinary effects (#309).
- **The list decided by the graph** (random lifetimes, kills): the graph does not know how many live, and the cheapest Update would get it too.
- **A list of busy groups instead of slots:** it costs the same look at every slot and saves nothing when the living are scattered, the only case that pays.
