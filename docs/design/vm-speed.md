# VM speed (#270)

Goal: make the CPU VM faster without leaving the VM. No rebuild per effect, no native code made at run time, and the
same speed-up for every graph however it is written.

## Rules

- **No superinstructions.** No special opcodes for frequent op sequences: they grow the VM and its upkeep.
- **No per-effect C++ and no JIT.** Run-time native code is not allowed on consoles or iOS.
- **No hidden fast paths.** An optimization must apply the same way to every node and every way of wiring them. If
  one way of writing a graph were faster, designers would learn to avoid some nodes. Cost is made visible in the
  statistics instead (#271), and the docs never say which nodes to avoid.
- **Bit-identical.** Results match the current VM bit for bit: fixed step (#147), lanes 1, 2 and 8, and the error a
  block reports (first error in particle order, as the interpreter gives it).
- **Measured in ms per frame** on a quiet machine, under the measure lock (#269), taken per measurement run.

## Baseline (2026-12-17, batch/8 f998bd769)

Machine: AMD Ryzen 9 9950X. Build: CMake Release, MSVC 19.52. Tool: `liberafx_particle_phase_benchmarks`
(600 warm-up and 600 measured frames at 1/60 s). Fixtures come from `fixtures-regen`.

| Fixture | Live particles | Lanes | ms per frame | ns per particle |
| --- | --- | --- | --- | --- |
| `comparison/engine-fountain-template.lfxp` | 15,834 | 1 | 0.594 | 37.5 |
| same | 15,834 | 8 | 0.182 | 11.5 (wall) |
| same, interpreter (`--interpreter`) | 15,829 | 8 | 16.27 | 1,028 (wall) |
| `batch/CpuMatrix-10000.lfxp` | 10,000 | 1 | 3.198 | 320 |
| same | 10,000 | 8 | 0.461 | 46 (wall) |

The earlier figures (about 90 ns per particle for LIBERA FX, about 1.2 ns for Niagara on the same fountain) predate
the #151 fixes. The fountain is now at 37.5 ns per particle on one thread, about 30× the comparison engine's figure.

Phase timers build (`LIBERAFX_PHASE_TIMERS=ON`; it runs on one thread):

| Phase | Fountain template | CpuMatrix-10000 |
| --- | --- | --- |
| Update stage | 0.616 ms | 3.210 ms |
| – value steps (`batch_values`) | 0.472 ms (29.8 ns per particle) | 3.021 ms (302 ns per particle) |
| – per-particle commands (`batch_commands`) | 0.173 ms (10.9 ns per particle) | 0.168 ms (16.8 ns per particle) |
| Spawn stage (about 167 newborns a frame) | 0.075 ms (about 450 ns per newborn) | 0 |
| inputs, emission, finish | under 0.01 ms | under 0.01 ms |

Value steps, per particle (blocks of 32 particles):

| | Fountain template | CpuMatrix-10000 |
| --- | --- | --- |
| steps per particle | 25.5 | 20.0 |
| ns per step per particle (mean) | 1.17 | 15.1 |

The costliest steps (TSC cycles per particle, about 3.4–4.2 cycles per ns):

| Step | Fountain template | CpuMatrix-10000 |
| --- | --- | --- |
| F-Curve (kind Curve) | 29.1 | — |
| custom built-in nodes on `functionBatch` (Compose Vector4, Clamp, Max, …) | 5–8 each | — |
| per-particle custom calls (kind Call) | 79–264 | — |
| `DecomposeM34` (table op through `reference()`) | 337 (6 blocks) | 492 |
| `InverseM34`, `ComposeTransform`, `MatrixMultiplyM34`, `TransformPointM34` | — | 271, 211, 121, 67 |
| column arithmetic (`MultiplyF3`, `DivideF1`, `Float3`) | 1.8 | 2.2 |

### Value steps by change class (stage 1)

The batch plan now gives every value step the class of its result (`ValueChange` in `LbCpuParticleBatchPlan.h`):
constant, frame (from the step's bound inputs), or particle. A pure step takes the most frequent class of its inputs.
Time, attributes, curves sampled by age and particle callbacks are particle; impure calls are treated as particle.
The phase-timers build counts cycles and blocks per class (`step_changes` in `liberafx_particle_phase_benchmarks`).
The instance class is defined but not yet given by the decoder.

| Fixture | constant | frame | particle |
| --- | --- | --- | --- |
| Fountain template | 0.02 % of value cycles (6 blocks) | 4.2 % (36 blocks: Spawn-stage calls) | 95.7 % |
| CpuMatrix-10000 | 0.4 % (313 blocks: the constant parent matrix, every block) | — | 99.6 % |
| CpuFountain-10000 | — | — | 100 % |
| CpuFountain-move-10000 | — | — | 100 % |

In these particle stages almost all value time is per-particle work. Classes and segments (B) and folding (A) remove
little of it. Their gain is in the root, Render Graph and Field programs and in idle effects (#257). The particle
stages gain from C (column kernels for every op, commands and curves) and D (width).

## Where the time goes

1. **Ops without a column kernel.** Only the arithmetic, move, broadcast, extend, truncate, conversion and matrix
   compose ops have column kernels. Every other table op goes through `reference()`. That path gathers each
   particle's inputs into a scratch array, calls the scalar implementation and checks finiteness per particle: 100 to
   500 cycles per particle for the matrix ops. CpuMatrix spends 97 % of its value time there. Column arithmetic costs
   about 2 cycles per particle.
2. **Per-particle commands.** The stage's Signal commands (attribute writes) run one particle at a time in dispatch
   order: about 27 % of the fountain's Update stage.
3. **Curves.** The F-Curve searches its key per particle: the largest single step in the fountain (about 30 % of its
   values).
4. **Values that are the same for every particle are computed per particle.** For example, a value built from
   constants, properties, delta time or the Emitter Matrix (constant columns are filled once, but every step reading
   them runs 32 lanes wide). Their share is not yet counted; the stage-1 analysis gives it.
5. **Spawn.** About 450 ns per newborn, roughly 12× an updated particle.
6. **Graphs outside particles.** The root graph, Render Graph and Field programs are evaluated again every frame even
   when their inputs did not change. In the #257 measurement this was about 30 % of an idle launcher's native cost.
7. **Instruction dispatch** (a `switch` per step and block of 32) is small next to items 1–5 at a width of 32. It
   becomes visible once the kernels are cheap, which is why the column width matters (item C below).

## Directions

All of them follow from the data flow (which values change, and how often), never from which nodes a graph uses.

### A. Converter-wide optimizations (every program the converter writes)

- **Dead value removal:** values that no output, command or Signal reads are not emitted.
- **Common value sharing:** the same op on the same inputs is computed once.
- **Column allocation:** values whose lifetimes do not overlap share columns. Fewer columns keep a block in L1.
- **Constant folding through Core (one implementation):** a value that depends on nothing from outside is replaced by
  its result. Outside means a property, a Signal value, delta time, a Spawn Input, random or a particle attribute.
  The converter does not compute that result in C#. It calls the native Core the editor already loads, through one
  new C ABI function: `libera_vm_fold_constants(program, programBytes, request, results)`. The function evaluates the
  given values with the runtime's own VM and returns their bits. The fold is therefore bit-identical to run time by
  construction. A folded value whose evaluation errs (for example a division by zero) is not folded, so the error
  still happens at run time as it does today. Values built from a Fixed Seed belong to the per-instance class
  (below): they are computed once at load, not folded.
- Folding removes instructions, so the package's compiled weight (#251) drops with it, and the statistics show it.

### B. Segments by change frequency, decided at convert time

- The converter gives every value a class from its inputs: **constant** (folded, see A), **per instance** (Spawn
  Input, seed, Fixed Seed), **per frame** (delta time, properties, Signal values, Emitter Matrix) or **per particle**.
  A value's class is the most frequent class of its inputs.
- The lfxp gets a segment table: the program's instructions grouped by class, each segment with its input words. The
  format version stays 1 (prerelease policy: tool equals runtime).
- At run time:
  - Per-instance segments run once when the instance starts.
  - Per-frame segments run once per step and system ("uniform values once per chunk") and fill constant columns.
    Per-particle steps then read those columns.
  - In non-particle programs (root graph, Render Graph, Field), a segment whose input words equal the previous frame's
    keeps its outputs and is skipped. "Equal" means bit-equal words. Equal inputs to a deterministic op give equal
    outputs, so reuse is bit-identical. This is the user's "split and reuse the earlier results" idea. Whether a
    segment reruns depends on whether its inputs changed, not on how the graph is written.
  - Per-particle segments are cut where their working set would leave the cache (see C).

### C. Pre-decoded ops and column kernels for every op

- At load, a stage's program is already decoded into `BatchStep`s (op, input and output columns). That table
  becomes a table of kernel function pointers with column offsets, so there is no op `switch` and no input lookup per
  block.
- **Every table op gets a column kernel.** The kernels are generated from the op table (`LbVmOperations`) as one
  template per op shape, not hand-written for chosen ops. Each kernel runs the op's scalar arithmetic over the whole
  column, in the same float operations and the same order per lane, so results stay bit-identical. `reference()`
  remains only as the interpreter's path. This removes item 1 for every op at once.
- The per-particle Signal commands become column writes when they only write attributes. Commands whose order is
  observable (events, emits) keep dispatch order per particle.
- The F-Curve gets a column kernel: per-lane key search, and the same segment cache whichever input drives it.

#### Stage C results (2026-12-17)

What landed:

- `vm::columnKernel(op)` (`LbVmReference.cpp`): one kernel per table op, instantiated from the op table at compile
  time. Each kernel runs the same `evaluate()` code as `evaluateReference`, with the op, its word counts and its
  Float outputs known at compile time, so the per-particle op switch and type lookups fold away. Every op the batch
  path did not already have a hand-written column loop for now uses its kernel; the per-particle `reference()` gather
  is gone from the batch path.
- Commands: when every command of a stage is a built-in attribute write (position, velocity, colour, size,
  lifetime, Move, age), a block runs each command over all its particles. Input checks run first; Move, whose failure
  depends on state, runs on a snapshot. A block that would fail is replayed particle by particle from the same state,
  so the error, its particle and the stored values are those of particle order. Any other command (custom, Signal)
  keeps the per-particle path.
- Curves: when a curve's keys are in time order, a lane finds its segment by counting the keys before its sample
  time. This is the same segment the binary search finds (sorted keys leave exactly one pair with
  `left.time < t <= right.time`), and the segment math is shared (`curveSegment`). Unordered keys keep the search.

Bit identity: native ctest 141/141, including the batch tests at 1, 2 and 8 lanes against the interpreter (state,
error code and error order).

Timings, interleaved against stage 1 in one locked session (4 rounds each, median ms per frame). The machine was
busier than the morning baseline (stage 1's fountain read 0.89 ms here against 0.59 ms then), so the ratios are the
result, not the absolute values:

| Fixture | Lanes | Stage 1 | Stage C | Change |
| --- | --- | --- | --- | --- |
| Fountain template (15,834) | 1 | 0.889 | 0.674 | −24 % |
| Fountain template | 8 | 0.300 | 0.251 | −16 % |
| CpuMatrix-10000 | 1 | 3.921 | 3.970 | noise (see timers) |
| CpuMatrix-10000 | 8 | 0.703 | 0.638 | −9 % |

Phase timers, same session (1 lane):

| Part | Fountain stage 1 → C | CpuMatrix stage 1 → C |
| --- | --- | --- |
| Commands (ms) | 0.216 → 0.080 | 0.272 → 0.083 |
| Values (ms) | 0.627 → 0.625 | 4.604 → 3.994 |
| Curve (kcycles per frame) | 573 → 448 | — |
| DecomposeM34 / InverseM34 / ComposeTransform (kcycles) | — | 7666 / 3727 / 3260 → 6993 / 3372 / 2875 |
| TransformPointM34 / MatrixMultiplyM34 (kcycles) | — | 1939 / 1893 → 1477 / 1386 |

What is left after C: the matrix ops' own arithmetic (decompose, inverse, compose) and the per-call setup of
built-in calls (about 240 cycles per 32-particle block, 7–8 cycles per particle). The setup is divided by the chunk
size in D.

### D. Column width (SIMD across particles)

- The block width grows from 32 to a chunk of 256–1024 particles, chosen per stage at load so that the stage's live
  columns fit in L1/L2 (SoA). Dispatch and per-step overhead are then divided by the chunk.
- The kernels are written as plain loops over contiguous columns with `__restrict`, which compilers vectorize with
  SSE2/NEON. No intrinsics per platform are needed for the first step.
- Errors: a chunk that reports an error replays its first 32-particle block in the interpreter, as today. The first
  error and its code stay those of particle order.

#### Stage D results (2026-12-17)

What landed:

- A plan's columns are `width` lanes wide (`ParticleBatchPlan::width`); every kernel takes the width as its stride.
- Update may run chunks up to `kLbBatchMaxWidth` (1024) particles when its blocks are independent (`threadSafe`, the
  condition for several lanes too). The widest power of two whose columns fit in `kLbBatchChunkBytes` (256 KiB) and
  that the system's capacity reaches is the most it gets. A plan starts 32 wide, so a prepared host holds no more
  than before, and widens with the live particles in `updateBatches`, as the particle storage grows (never in a
  steady state). Small systems (capacity under 64) stay at 32.
- Commands still run per 32-particle block after the chunk's values. If a chunk's values fail, the chunk runs again
  block by block (values are pure), exactly as 32-particle blocks always ran; the caller gets the failing block's
  offset and replays that block and the rest of the chunk on the interpreter. `CpuBatch-late-error` puts the first
  error on particle 40 (past the first block) and is checked at 1, 2 and 8 lanes.
- Built-in math columns (`evaluateColumns`) accepted at most 64 particles and sent wider chunks to their
  per-particle path; they now take up to 1024.

Timings, interleaved against stage C in one locked session (4 rounds, median ms per frame):

| Fixture | Lanes | Stage C | Stage D | Change |
| --- | --- | --- | --- | --- |
| Fountain template (15,834) | 1 | 0.485 | 0.367 | −24 % |
| Fountain template | 8 | 0.178 | 0.158 | −11 % |
| CpuMatrix-10000 | 1 | 2.955 | 2.919 | −1 % |
| CpuMatrix-10000 | 8 | 0.446 | 0.450 | ±0 |

Against the stage-0 baseline (0.594 / 0.182 / 3.198 / 0.461 ms) the fountain is now 38 % faster on one lane. The
matrix fixture is bound by the matrix ops' own arithmetic (decompose, inverse, compose: 80 % of its cycles).

Phase timers (fountain, 1 lane): Update 0.490 → 0.290 ms; Compose calls 252 → 128 kcycles, Clamp 129 → 65.

LifetimeColor after D (`CpuFountain-10000`, 1 lane, interleaved): fused 0.094 ms, fusion off 0.107 ms (+14 %). Not
yet at least as fast; the fusion stays.

## Existing code these rules affect

`VfxProgram.CpuOptimization.cs` folds one node pattern (the lifetime-colour chain) into an internal instruction,
`LifetimeColor`. That is a superinstruction that only that wiring gets. Proposal: remove it once C/D make the generic
path at least as fast, measured on `CpuMatrix-10000` and the fountain (it accounts for 7.5 cycles per particle
there). The decision is the coordinator's.

After C (2026-12-17, `CpuFountain-10000`, 1 lane, interleaved): fused 0.173 ms per frame, the same graph with the
fusion off 0.188 ms (+9 %). The generic chain (Age, Lifetime, Divide, Clamp, Subtract, Compose) still pays the
per-call setup of two built-in calls per block, so the fusion stays until D divides that setup by the chunk.

## Stages

1. **Measure** (this page). Add counters for steps per particle by class (constant, per instance, per frame,
   per particle) to the phase-timers build, to size B before building it.
2. **A**: dead value removal, common value sharing and column allocation in the converter, then
   `libera_vm_fold_constants` and folding.
3. **C**: generated column kernels for every op, the kernel table, column writes for commands, the curve kernel.
4. **B**: classes and segments (per frame once per step; per instance once at start; reuse in root, Render Graph
   and Field).
5. **D**: wider chunks.

After each stage: bit-identity against the current runtime (fixed step, lanes 1/2/8, error order), the fixture
benchmarks above in ms per frame, and the editor's CPU cost card (#271) before and after on the same machine.

## Docs

The user docs say that these optimizations do not depend on how a graph is written. There is no guide to which nodes
to avoid. Cost is read from the Statistics card's "CPU on this machine" and the compiled weight.
