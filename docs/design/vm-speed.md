# VM speed (#270)

Goal: make the CPU VM faster without leaving the VM. No rebuild per effect, no native code made at run time, and the
same speed-up for every graph however it is written.

## Rules

- **No superinstructions, never, on any backend.** No special opcodes for frequent op sequences, and no instruction made of several nodes: they grow the VM and its upkeep.
- **No JIT, never.** Machine code made at run time is not allowed on consoles or iOS.
- **The VMs stay, as the standard and portable way:** the live preview and packages loaded in a running game need them.
- **On the CPU, C++ for an effect, generated ahead of time and compiled with the game: not built now and not planned.** It may be considered later, decided by a measurement (user, 2027-01-01). Choosing the operation is 1 to 5 % of the
  CPU's time; what the platform's compiler gains beyond that is not measured. Shaders for the GPU are another matter: [one-vm-source.md](one-vm-source.md), section 4.
- **No hidden fast paths, never, on any backend.** An optimization must apply the same way to every node and every way of wiring them. If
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
  still happens at run time as it does today. Values built from the effect's own seed belong to the per-instance class
  (below): they are computed once at load, not folded.
- Folding removes instructions, so the package's compiled weight (#251) drops with it, and the statistics show it.

### B. Segments by change frequency, decided at convert time

- The converter gives every value a class from its inputs: **constant** (folded, see A), **per instance** (Spawn
  Input, seed), **per frame** (delta time, properties, Signal values, Emitter Matrix) or **per particle**.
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
  than before, and widens as the particle storage grows (never in a steady state). Small systems (capacity under 64)
  stay at 32. Since #500 a step uses the narrowest width that holds the live particles, up to that one: a prepared pool
  host has storage for all it can hold, and ran its few particles in columns that each lie in a page of their own.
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
yet at least as fast; the fusion stayed until #395 took it out.

#### Cost split and per-particle Calls (2026-12-17)

Cost split on one thread at the default width: dispatch is 1–5 % of value and command time, attribute reads and writes
30–50 % in the fountains, intermediate column traffic 11–20 %, and the matrix fixture is 94 % op arithmetic. Across the
samples, 91 % of value time is per-particle Calls (World Field sampling alone 52 %), and 99 % of all value time is
particle-class work. A static count over every sample program finds 27 % of particle-program instructions foldable,
but those are already computed only when their parameters change, so folding gains little at run time.

Two changes followed, both measured interleaved in one locked session (3 rounds, median ms per frame, 1 lane):

- The F-Curve table kernel checks finiteness after its loop instead of returning from inside it.
- Every per-particle Call runs through one block loop. `System::invoke`'s branches became one function per Core
  particle operation (`System::ParticleOps`, found by `particleOperation()` once per block); the interpreter calls the
  same functions, so both run the same code. Custom nodes without a batch entry go through the same loop.

| Fixture | Before | Table check | Block loop |
| --- | --- | --- | --- |
| Fountain template | 0.326 | 0.327 | 0.325 |
| Fountain sim 10k | 0.155 | 0.154 | 0.152 |
| `CpuFountain-10000` | 0.094 | 0.095 | 0.093 |
| `CpuMatrix-10000` | 2.926 | 2.949 | 2.917 |
| `FieldVortexPuff` | 0.599 | 0.606 | 0.596 |
| `FieldWebLines` | 0.530 | 0.530 | 0.533 |
| `FieldImplodeExplode` | 0.363 | 0.359 | 0.361 |

Both are within noise. The Calls' cost is in the operations themselves, not in calling them: World Field (Vector3)
takes about 270 cycles per particle in `FieldVortexPuff` and 6,500 in `FieldWebLines`, Curl Noise about 1,780.

#### Operation bodies (2026-12-17)

Faster bodies for the costliest operations, each bit-identical to the code it replaces (same candidates, same float
operations in the same order). Interleaved in one locked session per change (3 rounds, median ms per frame, 1 lane):

- **Ribbon-shaped World Fields** (`PolylineIndex::query`): a segment whose bounding sphere is provably farther than
  `min(best, radius)` is skipped before its exact distance. The nearest segment, the distance and the budget count are
  unchanged (FieldTests compares the bits with the previous full scan, ties on shared vertices included). World Field
  (Vector3) in `FieldWebLines`: 6,500 → 2,840 cycles per particle; `FieldWebLines` 0.529 → 0.383 ms (−28 %).
- **Curl noise** (`LbFieldNoise.h curl`): its three FBMs walk the lattice once per octave; cell, fade weights and the
  shared hashes are computed once, and each FBM keeps its own float sums in the old order (NoiseNodeTests compares the
  bits with the three separate FBMs). About 1,780 → 1,000 cycles per particle; `ReferenceFire` −30 %,
  `ReferenceSmoke` −29 %, `ReferenceAura` −23 %, `CpuDriftHome` −26 %. The GPU (`LiberaGpuCurlNoise`) is unchanged.

Measured but not changed:

- **Point Set reads** (130–200 cycles per particle): the cost is spread over the input checks, three random numbers,
  the weighted pick and the location encoding; no single part dominates.
