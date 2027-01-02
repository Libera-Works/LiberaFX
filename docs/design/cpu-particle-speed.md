# CPU particle VM speed (#151)

Status: stage 0 (baseline) measured 2026-12-15; on 2026-12-16 part 1 (why a stage runs on the interpreter), part 3 (one
system on several threads) and the first step of part 2 (Spawn Index, World Field, Collide Scene Depth and Nearby
Particles on the batch path) are done. Compare, Emit Event, the constraint solver's
Signal and Enum Select followed on 2026-12-19; the owner's phase, And, Or, Signal to Number, Quality Branch and Sequence
on 2026-12-20. Every stage reports against the baseline below.

## Stage 0: baseline against Niagara's Fountain template

### Conditions

- One machine (16 physical / 32 logical cores, AMD Radeon RX 6700 XT), Unreal Engine 5.9 editor process
  (`UnrealEditor-Cmd`, Development, `-RenderOffscreen`), on a quiet machine (the `measure` lock: no other engine run or build). The UE 5.9 VectorVM
  and Niagara are the engine's shipped binaries.
- **Niagara:** the engine's `Fountain` emitter template as shipped, with only Spawn Rate changed from 90 to
  **10000/s** and its renderer disabled (`/Game/LiberaComparison/NS_LiberaFountain_Template`, built by
  `Benchmark.LiberaComparison.Niagara.CreateAssets`). Simulation target CPU. Lifetime stays the template's random
  **1.4–1.75 s**, so about **15,750** particles are alive in the steady state.
- **LIBERA FX:** `engine-fountain-template.lfxp` (`Tests/EngineComparisonTemplateFixture.cs`), the bundled CpuFountain
  sample rebuilt to the template's values (read from its inventory, `Benchmark.LiberaComparison.Niagara.Inventory`):

  | Template module | Value | LIBERA FX graph |
  | --- | --- | --- |
  | Spawn Rate | 10000/s (comparison) | container rate 10000, capacity 20000 |
  | Initialize Particle: Lifetime | random 1.4–1.75 s | Random Scalar → Life |
  | Initialize Particle: Uniform Sprite Size | random 6–12 cm | Random Scalar → Size (square) |
  | Initialize Particle: Sprite Rotation | random 0–360° | Random Scalar 0–2π → Rotation |
  | Initialize Particle: Mass | random 0.75–1.25 | none (LIBERA FX mass is for the Constraint Solver only) |
  | Shape Location: Sphere | radius 8 cm, volume | Emitter Sphere 0.08 m added to the emitter position |
  | Add Velocity: In Cone | 32°, speed random 500–850 cm/s, speed falloff 0.5 | cos θ uniform in the cone, φ uniform; speed random 5–8.5 m/s, × (1 − 0.5 · edge fraction) |
  | Gravity Force | −980 cm/s² | Integrate Motion, −9.8 m/s² |
  | Drag | 0.25 | v ÷ (1 + 0.25 · dt) after the gravity step |
  | Scale Color (alpha curve) | 2-key cubic curve | the sample's 2-key fade curve |

  Not mirrored: the cone's "Distribution Along Cone Axis" bias, the mass, the material random, Niagara's
  interpolated spawn. The two graphs do comparable work per particle; they are not bit-equal effects.
- **Steady state:** 600 warm-up frames (10 s) at 1/60 s, then 600 measured frames; 3 repeats.
- **What is timed** (`Benchmark.LiberaComparison.Fountain.TemplateTiming`):
  - Niagara: its own per-system counters (`FParticlePerfStats`: game thread tick, concurrent tick on task threads,
    finalize, end of frame) per frame, and the isolated world's tick wall time above an empty world as a cross-check.
  - LIBERA FX: `SpawnableHost::advance` wall time on the calling thread, no drawing.
- **Threads:** Niagara with `fx.Niagara.SystemSimulation.AllowASync 0` (game thread) and `1` (the default: task
  threads). In UE 5.9 the VectorVM runs one emitter's chunks one after another (`VectorVMRuntime.cpp`, the chunk
  loop in `ExecVectorVMState`), so one emitter is one thread either way. LIBERA FX has no worker split for one system
  yet (part 3), so its rows are the calling thread; "default threading" is the same path.

### Results (ms per frame, mean of 3 repeats)

| Engine | Path / threading | Live particles | Simulation ms | Range over repeats |
| --- | --- | --- | --- | --- |
| Niagara | game thread (AllowASync 0) | 15,720–15,760 | **0.018** | 0.018–0.019 |
| Niagara | default (AllowASync 1): 0.003 GT + 0.021 task | 15,730–15,750 | **0.024** | 0.023–0.025 |
| LIBERA FX | automatic (batch path), calling thread | 15,835 | **1.43** | 1.40–1.47 (p95 1.47–1.68) |
| LIBERA FX | interpreter only, calling thread | 15,835 | **19.4** | 19.3–19.6 (p95 20.0–20.3) |

The world wall time above an empty world agrees with Niagara's counters (0.021–0.025 ms on the game thread). Niagara
scales as a small fixed cost plus a linear part: 0.0063 ms at ~525 live particles, 0.010 ms at ~5,250
(`Benchmark.LiberaComparison.Fountain.Timing`, same run).

- **Per particle:** Niagara about 1.2 ns, LIBERA FX batch about 90 ns, interpreter about 1.2 µs. The batch path is
  about **75–80× slower** than Niagara here; the interpreter about 1,000×.
- **Path:** the automatic run is 13.5× faster than the interpreter-only run, so the Update stage runs on the batch
  path. Which stages fall back, and why, is not reported by the runtime yet; part 1 adds that, and this table gains
  the reason column then.
- **Build note:** inside Unreal the old 10k fountain (`engine-fountain-sim-10k`) takes 0.62 ms automatic, against
  0.18 ms for CpuFountain-10000 in `Tools/Measure-VmBaseline.py` (CMake Release). That is a different workload, not
  the build: the CMake fixture is a burst of 10,000 with rate 0 (Update only, no births or deaths), the engine
  fixtures emit continuously. The profiling step below compares like with like.

### Harness fixes made for stage 0

- The comparison ran its frames inside one engine frame, and the tick manager runs a tick function at most once per
  `GFrameCounter`: Niagara's world manager ticked once, so every earlier Niagara timing in this harness measured a
  system that never advanced. `TickWorld` now advances `GFrameCounter` (Timing, TemplateTiming, Lifecycle).
- Niagara refuses to activate without a renderer (`FApp::CanEverRender`), so these tests need a real RHI
  (`-RenderOffscreen`), not `-NullRHI`.
- `Benchmark.LiberaComparison.Niagara.CreateAssets` read `-LiberaComparisonSpawnRates=a,b` only up to the comma.
- The inventory now also lists each script's rapid iteration parameters: the literal module inputs (Spawn Rate,
  Lifetime Min/Max, cone, speed range, drag) live there, not on graph pins.
- Known mismatch, not fixed here: the 1k/10k Niagara systems use rates from the LIBERA sample's 3 s lifetime, so
  Niagara holds ~525 / ~5,250 particles against LIBERA's 1,000 / 10,000 in `Benchmark.LiberaComparison.Fountain.Timing`. The
  template comparison above uses the same rate on both sides.

### Rerun

```powershell
# fixtures
dotnet run --project Tests/CommentImageSmokeTests.csproj -c Release -- --engine-comparison-fixtures <new dir>
# an isolated UE 5.9 project with LiberaRuntimeForUnreal (Install-LiberaRuntimeForUnreal.py --link) and
# Tools/Benchmarks/Unreal/LiberaEngineComparison junctioned into Plugins; build MyProjectEditor, then, under the
# measuring lock (Tools/Invoke-WithEngineLock.py --engine measure), then the unreal engine lock, one group per launch:
UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests Benchmark.LiberaComparison.Niagara.CreateAssets; Quit" -unattended -RenderOffscreen -LiberaComparisonSpawnRates="<1k>,<10k>"
UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests Benchmark.LiberaComparison.Fountain.TemplateTiming; Quit" -unattended -RenderOffscreen -LiberaComparisonFixtures=<dir> -LiberaComparisonOutput=<dir>
```

Output: `<output>/unreal-fountain-template-timing.csv`.

## Profiling step: where the frame goes

Before part 1, the batch path's ~90 ns per particle was broken down per phase, in the CMake Release build and
inside Unreal, on the same fixture (`engine-fountain-template.lfxp`, ~15,835 live, 600 warm-up + 600 measured frames,
1/60 s).

### Tools

- `LIBERAFX_PHASE_TIMERS` (CMake option, off by default; never in shipped builds) compiles scoped timers into Core
  (`Core/Source/Host/LbPhaseTimers.h`): host advance → world advance → system tick → inputs / Update / emission /
  Spawn / finish, and inside the batch path the value kernels and the per-particle commands. Value steps are also
  counted per step kind and VM op (custom-node calls per node type) in TSC cycles. With the option on, the counters
  are exported from Core so the Unreal test module reads the same ones.
- `liberafx_particle_phase_benchmarks <.lfxp> <warm-up> <frames> [--interpreter]` steps one host and prints the
  mean wall time of `advance`, the phase table (timer builds), the step table and the allocations per measured frame.
  Unlike `liberafx_particle_host_benchmarks` it accepts a changing particle count (continuous emission).
- `Benchmark.LiberaComparison.Fountain.TemplateTiming` now also measures the whole `ULiberaEffectComponent` (unshared
  simulation, game thread) as world time above an empty world, like Niagara: tick, step, draw data, render proxy.
  `-LiberaComparisonLiberaOnly` skips the Niagara rows (Niagara's perf stats need a render thread, so not with
  `-onethread`).

### Breakdown before any fix (ms per frame)