- **Matrix operations**: the math itself (micro-benchmark, cycles per call: Decompose 524, of which the three
  deterministic `atan2` take 186 and the rebuild check's three `sinCos` about 90; Inverse 188; Compose 115; Multiply
  32). The deterministic functions are long serial polynomials; evaluating them differently would change their bits.
  In the VM each of these operations also pays about 75 cycles per particle to gather its 12–28 input words from the
  columns and write its result back (Multiply: 107 in the VM against 32 for the math).
- **Faster deterministic `atan2` (not done, 2026-12-17).** Estrin evaluation of today's 15-term series would take
  `atan2` from 31 to 24 cycles (throughput) and 107 to 60 (latency); a 9-term minimax with Estrin to about 18 and 57.
  Both change the double result for 5–50 % of inputs by a few ulp (the float outputs matched in 100,000 samples). The
  gain is only on Decompose (about −8 to −16 %), so the deterministic bits stay as they are.
- **`fmod` in the degree reduction (not done).** An exact remainder without the library call (bit-identical to
  `std::fmod`, checked bitwise on two million inputs) was 10 % slower than MSVC's `fmod` in `sinCosDegrees`, so it was
  not kept.

#### Width sweep, plain build (2026-12-17)

A plain Release build (no phase timers; `LIBERAFX_BATCH_WIDTH_KNOB` lets `LIBERAFX_BATCH_MAX_WIDTH` cap the Update
plan) on batch/9 after the allocation fix (the plan widens to the reserved slots in `reserveSlots`, never inside a
frame). One locked session, 4 fixtures × 6 widths × 3 rounds, 300 warm-up + 600 frames, 1 lane; median ms per frame
(rounds within about ±1.5 %):

| Fixture | 32 | 64 | 128 | 256 | 512 | 1024 |
| --- | --- | --- | --- | --- | --- | --- |
| Fountain template (15,834) | 0.420 | 0.370 | 0.347 | 0.336 | 0.328 | 0.330 |
| Fountain sim 10k | 0.197 | 0.174 | 0.160 | 0.162 | 0.156 | 0.155 |
| `CpuFountain-10000` | 0.103 | 0.095 | 0.094 | 0.097 | 0.094 | 0.095 |
| `CpuMatrix-10000` | 3.028 | 2.957 | 2.928 | 2.940 | 2.909 | 2.929 |

- Wider is faster or equal up to 1024; there is no cache cliff inside the 256 KiB chunk budget. 32 → 1024 gains
  21–22 % on the fountains, 8 % on `CpuFountain-10000` and 3 % on the matrix fixture (bound by its op arithmetic).
- The gain is nearly all in by 256–512 (512 → 1024 within noise). The default (widest that fits, up to 1024) stays.
- Running 32 wide costs the fountain template +27 % against 1024. That is the dispatch and per-step setup a
  32-particle unit pays, and it is the price any design pays that goes back to small units.

#### Node bodies and the Call entry (#292, 2026-12-18)