| Phase | CMake Release (MSVC 19.52) | Unreal 5.9 Development (MSVC 14.44), timers on |
| --- | --- | --- |
| `advance` wall, timers off | 0.93 | 1.42 |
| `advance` with timers | 0.94 | 1.68 |
| inputs (rate, matrices, bound inputs, snapshots) | 0.0003 | 0.0007 |
| Update stage (batch, age and deaths included) | 0.85 | 1.55 |
| – value kernels | 0.71 | 1.40 |
| – per-particle commands (stage output writes) | 0.18 | 0.21 |
| emission (count, slot reservation) | 0.0001 | 0.0002 |
| Spawn stage (newborns' Spawn and Update, ~167 per frame) | 0.09 | 0.12 |
| finish (constraints, active list) | 0.005 | 0.006 |
| allocations per frame | 0 | not measured |
| whole component (world time above empty) | — | 2.89 |
| – of which outside `advance`: draw data and submission | — | ~1.47 (2.09 MB per frame, ~132 B per particle) |

The most expensive value steps (thousand TSC cycles per frame, CMake / Unreal):

| Step | CMake | Unreal |
| --- | --- | --- |
| Compose Vector4 (custom node call, 2 per block) | 1,194 | 2,882 |
| F-Curve | 473 | 545 |
| Clamp (custom node call) | 383 | 707 |
| Max (custom node call) | 297 | 556 |

Findings:

- Host, world and emission overhead is negligible (≤ 0.02 ms). The frame is the two stage simulations, and on the
  batch path most of that was not math: the built-in arithmetic nodes' batch entry looped the scalar function per
  particle, copying every input and output through an invocation record. Unreal's build is about 2× slower on
  exactly those calls; the F-Curve and table steps differ by only ~10–15%.
- Compiler flags match (`/Ox` against `/O2`, `/fp:precise`, `NDEBUG`, no `/arch`). The toolset accounts for ~10%
  (the same code built with MSVC 14.43 instead of 19.52: 1.02 against 0.93 ms). Hyperthreading is not the cause
  either: a busy sibling hardware thread costs the CMake benchmark 1.69×, but Unreal with `-onethread` is unchanged.
- Steady state allocates nothing.
- Outside the simulation, the Unreal sprite draw data (Render Graph evaluation, a transform matrix, colour and 17
  extra floats per particle, then the copy to the proxy) costs about as much as the simulation itself. It is
  compared below against what Niagara spends on its draw data, not against Niagara's simulation counter.

### Fix 1: column path for the built-in arithmetic nodes

The element-wise built-in nodes (Abs … Mad, Compose) now run column by column on a block with the same per-element
function as the scalar path (`laneValue`), so results are bit-identical; any non-finite input or output, or a lane
error, reruns the block per particle. Since #581 that gives 0 to the wrong particles and changes no other one; no value stops the effect.

| | `advance` CMake | `advance` Unreal (timers on) | Unreal component (timers on) | Compose cycles CMake / Unreal |
| --- | --- | --- | --- | --- |
| before | 0.93 | 1.68 | 3.31 | 1,194 / 2,882 |
| after | 0.69 | 1.05 | 2.54 | 584 / 1,177 |

Fix 1b: the finite checks of the call path and of the column path use bit tests instead of `std::isfinite`
(already the rule in `finiteWords`): Compose 584 → 307, Clamp 182 → 144 thousand cycles per frame in CMake;
`advance` about 0.64 ms (MSVC 19.52) and 0.65–0.78 ms (MSVC 14.43), measured while other builds loaded the machine.

What remains of Compose is the fixed per-call cost in `callBatchStep` (descriptor slots, invocation record, finite
checks), the next target together with the sprite draw data.

### Draw cost: simulation and draw submission, both engines

`Benchmark.LiberaComparison.Fountain.DrawTiming` measures each engine in a world with a scene capture rendering every frame
(render thread flushed), above the same world empty, once without and once with the view; simulation alone is
TemplateTiming. Template fountain, ~15.8k live, ms per frame, after fix 1:

| Engine | Simulation | Whole system, no view | Whole system, with view |
| --- | --- | --- | --- |
| Niagara (game thread) | 0.018 | ~0 (noise ±0.4) | 0.03–0.45 (noise) |
| LIBERA FX, Unreal component | ~0.75 | 2.6–3.6 | 16.0–16.3 (+12.6–13.4 for the view) |
| LIBERA FX, Godot 4.8 Forward+ (batch/1 build) | ~1 | 9.1 | 9.2 |

Unreal Insights (`Libera_*` scopes), game thread per frame with the view: Render Graph evaluation 7.55, conversion to
host 0.88, particle reads 0.80, instance building 0.61, instanced-mesh update 0.42, sort ~0, Core advance 0.77; on
top, the engine's per-instance CPU work (GPU Scene instance upload tasks, instance attribute updates) ~2–3. Without a
view Unreal skips the draw build (#135); Godot builds it every frame, so its 9.1 ms is mostly the same evaluation.

The main cost is engine-independent: `RenderGraphEvaluator::evaluate` runs the whole graph VM once per particle
(~480 ns per particle), and Godot and Unity call the same evaluator. Plan: batched Render Graph evaluation in Core
(fix 2a), then Unreal CPU sprites fed through the GPU sprite path (fix 2b).

### Fix 2a: Render Graph evaluation in blocks of 32

`RenderGraphEvaluator` decodes its graph once (`Core/Source/Renderer/LbRenderGraphBatch.cpp`) into the CPU particle batch
plan's column steps (#144 stage 4: the same `ColumnMap` decode and the same table kernels, now shared through
`LbCpuParticleBatchDecode.h` and `LbCpuParticleBatchKernels.h`). Per call, every constant column is refilled from
the instance's defaults (the view, draw and projection rows); per block, the Particle and Particle Custom input
words are filled from the same double values the one-particle path passes to `setParameter`, rounded to float the
same way. Custom calls get the context an update would give them (`InstanceAccess::invocationContext`). Outputs are
read from the columns as `Instance::value` reads the words.

The result is bit-identical. A block whose inputs `setParameter` would refuse (non-finite), or whose steps fail,
runs again one particle at a time, which reports the same first error and leaves the same outputs written.
`RenderGraphTests` compares both paths bit for bit on every fixture graph over 77 particles (three blocks, the last
partial) and with a NaN in the second block.

A graph runs one particle at a time when `batchFallback()` is not `None`: `StatefulGraph` (Enum Select, logical
nodes, branch guards), `NodeKind` (Phase Time, Current Phase, Branch Time, Signal), `Operation` (no block kernel),
`CustomNode` (state or set-up), `InputNode` (Int32 or Channel input parameter), `Columns`, `Output`,
`InstanceState` (debug hooks, curve overrides, pending time context), `OutOfMemory`, or `Disabled`
(`setBatching(false)`). Of the 10 compiler fixture graphs, 9 run in blocks; RibbonNormal is `CustomNode`.

`liberafx_render_graph_benchmarks` (CMake Release, 16384 particles, fountain sprite graph, best of 60):

| Path | ns per particle | ms per 16k |
| --- | --- | --- |
| One particle at a time (before) | 379 | 6.2 |
| Blocks of 32 (fix 2a) | 54–56 | 0.88–0.92 |

Engines, template fountain (~15.8k live), ms per frame:

| Engine | Before | After fix 2a |
| --- | --- | --- |
| Unreal, whole system with view (DrawTiming) | 15.9–16.3 (view adds 12.6–13.4) | 6.9–8.3 (view adds 5.9–6.9) |
| Godot 4.8 Forward+, effect over empty, with view | 8.5–11.0 (batch/1 build) | 3.3–3.4 |

### Once a call, once a point (#487)

The lines of a net meet in its points: a point with twelve lines is in twelve strips, and the Render Graph ran for each of the
twelve line ends. Each step now runs as often as its result can change. `splitSteps` (`LbRenderGraphBatch.cpp`) decides it when
the graph is decoded, from the inputs of each step:

- **once a call:** nothing of a particle goes in (Time, the view, constants);
- **once a group:** only values that the particles of a group have in common go in: position, velocity, colour, size, rotation,
  orientation;
- **once a particle:** all others, so those that read Age, Life, Id, Seed, Tangent or a particle's own values, and custom nodes that
  may give another value at each call.

The caller of `RenderGraphEvaluator::evaluate` names the groups (`RenderParticleGroups`). The ribbon makes them in
`LbRibbonPointGroups.h`: two points are the same when all their bits are, so +0 and -0 stay apart. It looks at the first 256 points and
stops when they hardly repeat, as in a trail; a single strip is not looked at. A Point Set that rests keeps its groups. The groups are
used only when they save more steps than it costs to carry the results to the particles.

The results are bit for bit the same. When a step that is not run for each particle fails, the call runs as if there were no groups, so the
first error and the outputs written before it are those of today. `RenderGraphTests` compares every fixture graph with and without
groups, also with a value that is not finite.

`liberafx_ribbon_net_benchmarks <package.lfxp>` times this without an engine. The sample CpuScanDome (3,500 links, 7,000 line ends;
24 steps once a call, 47 once a point, 43 for each line end), its ribbon update in ms, on a PC with other work (only the ratio counts):

| Before | Strips computed once instead of four times | And the split |
| --- | --- | --- |
| 6.7 | 4.8 | 2.7 |

In the engine, on a quiet PC (Godot 4.8 Forward+, 1200 frames, 2026-12-26), median ms:

| | Before | After |
| --- | --- | --- |
| whole frame, the dome in view | 4.07 | 2.45 |
| whole frame, the camera looks away | 4.08 | 0.78 |
| ribbon update on the CPU | 3.68 | 1.65 |

The dome as shipped has fewer points and takes 2.24 ms a frame, 1.38 ms of it (on the CPU, beside the GPU's 1.79 ms) for the ribbon. The rest
of the effect's CPU work is below 0.1 ms, so the drawing on the GPU now decides the time of the frame.

### Fix 2b: CPU sprites through the GPU sprite path

Decision (2026-12-16, the user): CPU sprites are drawn through each engine's GPU sprite path, in all three engines.
Their output becomes float (the GPU path's precision) instead of double. **CPU semantics are kept exactly; only the
arithmetic precision changes.** Model, decal, metaball and ribbon CPU renderers stay on the CPU path for now
(follow-ups).

The CPU draw's Render Graph (LFRG, the Core VM) is not the GPU interpreter's bytecode (an LGPK Render-stage packet),
so the compiler emits both. `GpuRenderGraph.CompileCpuRenderer` (`CompileCpuSprite` before #285) lowers the CPU
sprite's graph with a CPU-particle attribute map, and the package carries it as `gpuRenderGraph` on the sprite draw
(on CPU model draws too since #285 stage 2): the GPU renderer's `renderGraph`
object (`base64`, `stride`, `outputs`) plus `cpuInputs`. Core reads it into
`draw::Draw::gpuRenderGraph` (`CpuSpriteGpuProgram`).

- Standard particle words (`LiberaParticle`): position, velocity, colour, size, rotation, age and lifetime. Position
  and Velocity are turned by the draw rows on the GPU; Size is times the `sizeScale` uniform (the draw scale), with the
  full width convention of #240.
- CPU-only inputs are custom attributes (`CpuSeed`, `CpuId`, `CpuNormalizedAge`, `CpuOrientation`, `CpuCustomNNN`,
  packed by name after the built-ins). Per particle the engine writes, as float, what the CPU evaluator passes:
  Seed = SplitMix64 of the ID, the ID, Age / Life clamped to 0..1 (0 when Life is 0), the normalized Orientation
  (identity when zero), and the Particle Custom slots. No plain division. A Random node gives the CPU's
  own numbers here (#562). The noises do not to the last bit, because the CPU reads them in 64-bit numbers: a graph with one stays on the CPU,
  except where it reads the camera, which only the GPU can evaluate per camera (`CompileCpuRenderer`).
- Time is the seconds the drawn scope (the effect, or the Spawnable instance) has run at its last step, as for GPU
  particles (#368): render uniform 1 here, `RenderGraphEvaluator::setClock` on the CPU path, a lane of the segment in a
  batch. `RenderGraphProgram::readsTime()` says at load if a graph has a Time node; without one the engines ask the host
  for nothing. An F-Curve without a wire is a Time node wired into it (#389), so it asks for the time too. The Custom
  Topology of CPU particles gets the same time from its ribbon's update. A Point rule runs once, when its Point Set is
  built, without a time: Time reads 0 there. A package compiled before #368 has the constant 0 in its GPU
  program until it is exported again.
- F-Curves read what the CPU VM reads. With the F-Curve table on (the default, #270, vm-speed.md "F-Curve tables")
  that is one CurveLut instruction on the same table, so the GPU gives the CPU's bits. With the table off, the keys
  evaluate exactly as the CPU VM (`evaluateCurve`: Constant, Linear or cubic Hermite per segment, the same boundary
  rules), unrolled into arithmetic and selects, in float. `CpuSpriteGpuCurveTests` checks the table bit for bit and
  compares the unrolled keys (evaluated in float) with the CPU formula over 1200 samples and the key times: worst
  relative error 1.8e-7, tolerance 1e-5 (the CPU-on-GPU parity tolerance).
- A graph that cannot keep the CPU meaning has no `gpuRenderGraph`; `gpuRenderFallback` says why, and the draw stays
  on the CPU path: Render Particle Tangent, nodes not usable in a GPU Render Graph, and anything the GPU lowering
  rejects.
- Shipped samples (2026-12-16): 91 of 91 CPU sprites lower fully; no fallback reason occurs.

#### Shared sprite-instances kernel (all engines)

Two places where the GPU sprite kernel (`GpuSpriteInstances.lsl`) and the CPU path differed, settled 2026-12-16:

- **Rotated parts of non-square sprites.** The kernel scaled the axes by size before turning them, which sheared a
  part whose width and height differ. It now turns the unit axes, then sizes them (a rigid rectangle), the CPU rule.
  This changes GPU sprites in every engine, only for turned composition parts of non-square sprites.
- **CPU flag** (`MoreSlots.z`): with it the kernel lays instances out part-major (every particle's part 0, then part
  1, ...) like the CPU path, and channel 19 is the particle's random (`RenderParticle::random`), packed as float
  bits in `seedAlive.z`. GPU sprites leave the flag off and take the same value from the seed, `LiberaParticleRandom(seed)`.
  Until #562 a CPU particle had two other rules of its own, so its light or colour changed with **Runs on**.

Core packs the particles (`liberafx/engine/Renderer/LbCpuSpriteGpu.h`: `packCpuSpriteGpuParticles`: the rows
that the packet reads, then the rows of the `cpuInputs`), so each engine only uploads and runs its chain.

#### Unreal

`FLiberaGpuCpuSprites` (LiberaGpuRuntime) turns the draw's `gpuRenderGraph` into a sprite flow step and, in the GPU
Scene update, runs the GPU sprite chain on the uploaded particles: `AddLiberaGpuRenderGraphPass`,
`AddLiberaGpuParticleSort`, `AddLiberaGpuSpriteInstancesBuild` (CPU flag) and the scene writer, into a compute-written
instanced primitive (capacity grows to the needed instances + 1/8 in steps of 64, #265; the rest are hidden). `UpdateCpuSprite` takes this path when
the draw has `gpuRenderGraph`; `Libera.CpuSprites.Gpu 0` forces the CPU path. The view, draw context, projection and
quality tier are the ones the CPU evaluator gets.

Procedural Material sprites (the default look, and the benchmark fountain's) take the path too: the engine still
reads the material values and uploads the particle values texture as on the CPU path; channel 19 is the particle's
random like any sprite's (the material's `standard[3]` is the same number), and channel 20, the row in that texture, is the particle index,
which the scene writer takes from the kernel's drawn slots (the uploaded slot is the CPU index). The primitive has 24
custom floats (channels 0-20 and three spare).

Still on the CPU path (follow-ups): sprites under a Render Texture target (`SubmitCpuSpriteTarget`). Model, decal,
metaball and ribbon CPU renderers stay on the CPU path.

Parity (`Libera.GPU.CpuSprites.Parity`, `-LiberaCpuSpriteParityPackage=<engine-fountain-sim-1k.lfxp>`): the
fountain after 90 frames, through the CPU path (`RenderGraphEvaluator` in double, the draw order, host conversion,
`LiberaCpuSpriteInstances::Build`) and through `FLiberaGpuCpuSprites` read back. Rows, colour and channels 4-19 agree
within 5.6e-8 relative (500 instances), also with the procedural random and the particle index; with non-square sprites and a two-part composition that offsets, scales and
turns its parts, 7.3e-8 (1000 instances, part-major). The normal column is compared by direction: the quad is flat,
and the GPU writes the unit normal through the basis (length unitsPerMetre) where the CPU writes a unit host normal.

Before/after (2026-12-16, UE 5.9, the Fountain template fixture: ~15.8k live particles, Procedural Material sprite;
`Libera.CpuSprites.Gpu 0` = before, `1` = after; 3 repeats of 600 frames for DrawTiming, one Insights trace of 300
frames each):

| Measure (ms per frame) | CPU path | GPU path |
| --- | --- | --- |
| DrawTiming, frame with the view | 7.39 / 8.22 / 8.30 | 3.29 / 3.65 / 3.80 |
| DrawTiming, the view's extra cost | 6.37 / 6.58 / 6.79 | 2.71 / 2.51 / 2.69 |
| DrawTiming, process CPU with the view | 16.1 / 18.2 / 18.6 | 5.9 / 6.4 / 5.9 |
| `Libera_SpawnableAdvance` per call (720 calls; frames without a draw included) | 3.06 | 1.34 |
| CPU sprite draw on the game thread, per draw (459 draws) | 3.53 (read 0.65, evaluate 1.29, convert 0.79, build 0.46, `UpdateMatrices` 0.34) | 1.02 (read 0.71, material values 0.15, pack 0.13) |
| Render thread: recording the chain (`LiberaGpu.CpuSprites`) | - | 0.04 |

The particle values texture (procedural materials: copy and upload, `Libera_CpuSprite_MaterialValues`) still costs
0.15 ms per frame on the game thread; its material read is part of `Read`. Not worth a step of its own now.

#### Bounds

The particles are simulated on the CPU, so the positions of the frame being drawn are known when it is uploaded; Auto
bounds use them, not a box downloaded from the GPU (which lags a frame or two: an effect on a turning bone was culled
around the wrong place, `engine_content_attach_smoke` and `Libera.Runtime.EngineContent.SocketAttach` found it).

- The compiler marks how the Render Graph's Position output follows the particle (`positionSource` in `gpuRenderGraph`):
  `particle` when it is the particle's Local Position, `drawnParticle` when it is exactly the Draw Matrix times the
  particle position (the default sprite graph). Anything else (an offset, a computed point) carries `boundsFallback`
  with the reason, and that draw has the scene-wide box unless its bounds are Fixed: culling and the #135 visibility
  skip then only work with a Fixed box. 88 of the 91 shipped sample CPU sprites have CPU bounds.
- Each frame Core (`cpuSpriteGpuPositionBox`) takes the box of the CPU positions through the engine's instance rows
  (the Draw Matrix when drawn, then effect space to the instance: Godot's MultiMesh space, Unreal's host space around the
  effect origin). No lag: an owner's moves and the particles' own motion apply in the frame they happen.
- The sprites reach past their positions by their size, rotation and composition parts. That reach is measured on the
  GPU, against the position box of the frame the instances drew: the shared kernel `gpu-instance-reach` (#307, #310; the
  rule of Core's `cpuSpriteGpuReach`) reduces all drawn instances to one number right after they are written, and only
  those 4 bytes are downloaded, asynchronously (at most two in flight, never waited for; with none free the frame is not
  measured). Never download the instances: they are 64 bytes each, for every draw and frame. The margin is the larger of
  the last two, grown by 25 % (`CpuSpriteGpuReachTracker`). Sizes change slowly, so a frame or two of lag there stays
  inside the margin.
- Before the first download, the compiler's `sizeSource` stands in: when the Size output is exactly the particle size
  times the Draw scale (Render Particle Size) or a constant (`sizeConstant`), and the sprite has one quad, the reach is
  half the largest drawn diagonal times the largest axis scale into the instance's space (`cpuSpriteGpuSizeReach`). A
  Direct Draw's size, also times the lengths of the Draw Matrix's axes, counts as the same source: that axis scale has the matrix. This
  also covers runs that render no frame (Unreal automation), where the GPU never draws the sprites. Otherwise the
  scene-wide box is used until a download arrives.
- A Fixed box works as before; the Auto padding is added on top (bounds.md).

#### Godot

`gpu_detail::CpuSpriteGpu` (`Gpu/LiberaFxGodotGpuCpuSprites.*`) owns one CPU sprite's RenderingDevice buffers (particles,
the Render Graph packet, registers and outputs, the sort table, the sprite channels and drawn-slot
textures). The compute pipelines (Render Graph, sprite instances, channel copy, sort) are shared by all CPU sprites and
freed with the last one. `updateCpuParticles` (`Render/LiberaFxGodotCpuSpritesGpu.cpp`) reads the particles as before,
packs them with Core and queues the chain on the render thread: Render Graph, sort, sprite instances (CPU flag) and
channel copy, written into the renderer's own MultiMesh buffer and its `libera_sprite_data` texture. Nothing waits on
the GPU, except while the buffers grow (powers of two). The MultiMesh instance then sits at the sort anchor with an
identity basis, and the kernel's rows carry effect world into that space (through the inverse Draw Matrix, the sort
shift and the draw basis, as the CPU path's instance). Procedural Material sprites keep the CPU path's particle values
texture; when sorted, the material reads each instance's particle from the drawn-slot texture (`libera_sorted`,
`libera_slots`), so the values are not permuted.

- On the CPU path: sprites under a Render Texture target (slot or layer), a singular Draw Matrix, the Compatibility
  renderer (no RenderingDevice), and `LIBERAFX_CPU_SPRITES_GPU=0`.
- Bounds: see "Bounds" below.
- **Download order** (#312): the drawn instances are never downloaded (#310). The reach kernel reads them in the compute
  list that writes them, for models before the mirror pass takes the mirrored members away, and only its own word is
  downloaded. A buffer that a frame reads in two ways without a write in between (a
  copy, then a draw) can lose the device on Direct3D 12: Godot 4.8 takes a barrier's "before" stages only from commands
  that wrote the buffer, its Direct3D 12 driver then falls back to "before: anything" with an exact "after", and Direct3D
  12 refuses that barrier ("Close failed with error 0x80070057"). On Mobile nothing else shared the barrier, so every
  CPU sprite lost the device there. The same order before a compute pass is valid only when that pass also waits for another
  write. So a new download of a drawn buffer comes before the frame's write, or after the last use.
- Settled on the way: without a timeline Godot's CPU path wrote the rect channels as 0; it now writes (0, 0, 1, 1) like
  Unreal, Unity and the kernel (materials draw both the same). The GPU procedural sprite shader named a variable
  `instance`, a Godot shading keyword, which failed to compile (render_target_smoke's distortion case logged it).

Parity (`cpu_sprite_gpu_parity_smoke`, test hook `_test_cpu_sprite_parity`, Mobile and Forward+): the same particles
drawn once on each path, every quad (axes, position, normal by direction, colour) and channels 4-19 compared. Fountain
(Procedural Material, 1484 instances) 6.0e-8 relative; a CPU composition with an atlas flipbook 7.5e-8; a Direct Draw
sprite 1e-14.

Before/after (2026-12-16, Godot 4.8 Forward+, the Fountain template fixture: ~15.8k live particles, Procedural Material;
wall time per frame above an empty scene after a 10 s warm-up, 600 frames, `LIBERAFX_CPU_SPRITES_GPU=0` = before):

| Measure (ms per frame) | CPU path | GPU path |
| --- | --- | --- |
| Effect, no 3D view | 3.39 / 3.61 | 1.56 / 1.62 |
| Effect, with the view | 3.48 / 3.85 | 1.55 / 1.63 |

#### Unity

Unity reads the program through the C ABI (`liberafx/Renderer.h`): `libera_render_description_draw_cpu_sprite_gpu`
(stride, instructions, registers, slots, particleLayout, positionSource, sizeSource, sizeConstant), the
`LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET` / `_INPUTS` lists and the `boundsFallback` string; Core packs the particles
(`libera_cpu_sprite_gpu_pack`) and computes the bounds (`libera_cpu_sprite_gpu_position_box`, `_reach`, `_size_reach`).
`LiberaFxCpuSpriteGpu` (`Render/LiberaFxCpuSpriteGpu.cs`) owns one CPU sprite's compute buffers and runs the shared
kernels of the GPU particle runtime: `LiberaGpuRenderGraph.compute`, `LiberaGpuParticleSort.compute` (through
`LiberaGpuWork`, #574; #226 Cells / Buckets over a Fixed box) and `LiberaGpuSpriteInstances.compute`
with the CPU flag, into the same `_LiberaSpriteInstances` / `_LiberaSpriteCustom` buffers the CPU path uploads, so the
renderer's submission draws them unchanged. `LiberaFxCpuParticleRenderInstance` reads the particles as before and calls
it when the draw has a program (`LiberaFxCpuParticleRenderInstance.Gpu.cs`). The instances are in Unity world (the
kernel's rows are effect world to Unity world), as on the CPU path. Procedural Material sprites keep the CPU path's
material values; sorted, they are per particle and the sprite pass reads each instance's by the drawn slot
(`_LiberaSpriteSlots`, `_LiberaSpriteSorted`, now declared for CPU sprites too; the CPU path binds a one-entry stand-in).
Bounds as in "Bounds": the position box in Unity world, and the reach: `gpu-instance-reach` and an
`AsyncGPUReadback` of its 4 bytes. Never read the instances back whole: on D3D12 Unity makes a new committed resource for each large
read-back, about 0.5 ms of the main thread per draw and frame for 1,000 particles (#307).

- On the CPU path: sprites under a Render Texture target, devices without compute shaders, a timeline the GPU cannot
  hold exactly (`ValidateGpuPrecision`), and `LIBERAFX_CPU_SPRITES_GPU=0` (`LiberaFxCpuSpriteGpu.Enabled`).

Parity (`LiberaCpuSpriteGpuParityVerification`): the same particles drawn once on each path, every quad (axes,
position, normal by direction, colour) and channels 4-19 compared, for the fountain, the CPU composition, the Direct
Draw sprite and CameraDustAhead; TIMING lines give the renderer update per frame on both paths.

### Rerun

```powershell
cmake -S Core -B <dir> -DLIBERAFX_BUILD_BENCHMARKS=ON -DLIBERAFX_PHASE_TIMERS=ON
cmake --build <dir> --config Release --target liberafx_particle_phase_benchmarks
<dir>/Release/liberafx_particle_phase_benchmarks <fixtures>/engine-fountain-template.lfxp 600 600
<dir>/Release/liberafx_render_graph_benchmarks <fixtures>/engine-fountain-template.lfxp 16384 60
```

In Unreal, add `PublicDefinitions.Add("LIBERAFX_PHASE_TIMERS=1")` to `LiberaRuntimeCore.Build.cs` locally and read
`liberafx::phase_timers::totals()` / `stepTotals()` after `RunLiberaHost`; never commit that definition.

## Part 1: why a stage runs on the interpreter

Each stage (Spawn, Update) of a CPU Particle system records what its last step ran on (`CpuStagePath` in
`liberafx/engine/Host/LbStatistics.h`): `None` for the batch path, otherwise a `CpuBatchFallback` reason and, when one node causes
it, that node's id; plus the particle evaluations on each path since the scope started.

- Plan-time reasons come from `System::decodeBatch` (which now returns the reason and node instead of `false`):
  `GameIo`, `EnumSelect`, `Logical`, `BranchGuard`, `StatefulNode`, `CustomNodeState`, `ParticleRead` (a particle
  operation that is not pure; before part 2 also nearby particles, Fields, scene depth and Spawn Index), `Operation`, `SignalFlow`,
  `BoundCustomInput`, `Columns`, `OutOfMemory`, `SpawnNeedsUpdate`; `Disabled` when the host turned batching off.
- Step-time reasons: `Events` (events or signals delivered into the system this step), `ValueError` (the interpreter ran a
  block of this step, for a wrong value that the kernels cannot put right; the other blocks and the next steps stay on the batch path, #581), `TimeContext`.
- Reported through `SystemStatistics::stages`, the C ABI (`LiberaSystemStatistics` grew from 72 to 144 bytes, fields
  at the end; `LIBERA_CPU_BATCH_FALLBACK_*`, `libera_cpu_batch_fallback_name`), the editor's Statistics card (a line
  per stage that left the batch path, with the node name) and `libera_statistics` (MCP: `spawn` / `update` with
  `path`, `reason`, `reasonText`, `nodeId`, `nodeName`, run counts).
- Not yet: a compile-time diagnostic (the compiler would have to repeat the runtime's decode; the statistics are the
  single source for now) and a badge on the system card in the graph (UI phase).

Shipped samples, 2 s each (2026-12-16):

| Sample | Stage | Reason (node) |
| --- | --- | --- |
| CpuFountain and most CPU samples | Spawn, Update | batch path |
| CpuCollideRain, CpuEventRainSplash | Update | Logical |
| CpuCollideRain, CpuEventFireworks, CpuEventRainSplash, GpuStandardModules | Spawn | ParticleRead (Spawn Index) |
| CpuCollideSceneDepth | Update | ParticleRead (Scene) |
| CpuConstraintCloth, CpuConstraintRope | Update | SignalFlow (the solver node) |
| CpuDriftHome, CpuPointSetField, CpuRibbonGlow, every Field* sample | Update | ParticleRead (Field reads) |
| every sample whose Update is interpreted | Spawn | SpawnNeedsUpdate |

So the wider batch path (part 2) should start with Field reads, Spawn Index and Logical nodes.

## Part 3 design: one system on several threads

Only the Update stage on the batch path runs in parallel; Spawn (about 1 % of the particles per step, IDs handed out
in order) and the interpreter stay on the calling thread.

- **Work split.** The slot range `[0, slots)` is cut into chunks of whole blocks (`kLbBatchLanes` slots per block
  boundary not required: chunks are slot ranges, at least 2048 slots). Each chunk forms its own blocks of 32 live
  particles, exactly as the serial loop does, and runs values and commands. A chunk writes only its own particles'
  columns.
- **Per-worker scratch.** Each lane has its own working columns (`BatchWork`, ≤ 512 KiB; the worlds of a group share them, #384);
  the plan itself is shared. The uniform columns are copied in once per step after `refreshBatchInputs`. `System::current` (read by the particle callbacks of
  Call steps) becomes per lane.
- **Ordered side effects.** Deaths (Event Points, `live`) are not written by the chunks; each chunk
  collects its retired slots and the caller applies them after the join, in slot order. This order is the
  interpreter's (strict slot order), so the serial batch path uses the same deferral: the journal and Event Points
  are then identical for any thread count, the interpreter and the batch path. The Update stage has no other
  ordered output on the batch path (no events, signals or spawn requests: those stages are not batched).
- **Errors.** A chunk stops at its first failing block. After the join the chunks are visited in order: a value
  failure replays the rest of that chunk on the interpreter (as the serial path does from the failing block) and
  turns the plan off; a command failure returns its status. The first error in particle order is the one reported.
- **When.** Only when the system's active slots exceed a threshold (measured: below it the join costs more than it
  saves) and every Call step is a particle callback or a Core built-in (host custom nodes may not be thread-safe).
- **Who runs the lanes.** The game's threads (#251, [thread-provider.md](thread-provider.md)):
  `SpawnableHostOptions::threads`, or the effect world's threads when a host runs there as a big effect. Core starts
  no threads. With no threads given the Update stays on the calling thread.
- **No nesting.** The lanes are set for the calling thread by `SpawnableHost::advance`. A host that `EffectWorld` runs in
  its parallel phase (one effect per task) runs its systems on that task alone. Only a big effect, run alone, gets
  the lanes.
- **Determinism.** Values depend only on the particle and the step's start-of-step snapshots, so any chunking gives the
  same bits; deaths are emitted in slot order. Tests: the batch fixtures with 1, 2 and 8 lanes against the
  interpreter, every field and the journal bit for bit.

### Part 3 as built (2026-12-16)

- `LbCpuParticleBatchUpdate.cpp` (lanes, join, replay), `LbCpuParticleParallel.*` (lanes of the calling thread, the
  pool, the join). One contiguous slot range per lane; lane 0 uses `updateBatch`, the others a copy made on first use.
- The join does not wait for helpers that never started: a helper's job data is a ticket (slot and generation in a
  static table), so the caller withdraws tickets nobody picked up and waits only for running helpers. A scheduler
  whose workers are all busy, or blocked behind the caller, cannot stall the step.
- `System::current` became per thread (`currentSlot()` / `setCurrent`), so particle callbacks of Call steps see their
  own lane's particle.
- #251 replaced `cpuParticleWorkers`, `cpuParticleScheduler`, the Core pool and its tickets with
  `SpawnableHostOptions::threads` (form A or B in [thread-provider.md](thread-provider.md)) and
  `cpuParticlesPerLane` (1024). C ABI: `LiberaSpawnableHostOptions.lanes` / `parallelFor` / `parallelForUser` /
  `workerThreads`, read when `structSize` covers them (the 64-byte struct still works and means one thread).
  Unreal uses `ParallelFor`, Godot the WorkerThreadPool and Unity `LiberaFxWorkerThreads`. Statistics:
  `CpuStagePath::lanes`, `LiberaSystemStatistics.updateLanes`, and `lanes` in `libera_statistics`.
- Phase-timer builds stay on one lane (the timers are not thread-safe).
- `liberafx_cpu_particle_batch_tests` runs every fixture on 1, 2 and 8 lanes (8 particles per lane) against the
  interpreter, and checks that several lanes were used.

`liberafx_particle_phase_benchmarks` (CMake Release, MSVC 19.52, 16 cores / 32 threads), `advance` wall ms per frame,
600 warm-up + 600 frames:

| Fixture (live particles) | 1 lane | 2 lanes | 4 lanes | 8 lanes | automatic |
| --- | --- | --- | --- | --- | --- |
| engine-fountain-template (15,834) | 0.594–0.599 | 0.410–0.411 | 0.259–0.263 | 0.187–0.198 | 0.188–0.195 |
| CpuFountain-10000 (burst, Update only) | 0.254 | 0.165 | 0.102 | 0.078 | |
| CpuFountain-1000 | 0.029 | 0.034 | 0.032 | 0.033 | 0.020 (one lane) |
| engine-fountain-template, interpreter only | 17.5 | | | | |

Below about 1,000 particles per lane, waking a lane costs more than it saves (the 1,000-particle row), hence 1024
particles per lane. What stays serial in the template fountain: Spawn (~167 births a step), emission and the death
records, about 0.1 ms. Against the stage 0 table: 1.43 ms (batch, Unreal) → about 0.19 ms here in CMake Release;
Niagara's 0.018 ms is still about 10× ahead on the simulation.

In Unreal 5.9 (`Benchmark.LiberaComparison.Fountain.TemplateTiming`, the same fixture, measured while .NET suites loaded the
machine): the host on the calling thread with the Core pool 0.38–0.63 ms per frame (stage 0: 1.43–1.47); the whole
`ULiberaEffectComponent` (its lanes on UE tasks, `FLiberaTaskScheduler::GetLaneScheduler`) 0.56–0.67 ms of world time
above an empty world. The 138 `Libera.*` automation tests pass with the UE task lanes.

## Instance groups: a Spawnable's instance worlds together (#264)

A launcher's hits are Spawnable instances, each with its own CPU particle world (48 sparks, two blocks). At 64 hits a
frame that is about 2,240 worlds stepped one after another inside the instance loop, each too small to use lanes
(part 3), so the frame stayed on one thread.

- **Record, then run together.** The instance loop (`SpawnableHost::Impl::advanceInstanceLoop`) still prepares each
  world and delivers its signals where it did, but records the world's advance (`deferCpuStep`: time, frame delta,
  emitting flag, quality, owner tag) instead of running it. After a template's last instance the recorded advances run
  (`runCpuGroup`, `LbSpawnableHostCpuGroups.cpp`).
- **Why the order does not matter.** A world's advance reads only its own instance (its root values, real time and
  delta) and writes only its own particles and its instance's Point Set counts. What the frame does after it — the
  pump, the next instances — does not read the world before the next frame: what the particles sent is
  delivered at the next frame's `deliverSignals`. Each world keeps its own time and delta, so
  different speeds (time dilation per effect, fixed steps) never split a group.
- **Anything that needs a waiting world advances it first** (`flushCpuStep`): an instance that ends or is destroyed in
  the pump (`recycleCpuWorld`), a force-terminate (`forceTerminate` runs the whole group), an
  owner signal or deferred signal sent to the instance, owner-destroy. The world's holder
  (`InstanceInfo::cpuParticles`, `GuardedCpuWorld`) stops test and Debug builds (`LIBERAFX_PENDING_CPU_GUARD`) when a
  waiting world is touched without that, so a missed place fails loudly instead of reading a stale world. Every way
  out of the loop (errors, a root force-terminate) runs what was recorded.
- **Threads.** With the game's threads (`SpawnableHostOptions::threads`, or the effect world's for a big effect, #251)
  and at least twice `instanceGroupParticlesPerTask` (512, measured below) live particles, the group is cut into runs of whole worlds
  with about equal particles (at most 4 per lane) and given to one parallel-for; each task sets one lane
  (`LaneScope`), so nothing nests. The pool hands all the instances over at once (`GeneratorPool::withInstances`).
  Results are read back in instance order; the first failure in that order is the one returned.
- **One world after another, and why** (`CpuGroupFallback`, `EffectStatistics::instanceGroups`, C ABI
  `LiberaEffectStatistics.groupFallback` / `libera_cpu_group_fallback_name`, MCP `instanceGroups`): `oneThread` (no
  threads given), `small` (too few particles), `projectCustomNode` (a stage binds a project custom node and not every
  project node is declared worker-safe in its `CustomNodePolicy`; the node's type id is given), `phaseTimers`,
  `disabled` (`SpawnableHostOptions::instanceGroups` off, for comparisons). Also the largest group's worlds and
  threads, and how many groups ran and how many of them ran one after another.
- **Tests.** `liberafx_instance_group_tests` (ElementHits): groups off, on with one thread, 2 and 8 lanes; every frame
  every live hit's particles and timings and the event stream match bit for bit, with hits ending mid-frame and one
  force-terminated every 23 frames; again with a 30 Hz fixed step and with the time scale changing every frame.

The instance loop also stamps each instance with the pass that evaluated it (`InstanceInfo::evaluatedPass`) instead
of searching a list of the instances already done, which grew with the square of the live instances.

`liberafx_instance_group_tests --timings` (CMake Release, 16 cores / 32 threads, the measure lock, 2026-12-17), ms per
frame; a hit is an ElementHits instance of 48 sparks living 0.6 s, so N hits a frame keep about 35 N instances:

| Hits a frame (live sparks) | groups off, one thread | groups on, one thread | groups off, 8 lanes | groups on, 8 lanes |
| --- | --- | --- | --- | --- |
| 1 (1,248) | 0.105 | 0.100 | 0.104 | 0.097 |
| 4 (4,992) | 0.410 | 0.395 | 0.408 | 0.312 |
| 16 (19,968) | 1.725 | 1.674 | 1.725 | 0.984 |
| 64 (79,872) | 11.616 | 11.466 | 11.579 | 5.553 |

The 8-lane column uses 512 particles per task (the default); with 2048 it was 0.396 / 1.159 / 5.715 for 4 / 16 / 64
hits (the three elements are three templates, so each group holds a third of the sparks). What stays on one thread at
64 hits is the per-instance evaluation and the pump, about 5 ms; the time still grows faster than the sparks.

Time scales do not split anything: per 10,000 live sparks, four launchers sharing the hits cost 0.875 ms at one speed
and 0.948 at speeds spread from 0.25x to 2x (64 hits); one pooled effect per hit 0.703 and 0.648. A slower effect keeps
its sparks longer, so the mixed runs have more live sparks (131,328 against 79,872); per spark they cost the same.

Not done here: one 32-lane block across several instances (instances with 48 sparks leave half-empty blocks), and
groups across effects (the effect world already runs separate effects on separate threads).

### The instance loop's own cost (#276, steps 1 and 2)

What stays on one thread at 64 hits, measured with the phase timers (`LIBERAFX_PHASE_TIMERS`, which also run the
groups one world after another) for one launcher, ms per frame. New phases: `instance_setup`, `instance_cpu_step`,
`instance_idle`, `instance_evaluate`, `instance_pump`, `cpu_group`, `frame_evaluate` / `_dispatch` / `_pump` /
`_end`, `instance_captures` and `spawn_captures`.

| Phase | before | after |
| --- | --- | --- |
| quality, time context, live captures, CPU prepare | 2.418 | 1.184 |
| of which the owner reads and live captures | 0.833 | 0.290 |
| CPU signal delivery | (in the line above) | 0.164 |
| Effect Graph evaluation (`instance_evaluate`) | 1.692 | 1.169 |
| pump after each instance | 0.449 | 0.142 |
| spawn-time captured and live inputs (`spawn_captures`) | not measured | 0.106 |

- **One pool call per instance** (`GeneratorPool::prepareInstance`, `LbGeneratorPoolFrame.cpp`): quality, time
  context, live captures (skipped when unchanged, as before) and the CPU world's prepare under one lock and one slot
  lookup instead of four. The steps, their order and every result are those of `setHostQuality`, `setTimeContext`,
  `setLive` and `withInstance`. The owner is read just before the call (`readCaptures`). A read error is returned
  where `setLive` would have run.
- **A pump only when something waits** (`pumpNeeded`): a pump with no retried pump, no root end request and no pool
  holding queued spawns, events, signal events or an end request finds nothing in its first round. Most instances
  queue nothing, so their pumps are skipped (`GeneratorPool::hasPendingWork`, one lock per template).
- The loop moved to `LbSpawnableHostInstanceLoop.cpp` (with `LbSpawnableHostCpuStep.h`) to keep
  `LbSpawnableHostExecution.cpp` under 1000 lines.
- **Bit for bit:** `liberafx_instance_group_tests` prints a digest of every frame (events, sparks and timings of
  every live hit; 120 frames, hits ending mid-frame, one force-terminated every 23 frames; plain, 30 Hz fixed step,
  time scale changing every frame). The digests of this change and of the build before it are the same, and inside
  each build groups off, one thread, 2 and 8 lanes match.
- The before column is the phase-timer build before this change, on an earlier base (before #270 stage C), so only
  the host rows compare. Release builds of the same base, the measure lock, ms per frame, two runs each: one launcher
  at 64 hits, groups on with 8 lanes, 5.740 / 5.739 before and 5.338 / 5.044 after; the emit test's launcher (one
  thread) 11.570 / 10.982 before and 11.398 / 10.382 after.
- `spawn_captures` is about 1.7 us per spawn: ElementHits sends a matrix and the hit position (9 inputs, more than the
  4 inputs of 4 lanes a spawn signal carries), so its inputs are read from the owner when the instance starts.
- The world advance itself grows faster than the sparks: 101 ns per spark at 64 hits (8.1 ms for 79,872 sparks in
  about 2,240 worlds, one thread), against 37.5 for one big fountain.

### What a small world costs apart from its particles (#281)

`Core/benchmarks/SmallWorldBenchmarks.cpp` starts 1 to 2240 instances of one template. `count` counts instructions
(Windows x64), `time` takes the fastest step. ElementHits, 100 worlds, instructions a world and step:

| Part | before | after |
| --- | --- | --- |
| live inputs: finding the source nodes, copying the values | 2,481 | 732 |
| the instance's graph | 2,302 | 2,302 |
| the pool's calls | 1,224 | 930 |
| C runtime and system (locks, `memcpy`), by difference | 1,060 | 1,020 |
| the host's loop | 806 | 806 |
| clock conversions | 757 | 757 |
| the rest | 298 | 270 |
| **host, sum** | **8,929** | **6,818** |
| `CpuParticleWorld::advance`, no particles | 1,673 | 1,655 |
| `CpuParticleWorld::advance`, 36 particles | 24,620 | 24,602 |

- **Live inputs once per template** (`prepareLiveInputs`, `readLiveInputs`): the template keeps the targets of all lanes
  and, for each input, where its source lies in the owner's program (`ValueSource`). Before, every instance compared
  node ids for every input in every frame.
- **When the place is looked up again:** only when the generation of the program is another one. A program is immutable
  and a generation is never used twice, so there is nothing to clear. A written parameter or an override changes a value,
  not a place. Live edit with a changed graph makes a new host, with its own table. A pooled host keeps its programs.
- **The pool looks at the last instance first** (`GeneratorPool::Impl::find`), then at the next one, then searches. The id
  decides, so a wrong place only costs the search.
- In `advance`, a particle of a world with 36 costs 684 instructions and one of a world with 3,600 costs 430. A plan step
  starts once for each block, however few particles are in it. This is not changed here.
- **The 101 ns against 37.5 above are the time of `advance` alone.** The table saves almost nothing there (18 instructions a
  world), so it does not answer that gap.
- **Time, on a quiet PC** (2026-12-26, one thread, `advance` alone, ns a particle):

  | Worlds | 16 particles | 48 particles | 256 particles |
  | --- | --- | --- | --- |
  | 1 | 37.5 | 25.0 | 16.0 |
  | 100 | 37.1 | 23.3 | 15.6 |
  | 2240 | 36.6 | 23.5 | 18.2 |

  One world of 4,096 particles: 13.5. So the number of worlds hardly matters, and a particle in a small world costs about 1.7 times
  as much as one in a large world. The 101 and 37.5 above were taken with another measurement; the same cases are at 23.5 and 13.5 now.

### Step 3: the instance's Effect Graph and the pump (#276)

**Measured first** (phase-timer build, one launcher, 64 hits a frame, 2,296 instance evaluations a frame, one thread,
ms per frame; 2026-12-18, the measure lock). New phases inside `instance_evaluate`: `evaluate_vm` (the node loop,
`Instance::evaluate`), `evaluate_logical` (the logical pass after it), `evaluate_signals`
(`dispatchGeneratedSignals`), and `evaluate_nodes` (a count: nodes the loop ran).

| Part | ms per frame | per instance |
| --- | --- | --- |
| `instance_evaluate` | 1.61 | 0.70 us |
| of which the node loop (`evaluate_vm`) | 1.10 | 0.48 us, 20.8 nodes, about 23 ns a node |
| of which generated signals (`evaluate_signals`) | 0.15 → 0.07 | the fix below |
| of which the logical pass | 0.05 | |
| the rest (pool lock, slot, lifetime sample, deferred-signal check) | about 0.3 | |
| `instance_pump` (the `pumpNeeded` check, 2,296 a frame; the pumps that do work are the hits' ends) | 0.14 | 60 ns |

The 20.8 nodes of an ElementHits child: 18 Operations (12 MoveF4, 2 MoveF1, 1 MoveF3, 1 AddF1, 2 ComposeMatrixM34), one
Core custom parameter and one Logical node; no branch guards. Most are moves of constant inputs into the CPU system's
pins, which the converter IR of #270 removes; the cost per node is the interpreter's decode (node record, instruction
header, operands copied, switch), not the arithmetic.

**Fix found by the measurement** (done): `refreshDirtyPure`, which runs after every evaluation, zero-filled
10,000 flags (`kLbMaxNodes`) before looking whether any node was dirty; nearly none is. It now looks first.
`refreshTimeContext` (the pause path) writes only the program's nodes. Bits unchanged (identity digests equal).

**The pump has nothing worth threads.** What runs per instance is the check whether a pump is needed (one pool lock
per template); the pumps that do work (a hit's end, a spawn) are about 64 a frame and their order is the order of
events the game reads. Instead of threads: the check takes no lock while nothing was queued since the last check
(`GeneratorPool::hasPendingWork`: an atomic flag set where commands, events and signal events are queued; the
exact answer under the lock otherwise, which clears it).

**One VM run per template, in two parts:**

1. **Decode once per program.** The node loop reads, per node and per evaluation, the node record, the instruction
   header and its operands from the package bytes. A program gets a decoded node table at load (kind, guard, opcode,
   operands, the instruction's place for custom and logical calls); `Instance::evaluate` walks that table. Every Effect
   Graph (root and child, every engine) gets it, so no node sequence is favoured. Same operations in the same order,
   so the same bits.
2. **Columns across a template's instances.** A run of the template's instances is evaluated node by node: for each
   node, each instance of the run (its own values and constants are its column). Allowed only when every node of the
   program is instance-local: Operation, EnumValue, Time, Curve without overrides, phase and branch-time reads, and
   Core built-in parameters declared pure; a program with a Logical, EnumSelect, guard, project custom node, debugger
   or profiler attached evaluates one instance after another as today (reason in statistics, as for the groups). The
   checks before the node loop (lifetime sample, deferred signals) and everything after it (logical pass, generated
   signals, expiry) still run per instance, in instance order. The run is cut where today's loop would pump: an
   instance whose evaluation left pending work ends the run, the pump runs, the next run starts after it, so the
   order of every shared effect is today's.
   - Bit identity: each instance runs the same operations on its own values; only the interleaving between
     instances changes, and instance-local nodes cannot see it. `liberafx_instance_group_tests` digests (plain,
     30 Hz fixed step, time scale changing every frame, instances ending mid-frame, force-terminate) must not change,
     with a columns-off switch for the comparison.
   - Part 1 goes first; part 2 only if what remains of the node loop after part 1 is still worth it (measured).

**Result of part 1** (done: `Program::decoded_`, 4 words per node plus its operands, built at load and shared by copies of
the program; when it cannot be allocated the loop reads the bytes as before). Phase-timer builds, one launcher, the
measure lock, two rounds each, ms per frame of the node loop (`evaluate_vm`):

| Hits a frame | before | decoded once |
| --- | --- | --- |
| 4 | 0.058 / 0.058 | 0.049 / 0.029 |
| 8 | 0.117 / 0.079 | 0.074 / 0.074 |
| 16 | 0.182 / 0.232 | 0.153 / 0.202 |
| 64 | 1.983 / 1.539 | 1.175 / 1.249 |

The lock-free pending-work check: `instance_pump` 0.197 / 0.164 → 0.082 / 0.087 ms at 64 hits. The machine was noisy
that day (frame totals of the same build moved by 3–5 ms at 64 hits between runs), so the phase rows are the evidence,
not the totals; the identity digests did not change.

**Part 2 measured, not built.** Per node the loop costs about 10–13 ns up to 16 hits and about 25 ns at 64 hits: what
grows with the instance count is memory (2,240 instances, each with its own slot, work and defaults buffers), not
decoding. Columns change the order of evaluation, not where each instance's values live, so they would save only the
remaining per-node dispatch (an estimated 3–5 ns of the 10–13): about 0.2 ms a frame at 64 hits on one thread and
0.03 ms at 16, for a second evaluation path, the run cutting and the instance-local classification. The cheaper
lever for the 64-hit case is locality: the pool's slots, work and defaults in one block per pool (a slot also holds
128 deferred signals, 2 KB), so the instance loop walks memory in order.

**Built for #297** (both parts help every template, whatever its graph):

1. **Nodes that only read constants run once**, and again after a parameter write (vm-speed.md, "Constant moves in root
   and child programs", also says why readers do not read the parameter words directly). An ElementHits child runs 4.8
   nodes per evaluation instead of 20.8.
2. **A pool's slots lie in shared blocks** (`SlotBlock`, `LbGeneratorPoolInternal.h`): per instance the slot with its
   `Instance`, the work buffer and the defaults side by side on their own cache lines, and the deferred Signals (2 KB an
   instance) behind all of them. A prepared pool is one block. A pool that grows while playing adds as many slots as
   it has, so 2,240 instances lie in 13 blocks and a template with one instance still takes one slot. One block for
   `maxActivePerTemplate` up front would reserve megabytes for templates that use two or three; instances cannot move
   to a larger block, because the host and their Signal observers point to them. The memory budget and
   `reservedBytes` count whole blocks.

Phase-timer builds, one launcher, one thread on one pinned core, the measure lock, 8 alternating rounds; each value is
the 10th percentile of the frames of a round, median of the rounds, ms per frame (2026-12-18):

| Hits a frame (instances) | Part | Before | Constant nodes once | and shared blocks |
| --- | --- | --- | --- | --- |
| 16 (576) | node loop (`evaluate_vm`) | 0.122 | 0.079 | 0.070 |
| 16 | `instance_evaluate`, the node loop inside | 0.235 | 0.191 | 0.183 |
| 16 | `instance_setup` | 0.210 | 0.197 | 0.187 |
| 16 | whole frame, sparks included | 2.347 | 2.246 | 2.215 |
| 64 (2,304) | node loop | 0.894 | 0.872 | 0.680 |
| 64 | `instance_evaluate` | 1.385 | 1.353 | 1.155 |
| 64 | `instance_setup` | 1.590 | 1.562 | 1.375 |
| 64 | whole frame | 17.00 | 17.14 | 16.74 |

With 16 hits the instances fit the caches and fewer nodes is what helps; with 64 the loop waits for memory, so running a
quarter of the nodes alone changes almost nothing and the shared blocks do. The whole frame is mostly the sparks' own
simulation. Bits unchanged (the identity digests of `liberafx_instance_group_tests`: plain, fixed step, changing time
scale, 1 / 2 / 8 lanes).

Not here: the per-instance setup (`instance_setup`, 1.15 ms at 64
hits, of which the owner reads 0.29) is the next largest host part and is measured separately.

## Part 2, first step: more particle reads on the batch path

`pureParticleOperation` (`LbCpuParticleBatch.cpp`) now also takes Spawn Index (0x29), World Field reads (0x70, 0x72,
0x75, and since #523 0x7A), Collide Scene Depth (0x76) and Nearby Particles (0x67–0x69). Each reads only the particle, its inputs and what
the step fixed before any particle ran (the Field view, the depth image, the start-of-step neighbour snapshot, this
step's first spawned ID), so a block gives the interpreter's bits. Nearby Particles builds its grid lazily and caches the
last query, so a plan with it runs on one lane (`ParticleBatchPlan::threadSafe`); the others may run on several.

`liberafx_math_backend_benchmarks` builds its VM program in the typed layout again (through
`Core/tests/Vm/ProgramFixture.h`) and checks the VM against float steps; `Tools/Measure-VmBaseline.py` no longer
tolerates its failure. Quick run: about 8.5 ns per VM instruction against 3.9 ns direct.

The birth fixtures changed with it: `CpuBirth-unsupported` now uses a Logical node (Compare) to keep Spawn on the
interpreter (Loop Clock by now: Compare and And run on the batch path), and `CpuBirth-neighbor` checks Nearby Particles
in a batched Spawn.

## Part 2, second step: Compare with its Signals, Emit Event (2026-12-19)

A stage with Compare nodes runs on the batch path. Nothing changes in the package.

- **Values.** A Compare node is a value step (`BatchStepKind::Compare`): its number column, and when its Signal goes
  somewhere a mask column of the particles that send it.
- **State.** "Rising edge" needs the particle's last condition. Update keeps it in a byte column per Compare node
  (`ParticleStorage::conditions`), cleared at birth and written when the block's values held, where the interpreter
  commits too. Spawn runs once per particle, so its last condition is always false. `System::run` loads the column into
  the stage's shared VM and stores it back, so the ordered replay of a failed block knows what already fired.
- **Commands.** The plan lists the commands of every Compare node (in the order the interpreter sends them), each with
  its mask column, then the stage entry's. Leaving out the nodes a particle did not send from keeps the order of the
  rest, so one list serves every particle. A node a Signal reaches several times has one command per arrival, so flows
  that branch or merge need nothing more; a plan holds at most 256 commands, and a flow that could overflow the
  program's Signal queue stays on the interpreter.
- **Running them.** A block in which no particle sends runs as before. Otherwise the masked commands run first for the
  whole block when none can fail (their inputs are checked before); with Particle Move or a Location write
  among them, or Emit Event in the entry's flow, the block goes particle by particle, so the first error and the events
  come in the interpreter's order.
- **Emit Event** (0x28) records the particle as it is at that moment, so a block keeps the points
  (`BatchEvents`, at most the 4,096 a system can hold) and the caller records them with the deaths, in slot order, after
  the lanes join. Spawn blocks do the same before each birth.

Fixtures: `CpuCompare-signals`, `-move` and `-late-error`, `CpuEvents-dense` (12,000 drops hit the ground in one step:
more events than a system keeps) and the two samples, in `liberafx_cpu_particle_batch_tests` on 1, 2 and 8 lanes.

ms per frame, one lane, under the measure lock (five runs each, before and after in turn; median):

| Package | Live | Before | After | |
| --- | --- | --- | --- | --- |
| CpuCollideRain | 110 | 0.0689 | 0.0129 | −81 % |
| CpuEventRainSplash | 37 + splashes | 0.0184 | 0.0051 | −72 % |
| CpuEvents-dense (34 frames with 12,000 drops) | 12,000 | 4.255 | 0.103 | −98 % |
| CpuFountain-10000 | 10,000 | 0.0920 | 0.0918 | same |
| engine-fountain-template | 15,800 | 0.3168 | 0.3169 | same |

With eight lanes `CpuEvents-dense` takes 0.071 ms (three runs, before the last clean-up of the code).

### The Constraint Solver's Signal (2026-12-19)

(Since #469 the settings are a record of the system and no particle carries them; op 0xC1 is gone.)
The solver node only recorded its settings (op 0xC1); the solve runs after every particle. A command checks them for each
particle and keeps the last particle's, in slot order, per lane (`BatchEvents::constraint`); the caller hands them to the
solver lane by lane, so the solve sees what the interpreter would leave. In a block whose commands run column by column
only a value that differs from the particle before is checked again. `CpuConstraintCloth` and `constraint-rope` are in
the batch test.

ms per frame under the measure lock: 15 rounds in which the builds run back to back for each package, in rotated order;
medians, and the median of the ratios within a round. A second copy of the old build reads within 0.7 % of the first (1.6 %
for `HitFlash`).

| Package | Lanes | Before | After | |
| --- | --- | --- | --- | --- |
| CpuConstraintRope | 1 | 0.0252 | 0.0139 | −45.2 % |
| CpuConstraintCloth | 1 | 0.3932 | 0.3103 | −20.7 % |
| CpuFountain | 1 | 0.0159 | 0.0158 | 0.0 % |
| ReferenceFire | 1 | 0.0360 | 0.0367 | +1.7 % |
| ReferenceBeam | 1 | 0.0152 | 0.0153 | +0.7 % |
| ReferenceAura | 1 | 0.0260 | 0.0262 | +0.8 % |
| HitFlash | 1 | 0.0062 | 0.0062 | −1.6 % |
| CpuDriftHome | 1 | 0.1591 | 0.1597 | −0.1 % |
| CpuFountain-10000 | 1 | 0.0927 | 0.0934 | +1.2 % |
| engine-fountain-template | 1 | 0.3219 | 0.3223 | +0.7 % |
| engine-fountain-template | 8 | 0.1694 | 0.1714 | +0.7 % |

The solver's code stays out of `runColumnCommands`: inside it, effects without a solver took 2–4 % longer.

### Own attributes, and which nodes may use threads (#500, 2026-12-25)

A swarm of 4,104 particles that reads 22 numbers of its own attributes and writes 6 took 5.7 ms a frame, on one thread whatever
the host offered. Three causes, three changes. No package changes, and every result keeps its bits.

- **What a node reads is part of its definition.** `CustomNodeDescriptor::reads` says what the result of a Parameter node follows
  from beside its inputs: nothing (`Inputs`), what is the same for the whole step (`Step`: the host's quality and finish state,
  Point Set counts, the seeds of the instance), or clocks (`Time`). `isPureCustomNode` asks for it; before, it had a list of ids that
  ended at 47 of the 65 arithmetic nodes and had no quaternion, Random, noise or Collide node. One node outside the list kept the
  whole stage on one thread, ran for every particle where all share its inputs, and could not follow a Signal of the same step.
  `Unstated` is the default, so a host's own node is treated as before until it states what it reads. `BuiltinMathTests` refuses
  a Core node without state that states nothing, and calls each one with other clocks, seeds and quality to see that it is true.
- **A read is a column.** The number of an own attribute is a constant of the program, so the plan knows the column
  (`BatchStepKind::Attribute`, op 0x19) and copies it. A Vector3 is still three steps: a step costs a few ns for up to 1,024
  particles, and joining them would need a new instruction.
- **A write is a column.** `BatchCommand::attribute` names it. Nothing else in the entry's flow reads or writes own attributes, so
  the block writes them after Particle Move has not failed (`writeOwnAttributes`) and keeps no copy. A write that a Compare sends
  no longer sends the block particle by particle either.
- A number that is calculated, or that the particle does not have, still goes through the node's callback, which reports the error.
  That call cleared 2 KB for each particle; it now writes only the words of its inputs.
- **A step is as wide as its live particles need.** More stages may now use wide blocks. A prepared pool host has storage for every
  particle it can hold, so its few particles ran in columns for up to 1,024, each in a page of its own: small effects in a pool of
  200 took 9 to 15 % longer. The thread keeps the columns of each width up to the widest, made together, and a step takes the
  narrowest that holds the live particles (`stepWidthIndexOf`). A gap between the columns, against shared cache sets, did not help.

The swarm in ms per frame, median of 9 under the measure lock; at 1,024 particles a block it has work for 4 threads:

| Threads | Before | What a node reads | And columns | |
| --- | --- | --- | --- | --- |
| 1 | 2.742 | 2.578 | 1.201 | −56 % |
| 4 | 2.763 | 0.721 | 0.335 | −88 % |
| 8 | 2.812 | 0.718 | 0.347 | −88 % |

Small effects in a pool of 200, one thread, against the build before (2026-12-26, quiet PC, measure lock; medians of 7 rounds in rotated
order, the two marked rows 21 rounds, where a second copy of the old build reads within 0.2 % of the first):

| Package | Before, µs per effect and frame | Without the last change | With it |
| --- | --- | --- | --- |
| ReferenceAura (21) | 17.0 | +10 % | +3 % |
| ReferenceBeam | 16.9 | +1 % | −5 % |
| ReferenceFire | 14.9 | +13 % | −5 % |
| ReferenceTrail | 8.6 | +2 % | −3 % |
| HitFlash | 7.1 | −6 % | −10 % |
| HitMarkBasic | 1.8 | −3 % | −3 % |
| CpuCollideRain (21) | 25.1 | +16 % | **+8 %** |

The column in the middle always has 7 rounds. CpuCollideRain really is slower, by 2 µs; why has not been looked for.

Tests: `CpuOwn-values` and `CpuOwn-late-error` (Move fails for particle 40 after the writes) against the interpreter on 1, 2 and 8 lanes.

### Steps every particle shares (#270 B, 2026-12-19)

A plan now puts the steps whose result is the same for every particle first (`gatherSharedSteps`): those that read only
constants, then those that also read this step's bound inputs or the host's quality. They run for one particle, and
only the columns that later steps and commands read are filled: the constants' once, the others' once per step and lane.
An error there fails every block, so the interpreter still reports it in order. Nothing is folded or removed.

The host time nodes counted as per particle until #389 (below): they read the particle's age, or the time of the Spawn
call, of which a step can have several. `CpuBatch-shared` (a constant, a Scalability node whose tier the test changes, and Runtime Effect Age)
fails when such a value is kept too long.

ms per frame under the measure lock: 15 rounds in which the builds run back to back for each package, in rotated order;
medians, and the median of the ratios within a round. A second copy of the old build reads within 0.7 % of the first (1.6 %
for `HitFlash`).

| Package | Lanes | Before | After | |
| --- | --- | --- | --- | --- |
| CpuConstraintRope | 1 | 0.0139 | 0.0138 | −0.7 % |
| CpuConstraintCloth | 1 | 0.3103 | 0.3127 | +0.2 % |
| CpuFountain | 1 | 0.0158 | 0.0157 | −0.6 % |
| ReferenceFire | 1 | 0.0367 | 0.0352 | −4.1 % |
| ReferenceBeam | 1 | 0.0153 | 0.0146 | −5.1 % |
| ReferenceAura | 1 | 0.0262 | 0.0253 | −3.8 % |
| HitFlash | 1 | 0.0062 | 0.0062 | −1.6 % |
| CpuDriftHome | 1 | 0.1597 | 0.1577 | −0.7 % |
| CpuFountain-10000 | 1 | 0.0934 | 0.0951 | +1.5 % |
| engine-fountain-template | 1 | 0.3223 | 0.3103 | −4.3 % |
| engine-fountain-template | 8 | 0.1714 | 0.1576 | −7.7 % |

`CpuFountain-10000` has no shared step, so it only pays for the changed code of the step loop.

### Enum Select (2026-12-19)

In a particle stage an Enum comes from a literal, through a group's Enum input or not; the one other source is Current
Phase (below, 2026-12-22). So the plan knows the chosen branch when it is built and needs no masks:
the nodes of the other branches are left out, as the interpreter skips them, with the Signals they would send or answer,
and an Enum Select is only a name for the chosen value's columns (`EnumBranches`). `CpuBranch-signals` has Compare nodes and Signals in a chosen
and in an unchosen branch; the unchosen one would divide by zero.

`CpuBranch-10000` (10,000 particles, the same branches), ms per frame under the measure lock, median of five rounds (four
more were dropped for every build: other work on the machine had slowed them): 15.5 before and 0.158 after on one lane, 15.6
and 0.065 on eight.

### The owner's phase (#316, 2026-12-20)

A particle stage has a VM of its own, whose phase never left Start. Current Phase and Phase Time there now read the phase of
the effect or Spawnable instance the system belongs to: `System::tick` takes it from the owner's VM after the owner's
evaluation (`InstanceAccess::phase`, the values the owner's own nodes gave), and the stage VMs read it (`setOwnerPhase`).
It is one value for the step, so on the batch path the two nodes are steps that run once per step (`BatchStepKind::OwnerPhase`).
`CpuPhase` plays the three phases at the root and in a Spawnable instance.

### The owner's time (#389, 2026-12-23)

Time in a stage was the particle's age. It is now the time of the effect or Spawnable instance, as everywhere else;
Particle Age is the only node that reads the age. `OwnerPhase` carries the time beside the phase, `Instance::nodeTime()`
gives it to Time nodes, F-Curves without a wire and the `time` of custom nodes, and a warm-up adds its own steps to it.
It is one value for the step, so on the batch path Time and such a curve are steps that run once per step instead of once
per particle. The evaluation itself still runs at the particle's age: Emitter Rate counts it
(`CustomNodeInvocation::evaluationTime`), and Loop Clock at -1 means it. `CpuStageTime` plays all of this at the root and in
a Spawnable instance.

### And, Or, Signal to Number, Quality Branch (2026-12-20)

A Compare node changes only when the values are computed. These four change while the Signals run: what an arriving Signal
does depends on what arrived before it, in the same step or (for some) in earlier ones, and each has a number output that
commands later in the same step read with its new value.

| Node | On a Signal | Kept between steps |
| --- | --- | --- |
| Signal AND | remembers the input; with both in, sends once per step, number 1. Reset forgets the inputs, number 0 | the inputs in *Accumulate* mode; nothing in *Same update* |
| Signal OR | sends for the first Signal of a step, number 1. Reset: number 0 | nothing |
| Signal to Number | Pulse: 1. Latch: 1 until Reset. Counter: + 1. Sends nothing | the latch, the count (exact to 2^53) |
| Quality Branch | sends *true* or *false* by the host's quality, number 1 or 0 | the last number |

What makes blocks possible: which Signals a particle sends and what the nodes then do depends only on the block's values and
on the stored state, never on what a command writes. So it is worked out with the values, before any command runs.

- **Arrivals.** The plan already unrolls the Signal flow into one list in the interpreter's order, with one entry per
  arrival and a mask of the particles that send it. A Signal that reaches one of these nodes becomes a value step: from the
  mask of the arrival and the node's working columns it makes the masks of what the node sends. The commands behind it carry
  that mask. A particle's own order is the list without the entries it is not in, as with Compare.
- **The number.** The interpreter computes everything that depends on it again after each arrival. The plan does the
  same ahead of time: an arrival makes a new number column, the steps that depend on it are added once more with new
  columns, and the commands behind the arrival read those. All of them are kept, also when nothing reads the result, since
  one could fail. For a particle the Signal did not reach the new columns hold the old values.
- **State** lives in a column per node (`ParticleStorage::logical`, doubles for the counter), cleared at birth, written
  when the block's values held, and loaded into and read back from the stage's shared VM by `System::run`, so the ordered
  replay agrees with it. A Spawn stage runs once, from nothing.
- **Sequence.** A Signal output has one destination, so a graph needs a Sequence to send one Signal to a node and to a
  command. It compiles to Core's node that only hands a Signal on; the plan follows it and makes no command. Before this,
  a Sequence kept its stage on the interpreter (`SignalFlow`).

**What stays a fallback** (`Logical`): Loop Clock (it samples a clock with its own errors, and its state is large), Signal
Capture (the value travels with the Signal, so one arrival's later commands read another value than the next one's). Also a step that depends on such a number and that the
interpreter would not compute again (it reports an error there), and a flow past the limits of 256 arrivals, 256 commands,
4,096 columns or the program's Signal queue. An entry flow with such masks runs its commands particle by particle. One rare
case with the default compile (value words reused): a Compare node's Signal sets the age, a curve without an input samples it, and the stage's own
flow reaches one of these nodes; the interpreter then samples that curve again at the new age.

The fixtures `CpuLogical-*` compare the path with the interpreter on 1, 2 and 8 lanes: all modes, Resets within and between
steps, gates behind gates, numbers read before and after a Signal of the same step, the same graphs from the default compile,
and an error that only the kept count brings about. No timings were taken yet.

### Game I/O outputs (2026-12-22)

An output Property publishes a value per particle and step, an output Signal an event per arrival; both go into the system's
queue, which drops and counts what does not fit, so their order is part of the result.

- An output Signal is a command (`kLbPublishSignal`) with the mask of its arrival. An output Property reads its node's
  column as the Signals left it, after the particle's commands (`BatchExtras::outputs`).
- A block only keeps them (`BatchEvents::published`): the Signals that the graph hears, with the Properties of their particles. The join
  publishes them lane by lane, so in slot order, between the replayed blocks; after a command error what came before it
  stays. A block of births keeps Spawn's and Update's apart and publishes them particle by particle.
- What only an input Signal reaches is not in the plan. A step in which one arrives runs on the interpreter, through the
  stage's shared VM with the kept state (`Events`); the next step is in blocks again.

`CpuGameIo-*`: Signals from a Compare node, the stage's flow and an input Signal, a count behind them, both stages, Signals
that the graph does not hear, and an error on particle 40.

### Branches that Current Phase chooses, Branch Time, Previous Value (2026-12-22)

- **Phases.** There are three (Start, Loop, End), one at a time for all particles of a system. A stage whose branches depend on it
  gets a plan for each, decoded with Current Phase as a literal (`decodePhases`), and a step starts by making the owner's
  plan the active one (`selectPhasePlans`: a swap; lanes copy the plan again). Nodes of a branch that does not run keep their state, so the
  places of the state are the same in all three.
- **Branch Time.** A clock per branch and particle (`ParticleStorage::clocks`): 0 at the first evaluation, then the frame's time
  while the branch runs, added in the interpreter's ticks.
- **Previous Value.** Each step has a later time than the one before, so all that is needed is the last input
  and whether there was one: 1 + width columns of `ParticleStorage::logical`. With a Reset that the stage's own Signals
  reach it stays on the interpreter (one that only an input Signal reaches does not).

`CpuPhase-branches` has a Compare node, a count, Branch Time and Previous Value in the branches of the three phases, in both stages;
`CpuGameIo-*` publish what Previous Value gives, across interpreted steps and a replay.

What is left on the interpreter, and why: [vm-speed.md](vm-speed.md), "What still sends a particle stage to the interpreter".