Measured on batch/10 (the #270 IR in), one lane, under the measure lock. A phase-timer build splits every
per-particle Call into gathering its inputs from the columns, the node body, and the finite check plus write-back
(`call_op` rows of `liberafx_particle_phase_benchmarks`, with `counter_pair_cycles`, the cost of one timer pair, about
29 cycles, to take off each part).

- **The Call entry is small next to the bodies.** Net of the timer, gather is about 2–15 cycles a particle and
  write-back 2–10, plus about one timer pair of loop: about 26 cycles a Call particle for every node. The 75 cycles
  in "Operation bodies" above were for table ops through `reference()`, not for Calls. It matters for cheap Calls:
  Read Custom (0x19, about 46,000 particles a frame across the samples) has a body of about 3 cycles.
- **Bodies, net cycles per particle:** World Field (Vector3) by the Field's shape: ribbon about 2,970
  (`FieldWebLines`), procedural noise about 1,710 (`FieldNoiseSphere`), SDF about 1,010 (`FieldSdfCrawl`), attractors
  and particles 90–290 (`FieldVortexPuff`, `FieldParticleVortex`, `FieldExplosion`); World Field (Scalar) on points up
  to about 1,700 (`FieldTethers`); Curl Noise 840–1,130 (`CpuDriftHome`, `ReferenceFire/Aura/Smoke`); Point Set Read
  about 110, Point Set Sample about 75. World Field is 94–99 % of the value time of `FieldWebLines`,
  `FieldNoiseSphere`, `FieldSdfCrawl` and `FieldParticleVortex`.
- Some field samples spend most of their frame outside the VM (`FieldVortexPuff`: about 0.06 ms of values in 0.6 ms):
  [below](#outside-the-vm).

**Flat Call entry (built).** The per-particle loop lists the words to gather, check and write once per block and runs
three flat loops per particle instead of loops over slots and words: the same copies, checks and order, so the bits
and the first error are unchanged, for every node (Core particle operations and custom nodes alike). Interleaved
with the same base (3 rounds, 300 warm-up + 600 frames, median ms per frame):

| Fixture | Before | After |
| --- | --- | --- |
| `BulletHell` | 0.158 | 0.144 (−9 %) |
| `CpuLogoMorph` | 0.050 | 0.044 (−10 %) |
| `CpuPointSetMorph` | 0.0047 | 0.0043 (−9 %) |
| Fountain template | 0.329 | 0.319 (−3 %) |
| `FieldParticleVortex` | 0.281 | 0.271 (−3 %) |
| `CpuDriftHome` | 0.193 | 0.187 (−3 %) |
| `FieldVortexPuff` | 0.597 | 0.589 (−1 %) |
| `CpuMatrix-10000` (table ops, few Calls) | 2.916 | 2.992 (+3 %, rounds 2.91–3.01: drift) |

**Faster bodies (batch 11, built).** The former bodies are frozen in `Core/tests/Fields/WorldFieldReference.h`;
`liberafx_node_body_bits_tests` compares every output bit with them, for every changed shape, each output alone and all
together, on random positions, lattice points, cell borders, exact ties and outside the reach.

- **Only what the node's output reads** (`world_field::Needs`, every shape). A World Field node reads one output, so
  `sample()` takes the parts to compute and skips the rest: transforms to effect space, an FBM nobody reads, the six
  extra distances of an SDF normal. A Composite adds Influence and Distance, because its folds choose sides by them.
- **Noise: one lattice walk** (`LbFieldNoise.h`; Curl Noise, FBM, Turbulence, Gradient Noise and the Procedural
  Field). The cell, the weights and the position hashes are computed once for every seed read at a point: three for
  curl, a fourth for the Procedural Field's influence. A corner's gradient is one of six axis directions, so its dot
  product is a lookup of a signed offset. Nodes that read only a value compute no derivatives.
  - Leaving out the products with a zero gradient lane changes at most the sign of a zero term. No sum sees that: each
    starts at +0, and adding a zero of either sign never gives −0.
  - The value and the three gradient lanes are four independent sums, added side by side (SSE2, NEON or plain code).
    Each keeps its own order, so this does not reorder a sum.
- **No FMA, checked per toolchain.** `LbFieldNoise.h` and `LbDoublePair.h` now include `LbFloatPolicy.h`, so the test
  programs that compile them outside `liberafx_runtime` are covered too. GCC ignores the pragma and is covered by
  `-ffp-contract=off` in `Core/CMakeLists.txt`. `DeterministicMathTests` (`contractionOff`) fails a build that fuses;
  CI runs it on Linux (clang).
- **Ribbon** (`PolylineIndex::query`): the cell holding the position is searched first, then only cells whose box is
  nearer than the best so far. The segment budget still counts every member in reach. Of segments at exactly the same
  distance (two that meet in the nearest point) the first in the former cell order wins, found from its cell range.
- **Points** (`LbWorldFieldPoints.cpp`): unless the node reads Count, cells farther than the nearest point are skipped.
- **SDF shapes**: the normal's six distances are evaluated two at a time (`LbDoublePair.h`). One template holds the
  formulas for one and two points. Beyond the reach the force is zero, so the normal is skipped there.

Time of one evaluation (benchmark in the bit test, `--time`): Curl Noise with 3 octaves 480 → 165 ns, FBM with 3 octaves
230 → 83 ns, the force of a noise field 268 → 151 ns, the force of an SDF shape 138 → 38 ns.

Whole frames, one lane, median ms per frame. The first group ran 7 interleaved rounds. The second group ran 15 paired
rounds on a quiet machine, because shorter runs contradicted each other (`FieldParticleVortex`: −25 % and +12 %):

| Fixture | Before | After |
| --- | --- | --- |
| `FieldNoiseSphere` | 0.238 | 0.150 (−37 %) |
| `CpuDriftHome` | 0.305 | 0.244 (−20 %) |
| `ReferenceFire` | 0.068 | 0.055 (−20 %) |
| `ReferenceSmoke` | 0.033 | 0.028 (−15 %) |
| `FieldSdfCrawl` | 0.175 | 0.148 (−15 %) |
| `FieldTethers` | 0.108 | 0.097 (−11 %) |
| `ReferenceAura` | 0.046 | 0.043 (−7 %) |
| `CpuMatrix-10000` | 4.192 | 4.165 (−1 %) |
| `FieldWebLines` (15 pairs) | 0.461 | 0.450 (−4 %) |
| `FieldVortexPuff` (15 pairs) | 0.674 | 0.653 (−4 %) |
| `FieldParticleVortex` (15 pairs) | 0.290 | 0.278 (−3 %, within the spread) |
| `FieldExplosion` (15 pairs) | 0.616 | 0.616 (no change) |

Noise and SDF Effects gain most. Where the node body is a small part of the frame, little or nothing shows. `CpuMatrix`
did not repeat the +3 % of the Call step, so that was drift.

Tried and left out: testing two bounding spheres at a time in the ribbon query. It gained nothing measurable.

## Tile fusion and the converter IR (design, 2026-12-17; not built)

What the numbers say, before building either (Rules: measure first; one uniform form; bit-identical):

| Cost (1 thread, default width) | Share | Which work could remove it |
| --- | --- | --- |
| Instruction dispatch | 1–5 % of value and command time | already divided by the chunk (D) |
| Attribute reads and writes | 30–50 % in the fountains | IR: merge repeated reads of one attribute |
| Intermediate column traffic | 11–20 % | tile fusion; IR column allocation |
| Op arithmetic and Calls | the rest; 94 % in `CpuMatrix`, 91 % of sample value time is Calls | operation bodies only |

Static counts over every sample program (from the cost split above):

| Program set | Instructions | Foldable | Common values | Repeated attribute reads | Unused results (upper bound) |
| --- | --- | --- | --- | --- | --- |
| Particle programs | 6,472 | 1,731 | 21 | 113 of 573 reads | 132 |
| Other programs (root, Render Graph, Field) | 2,836 | 1,242 | 114 | — | 1,065 |

### Tile fusion: do not build now

Tile fusion runs every value step of a chunk over a tile of 8–32 particles before moving to the next tile, so the
intermediates stay in registers or L1. The sweep is the evidence against it today:

- Its upper bound is the intermediate traffic, 11–20 %, and only the part that misses L1 (the chunk's columns already
  fit L2 by construction).
- It brings back per-tile dispatch: every step runs once per tile instead of once per chunk. At 32 particles that
  costs the fountain +27 % (table above), more than the most it could save.
- It would only pay with a dispatch far cheaper than today's (a pre-decoded kernel table with no per-step setup),
  and then it would have to be measured again. Recheck it only if the IR below leaves intermediate traffic as the
  largest remaining share.

### Converter IR: build in this order

A converter-internal IR (never stored in `.lfxp`; the format version stays 1) between the graph and the bytecode
writer. Every pass works on the data flow, never on node patterns, so it applies the same way to every graph. The output
runs on today's VM unchanged; results stay bit-identical (the passes only remove or reuse work that gives the same bits).

1. **Repeated attribute reads merged** (113 of 573 particle reads). The earlier expectation (6–10 % on the fountains)
   was wrong: the four fixtures have no repeated read, so the pass leaves them unchanged. Their attribute cost is the
   reads themselves. Measured results are in "Converter IR: built" below.
2. **Unused results removed** (up to 132 particle and 1,065 other instructions) and **common values shared** (21 / 114).
   Small in particle programs; larger in root, Render Graph and Field programs, which run every frame.
3. **Column allocation**: values whose lifetimes do not overlap share a column. Fewer columns let more particles fit
   the 256 KiB chunk and shrink the intermediate traffic without tiles.
4. **Constant folding through Core** (`libera_vm_fold_constants`, C ABI; the converter never computes values in C#,
   #291). 27 % of particle instructions are foldable, but they already run only when their parameters change, so the
   run-time gain is small. It shrinks the compiled weight (#251) and the non-particle programs, and it is the
   prerequisite for B (segments by change frequency).

Each pass lands on its own, with: bit-identity against the current runtime (fixed step, lanes 1/2/8, error order),
the four fixtures and the samples in ms per frame under the measure lock, and the compiled weight before and after.

### Converter IR: built (2026-12-18, passes 1 and 2)

Since #395 the passes are the shared ones of `Converter/Ir` ([effect-ir.md](effect-ir.md)), with the same packages.
`VfxProgram.Encode` is `Lower` → passes → `WriteIr` (`VfxProgram.Ir.cs`, `VfxProgram.IrPasses.cs`). With no pass
the writer gives the old encoder's bytes for every program (checked program by program over every sample, game
template, benchmark and comparison fixture). The passes run on distribution CPU particle stages
(`VfxEncodeOptions.Optimize`; bound inputs pinned); live preview and the debugger keep every node. A node a pass
removes becomes an alias (of the earlier value, or of a zero constant when nothing reads it), so node ids, indices
and the metadata tails never move. `LIBERAFX_IR_PASSES` limits the passes for measurement: 0 none, 1 only the sharing of equal
values (both points below), unset also the numbers inside the content of one card (#648) and the removal of unread ones.

- Pass 1: a particle attribute read (operations 0x10–0x19) or the evaluation time that an earlier node already read,
  with the same inputs and branch guard, becomes an alias. Writes are Signal commands, which run after every value,
  so every read in one evaluation sees the same particle.
- Pass 2: a table operation equal to an earlier one (sources seen through aliases, constants by value) becomes an
  alias; an unread table operation that only moves words (Move, Broadcast, Extend / Truncate, Mask, matrix rows and
  axes, Int32 to Scalar) gives up its instruction. An unread operation that may stop evaluation with an error stayed
  (user decision, 2026-12-18). Since #581 a wrong calculation gives 0 and stops nothing, so it goes too (foundation 2, P5, 2026-12-31).

Counts (`--vm-ir-report`; 94 samples, 232 distribution stage programs):

| | Before | After |
| --- | --- | --- |
| Instructions | 13,384 | 13,016 (−368: 116 reads merged, 193 shared, 59 unused removed; 63 unused kept, they may fail) |
| CODE words | 52,358 | 51,135 (−2.3 %) |
| Value words | 45,428 | 44,796 |
| Attribute reads | 610 | 494 |
| Package bytes | 1,593,672 | 1,585,156 (−0.5 %) |

The game templates lose 3 instructions; the benchmark and comparison fixtures none. 35 of 94 samples change, most of
all the module-built Reference effects (about 5 % fewer instructions).

Bit identity: every sample, benchmark and comparison package compiled with passes 0, 1 and all, run 90 + 90 frames
(`liberafx_particle_phase_benchmarks --checksum`: a hash of every CPU system's particle snapshots) at 1, 2 and 8
lanes and on the interpreter: 435 comparisons over 109 packages, none differ.

Again on 2027-01-01, with the shared passes and with every unread calculation gone (foundation 2, P5): 96 of the 105 samples have CPU
systems that can be stepped this way, and 240 frames of each, hashed from the first one, are the same with passes 0, 1 and all, at 1, 2 and 8 lanes and on the interpreter,
each at the package's own step and at 30 steps a second: 2,112 comparisons, none differ. The passes change 73 of the 105 packages, and 61 of these have particles
in those frames. 22 samples have none there (they wait for a Signal or a game), so they say nothing. `SoundSignals` stops in the third
second, with and without passes, as this program does not collect what an effect sends; its first 60 frames are the same as well.

Timings: ms per frame, 1 lane, 300 warm-up + 600 frames at 1/60 s, median of 5 interleaved rounds in one locked
session. Each sample's three packages come from one graph (separate compiles draw new ids and moved even identical
programs by ±10–17 %); the fixtures are the same bytes three times, as the control.

| Package | Live | Passes 0 | Pass 1 | Passes 1–2 | Change |
| --- | --- | --- | --- | --- | --- |
| Fountain template (control) | 15,822 | 0.333 | 0.335 | 0.335 | +0.6 % |
| Fountain sim 10k (control) | 10,055 | 0.157 | 0.156 | 0.156 | −0.6 % |
| `CpuFountain-10000` (control) | 10,000 | 0.096 | 0.095 | 0.095 | −0.6 % |
| `CpuMatrix-10000` (control) | 10,000 | 2.969 | 2.949 | 2.981 | +0.4 % |
| `ReferenceRainSnow` | 1,080 | 0.250 | 0.247 | 0.244 | −2.5 % |
| `FieldActorSwarm` | 120 | 0.056 | 0.054 | 0.055 | −2.0 % |
| `CpuDriftHome` | 400 | 0.207 | 0.195 | 0.200 | −3.8 % |

The gain is where the passes remove work (2–4 % on the samples that change), and nothing elsewhere. The other
Reference effects end or hold fewer than 100 particles in the measured frames and read as noise.

### Pass 3 (column allocation): measured, not built (2026-12-18)

The CPU batch decode (`decodeBatch`) gives every step's result fresh columns; the converter's shared value words
(`ShareValues`) do not reach it, so column reuse would be a runtime change in the decode, not a converter pass. A static
estimate over the 232 + 76 distribution stage programs: reuse about halves the columns (median 65 → about 32) and lets
139 of 308 programs run one width step wider (71 from 512 to 1024, 65 from 256 to 512). The width part of that gain was
measured directly: the same packages on a build whose chunk budget is 512 KiB instead of 256 KiB (the widths reuse
would allow; same session, 5 interleaved rounds, 1 lane):

| Package | 256 KiB | 512 KiB | Change |
| --- | --- | --- | --- |
| Fountain template | 0.334 | 0.331 | −0.9 % |
| Fountain sim 10k | 0.156 | 0.154 | −0.8 % |
| `CpuFountain-10000` | 0.096 | 0.095 | −0.2 % |
| `CpuMatrix-10000` | 2.983 | 3.147 | +5.5 % |
| `ReferenceRainSnow` | 0.245 | 0.246 | +0.4 % |
| `FieldActorSwarm` | 0.055 | 0.054 | −1.3 % |
| `CpuDriftHome` | 0.196 | 0.194 | −1.3 % |

At most about 1 %, as the width sweep above predicted (512 → 1024 within noise). Reuse would also keep the footprint
at 256 KiB, which avoids the matrix fixture's loss, but the footprint does not limit the others (no cache cliff in
the sweep). By the rule "a pass that shows no gain stops there", pass 3 is not built. Recheck it if a later change
makes the per-step cost small next to memory traffic.

### Constant moves in root and child programs (#297)

Root, child Effect Graph and Render Graph programs (not optimized) hold 10,646 instructions in the samples, templates
and fixtures, 2,861 of them constant moves (a Float / Vector / Color node copying its parameter). Run there, passes 1–2
would remove at most 3,130 instructions and 801 of the moves (an upper bound: it ignores readers outside the program).
They do not run there: games edit those programs' parameters by node (PMAP, `setParameter`) and hosts read values by
node, so merging or dropping a node would drop its parameter record. #276 measured these moves as most of a child instance's ~21 nodes.

**Constant move forwarding was the plan and is not what was built.** Readers that take the parameter words directly see
a write at once. A moved value changes only at the next evaluation, and Signals, deferred Signals and the pure refresh
read values between the two, so forwarding would change results, not only speed.

**Built instead: the nodes that only read constants run once, then again after a write.** At load the program lists the
nodes to run while nothing was written (`steadyNodes`, `LbVfxProgram.cpp`). Left out are unguarded table operations
whose inputs are constant words or the results of such operations, so `ComposeMatrix` of constants goes too, not only
moves. The instance keeps their values. `setParameter` and `overrideValue` mark the instance, and its next evaluation
runs every node. A write therefore appears exactly when it did before, values stay readable by node, and the dirty
refresh needs no change. A failed evaluation, a debugger or a node profiler also runs every node. Every root, child and
Render Graph program gets this, whatever its nodes are. Results: cpu-particle-speed.md, Step 3.

Naming (#291): the IR and its passes belong to the CPU converter, named by the same rule as the GPU converter
(`Converter/Gpu` today). The rename is #291's; the IR code should not pick a third name in the meantime.

## What is left (#270 and the VM part of #151, 2026-12-19)

Measured with the phase-timer build over the 94 samples and the benchmark fixtures (60 warm-up and 240 measured frames,
one lane, not under the measure lock: shares, not timings). `liberafx_particle_phase_benchmarks` now prints each stage's
path and the reason for the interpreter after its table.

- Value cycles on the batch path by change class, all packages together: particle 97.5 %, frame 2.3 %, constant 0.3 %.
  The frame class is 4–6 % of the value time in the fountains (the Emitter Matrix work of Spawn, done again for every
  block) and 8–11 % in two small effects; the constant class is 2–7 % in the smallest effects.
- A stage on the interpreter costs about 40 times one on the batch path (0.6 µs per particle and stage in small graphs).
  In the samples these are: Compare with Emit Event (two effects), the constraint solver's Signal (cloth, rope), and
  stages with Game I/O outputs (fixtures).

In order of benefit:

| | Item | Expected gain | Size | Needs |
| --- | --- | --- | --- | --- |
| 1 | **Built 2026-12-19** ([cpu-particle-speed.md](cpu-particle-speed.md), "Part 2, second step"): Compare nodes and their Signals on the batch path, with a mask per block; Emit Event as a command (#151) | 80–90 % of the Update stage of effects with collision or condition events | middle | per-particle node state that the interpreter replay can also read |
| 2 | **Built 2026-12-19** (same document), without masks, because the branch is known when the plan is built: Enum Select and branch guards (#151) | the same factor for graphs with branches; no sample has one in a particle stage | middle | 1 (masks and state) |
| 3 | **Built 2026-12-19** (same document): the constraint Signal (#151); flows that branch, merge or reach a node twice came with 1 | at most 23 % of the cloth's frame, 50 % of the rope's | small | none |
| 4 | **Built 2026-12-19** (same document): constant and frame steps once per simulation step instead of once per block (#270 B, #151) | 4–5 % of the fountains' frame, 2–7 % of the value time of small effects | small | none; a failing step fails every block, so the interpreter replays in order |
| 5 | **Not needed** (2026-12-22): Game I/O outputs, Branch Time, Previous Value and Current Phase's branches went to the batch path instead; the table below has the rest. Was: the interpreter in blocks of 32 (#151) | only for what 1–3 leave | large | |
| 6 | **Not needed** (2026-12-26): an idle root runs no node any more, see below. Was: skipping sections whose inputs did not change (#270 B) | under 4 % of an idle copy | middle | |

The measurement for item 6: 256 copies of an effect whose root only waits, as a game keeps them ready, on one thread, with
`LIBERAFX_PHASE_TIMERS`. The timers are in the numbers, and other work ran on the PC, so only the shares count.

| Package | one copy, one frame | node loop of the root | nodes that ran |
|---|---|---|---|
| `ElementHits` (a launcher that waits for a Signal) | 1.4–2.1 µs | 0.04–0.05 µs | 0 |
| `FluidFire` (nearly empty root) | 0.9–1.1 µs | 0.03 µs | 0 |
| `GpuCurl100k` (its root follows the time) | 1.6–1.7 µs | 0.3 µs | 4 |
| `DirectPointSetRings` (its root moves all the time) | 2.5–3.6 µs | 1.3–2.0 µs | 40 |

The steady nodes of #297 already leave out every node whose inputs did not change, so nothing is left to skip. The rest of an idle
copy is the frame around the graph (boundary, pumps, the groups), which skipping sections would not touch. Without timers
`liberafx_small_effect_benchmarks <package> 256 600 3` gives the time of one copy: 0.8–0.9 µs for `ElementHits`.

Not built, by the rule that a pass whose effect is under about 1 % is left out:

- **Pass 4, constant folding through Core.** Its prerequisite (the C ABI evaluation) is in, but all constant steps
  together are 0.3 % of the value cycles, and item 4 removes that share at run time for every graph. Folding would only
  make packages smaller.
- **Move forwarding for root and child Effect Graphs.** Forwarding changes results (see "Constant moves in root and
  child programs"); the steady nodes of #297 took the gain instead.

Count after items 1–4 (2026-12-20, stages and their path, no timings): the 72 sample and reference packages with CPU systems
at the root have 232 Spawn and Update stages, and all of them run on the batch path. In all compiler fixtures 13 of 702 stages
are left: six Update stages with Game I/O outputs, the six Spawn stages beside them, and one with a Logical node (Loop Clock),
which is there to test the interpreter. So what is left costs only effects that users make.

And, Or, Signal to Number and Quality Branch, whose state also changes while Signals run, followed on 2026-12-20
([cpu-particle-speed.md](cpu-particle-speed.md)). Work that needs the GPU particle record (#225) and the other CPU renderers is not here.

### What still sends a particle stage to the interpreter (2026-12-22)

From the planner (`decodeBatch`, `buildBatch`, `System::tick`), counted by loading every package. Samples: the 97 sample
packages, 274 stages, all on the batch path before and after. Fixtures: the 615 packages of the compiler fixtures with 1,092
stages, before this change; 19 were not on the batch path.

| Reason | What it is | Samples | Fixtures before | Now |
| --- | --- | --- | --- | --- |
| `gameIo` | output Property, output Signal, input Signal port | 0 | 7 | batch path; only a port whose value has no columns is left |
| `branchGuard`, `enumSelect` | a branch that Current Phase chooses | 0 | 2 | batch path, a plan per phase. Left: a selector that is neither a literal nor the phase |
| `statefulNode` | Branch Time | 0 | 0 | batch path |
| `logical` | Previous Value | 0 | 0 | batch path, unless the stage's own Signals reach its Reset |
| `logical` | Loop Clock, Signal Capture | 0 | 1 | interpreter: large state and errors of its own; a value that travels with one arrival |
| `customNodeState` | a custom node with state, set-up or clean-up | 0 | 0 | interpreter: the state is the project's own memory per particle |
| `particleRead`, `operation`, `boundCustomInput` | a particle operation, VM operation or bound custom input without a block form | 0 | 0 | interpreter |
| `signalFlow`, `columns` | more than 256 commands or arrivals, 4,096 columns | 0 | 0 | interpreter |
| `spawnNeedsUpdate` | a Spawn beside one of these Updates | 0 | 9 | follows its Update |
| `events` | a step in which an input Signal arrives | — | — | that step only |
| `valueError`, `timeContext` | an error, or a time the VM refuses | — | — | the error must come in particle order |

All items of the table above that were planned for this path are in: steps every particle shares, the Constraint Solver's Signal, Enum
Select and branches, And / Or / Signal to Number / Quality Branch, Current Phase and Phase Time.

## Existing code these rules affect

The converter and the batch planner joined one node pattern (the lifetime-colour chain) into an internal instruction,
`LifetimeColor`. **Removed with #395**: an instruction belongs to one node ([effect-ir.md](effect-ir.md), section 2.4). Only the fountain
fixtures had the pattern, no bundled sample. Before that, the chain took 0.107 ms per frame against 0.094 ms joined
(`CpuFountain-10000`, 1 lane, after D); not measured again since.

<a id="outside-the-vm"></a>
## Outside the VM: the World Field work of a frame (#298)

Measured with new phases around the World Field frame (`field_capture`, `field_linger_step`, `field_linger_deposit`,
`field_bind` and its linger / points parts, `field_simulation`, `field_unbind`). It is not the gather of the published
Fields (`field_capture` is 0.0003–0.12 ms). Two steps on grids took the time, whatever the effect draws:

- the **lingering wind** (a Field with Linger): one hash map entry per 1 m cell, walked and looked up seven times per
  cell each frame, with about 5,000 allocations a frame. Now sorted rows of 16 cells, walked once, no allocation.
- the **Simulation Field** (Velocity / Fluid): a bounds test for every neighbour read in 20 pressure iterations. Now
  grids with a one-cell border at rest, and the working grids are reused.

Both are the steps themselves, so every Field with Linger and every Simulation Field gains, whatever feeds it. Release
builds, one lane, the first 300 frames, five interleaved rounds under the measure lock, median ms per frame
(2026-12-18):

| Sample | Before | After | What ran |
| --- | --- | --- | --- |
| `FieldVortexPuff` | 2.051 | 0.890 | Simulation Field, 24 × 16 × 16 cells, Fluid |
| `FieldImplodeExplode` | 0.652 | 0.134 | Linger |
| `FieldExplosion` | 0.703 | 0.154 | Linger |
| `FieldParticleVortex` | 0.385 | 0.398 | neither |
| `FieldWebLines` | 0.740 | 0.738 | neither |
| `CpuFountain` | 0.013 | 0.013 | no Field |

These numbers are higher than the 0.60–0.68 ms of `FieldVortexPuff` (and 0.36 ms of `FieldImplodeExplode`) elsewhere on
this page. The sample, the one lane and the 700 live particles are the same; the frames are not. Those runs average 600
frames after 300 warm-up frames, and the puff ends inside that window (0 live particles at its end), so frames with
nothing to do lower the mean. The table here averages the first 300 frames, all of them while the puff plays. The same
two builds in the 300 + 600 window, without the measure lock: 0.637 before, 0.277 after.

Bits: the checksum of every frame of all 94 sample packages is unchanged (plain, fixed step 30 Hz, changing time scale;
1, 2 and 8 lanes). The lingering wind used to add neighbours in the order of the standard library's hash map, which
differs between platforms; the order is now fixed.

What was left in the Simulation Field's step was mostly sampling its Source Field at each cell (about 60 %). The faster
node bodies of #292 help there too, and the step now asks for the force only (`world_field::NeedForce`). Then come
advection and the pressure iterations. The step runs on one thread. Both changes together, 15 interleaved rounds under
the measure lock, median ms per frame:

| Sample, frames | Before | #298 | #298 and #292 |
| --- | --- | --- | --- |
| `FieldVortexPuff`, first 300 | 2.246 | 0.931 | 0.706 |
| `FieldVortexPuff`, 600 after 300 | 0.657 | 0.271 | 0.217 |
| `FieldExplosion`, first 300 | 0.696 | 0.159 | 0.146 |
| `FieldExplosion`, 600 after 300 | 0.565 | 0.108 | 0.110 (no change from #298) |

The sections also show without the phase-timer build: `Measure CPU cost` in the editor and `libera_statistics` over MCP
name World Fields, the lingering wind and the Simulation Fields.

<a id="f-curve-tables"></a>
## F-Curve tables

Every F-Curve becomes a table (LUT) at conversion, so every curve costs the same whatever its keys, and the CPU and the
GPU read it with the same operations. Decisions (user, 2026-12-17):

- Resolution: 512 samples over the keys' time range by default. The effect sets it, and a node may override it. Both
  are Advanced settings.
- A checkbox to bake tables, on by default, also Advanced. Off evaluates the keys exactly (CURV).
- Samples are 8, 16 or 24 bit levels between the sampled minimum and maximum; 16 by default. There is no float mode,
  because every mode must be deterministic across platforms (#144).
- The editor bakes from its own evaluator (`FCurve.Evaluate`, weighted tangents included). Before, the runtime
  ignored the weights and the editor drew a different curve from the one that played.
- The editor's curve line is the table (`CurveEditorViewModel.RuntimeCurve`). A curve edit to a table curve takes the
  full recompile, not the key delta, so the preview plays what exports.
- Outside the keys' range the end samples hold (clamp). There is no repeat setting.
- Steps (the end of a Constant segment, or two keys at one time) snap to the nearest sample edge (user decision,
  2026-12-17). The sample before the edge carries a step marker and holds its value up to the edge, with no
  interpolation across it; the sample at the edge reads the value just after the jump. The jump lands at most half a
  sample from its key (512 samples: within 0.1 % of the curve's time range). The cost stays constant: no per-curve
  step list and no automatic growth of the sample count; a node's **Table samples** tightens it. Markers are one bit
  per sample after the levels, stored only when the curve has a step (CLUT flags 1, LGPK integer bit 24). The editor
  draws the snapped edge, since it draws the table.

The lookup (`GpuCurveTable.Lookup`, `LbCurveLut.h curveLutLookup`, the CurveLut section of `GpuShared/GpuInterpreterCore.lsl` (`LiberaGpuCurveLut`, op 77)):

1. `q = (t - timeMin) * stepsPerSecond`, clamped to `[0, (samples - 1) * 256]`; NaN reads 0. One subtract and one
   multiply, so nothing can fuse.
2. `i = min(q / 256, samples - 2)`, `f = q - 256 i`: linear interpolation in 256 steps between two samples. When
   sample `i` carries a step marker and `f < 256`, `f = 0` (the sample holds).
3. `L = a (256 - f) + b f` in integers: exact, below 2^32 for 24-bit samples.
4. `L` is rounded to float by integer round-to-nearest-even. The top bit comes from the converted float's exponent and
   is corrected by an integer check, so the conversion's own rounding never matters. Below 2^24 (every 8 and 16 bit
   table) the conversion is exact.
5. `bias + float(L) * unit`. `unit` is a power of two, so the product is exact and a fused multiply-add gives the same
   bits. The final add is the only rounding of 8 and 16 bit tables, and it has two terms, so nothing can be
   reassociated. 24-bit tables round twice (L, then the add), both deterministic.

`unit` is the smallest power of two with `levels * 256 * unit >= max - min`, which gives up at most one bit of level
range. The error against the sampled curve stays within `(max - min) / (2^bits - 1)` plus one interpolation step.

Format: the program's `CLUT` block (docs/design/bytecode.md); the Curve instruction's operand 5 names the table, or
`0xffffffff` for the keys. Each program keeps its own tables, with equal tables stored once. One pool per package was measured
and dropped (2026-12-17): across the samples it would save about 0.5 KB per package, memory only, while making a
program's load depend on its package.

On the GPU an F-Curve is one CurveLut instruction (LGPK opcode 77): a = time, d = the header (time min, steps per
second, unit, bias) as a Float4 immediate, integer = samples | bits << 16, aux = the first word of the samples in the
packet's constant pool. No engine binding changes. GPU particle F-Curves always read a table, baked from their curve
at the effect's resolution and precision (before, a 17-sample unrolled lerp). A CPU sprite drawn on the GPU path reads
the CPU VM's table, so both give the same bits; with the table off it unrolls the keys as before. Core's LGPK
validators check the header, the sizes and that the samples lie inside the pool.

Tests: `--gpu-core` (an F-Curve lowers to one CurveLut with its words in the pool; the effect resolution reaches GPU particles), `CpuSpriteGpuCurveTests` (the CPU sprite kernel gives the table's bits), `--curve-lut` (rounding against the IEEE conversion, sample reads, clamp, error bounds per precision, a cubic that leaves the range of its keys, equal tables stored once,
settings), `liberafx_curve_lut_tests` (Core and the .lsl compiled as C++ give the same bits for 8, 16 and 24 bit tables,
words crossed, edges and NaN), and the Timeline's curve compilation (table by default, keys when off).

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
