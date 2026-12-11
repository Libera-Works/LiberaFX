# Typed VM values (#144)

Status: design draft, 2026-12-12. Nothing is implemented yet. The baseline below was measured on main `2ab62a96`.

The VM is rebuilt so that:

- every value takes exactly its type's width;
- matrices are VM types with one instruction per operation;
- instructions are compact;
- custom nodes and `.lsl` registers are typed;
- the GPU particle record is declared per system instead of a fixed 80 bytes.

The user set the goal: the cleanest and fastest model, whatever the effort. Prerelease policy applies. The format versions stay 1, there are no readers for the old format, and all samples and fixtures are regenerated. This includes the roughly 40 bundled samples that have drifted from `--write-authoring-samples`.

## Open questions (need the user's decision)

1. **How far the bit-identical CPU promise reaches.** The decision says "deterministic CPU math (no FMA contraction, fixed operation order)". There are two levels:
   - **(a) Same platform and compiler (proposed for this issue).** This is today's promise 1 in [time-determinism.md](time-determinism.md), now kept true for the float VM. Batch and interpreter stay bit-identical, and the contraction flags and pragmas below are enforced.
   - **(b) Across x64/ARM64 and compilers.** This also needs Core's own `sin`/`cos`/`atan2`/`exp`/`pow`/`sqrt`-free code paths, because the C library differs per platform. It costs a math library and some speed in trigonometry-heavy graphs.

   Proposal: (a) now. Write Core's math entry points so that (b) only means replacing their bodies.
2. **Origin rebasing for long-lived moving effects.**
   - Proposal: the instance origin `O` is fixed when the instance starts. A long-lived effect attached to an actor that travels far from its start loses precision with distance. Float spacing is about 0.5 mm at 8 km and about 1 mm at 16 km from `O`.
   - Option: rebase `O` when the Owner translation passes a threshold (for example 4 km). Core would shift every world-space particle, the Field data and the trails by the difference in double.

   Is "fixed per instance" enough for the first version?
3. **World positions in Game I/O properties.**
   - A `Float3` Input Property that a game fills with a world position (a target, a hit point) would arrive as float after the origin decision, so it would lose precision far from the world origin.
   - Proposal: add a property kind **World Position** (Float3). Core subtracts `O` in double on input and adds it back on Output Properties.
   - Plain `Float3` stays a plain value.
4. **What the VM's `Time` value is after long play.**
   - Effect time is double, but VM values are float. `Time` read in a graph becomes `float(effectTime)`, so its spacing is about 8 ms after one day and about 1 ms after three hours.
   - Proposal: keep `float(effectTime)` and document the limit. Phase Time and Age stay small.
   - Alternative: expose time wrapped into a fixed period that the author picks.

Everything else in this document is a proposal that follows from the decisions recorded in the issue. Review it as a whole.

## Baseline (before the rebuild)

### How to rerun

```powershell
pwsh -NoProfile -File Tools/Measure-VmBaseline.ps1 -OutDir <new absolute directory>
```

The script does the following:

1. Builds `Tests/CommentImageSmokeTests.csproj` in Release.
2. Writes fresh fixtures with `--particle-benchmark-fixtures <dir>/fixtures`, using an isolated `LIBERAFX_DATA_ROOT`.
3. Configures `Runtime` with `-DLIBERAFX_BUILD_BENCHMARKS=ON` and builds `liberafx_particle_host_benchmarks` and `liberafx_math_backend_benchmarks` in Release.
   The full sweep takes about 45 minutes, most of it CpuMatrix at 32 hosts. Use `-Hosts 1,8` or `-Counts 1000` for a quick check.
4. Runs every fixture below for 1, 8 and 32 hosts, in automatic mode (the batch plan where a stage is eligible) and with `--interpreter`. Each run is repeated 3 times with 30 warmup frames, 120 measured frames and dt 1/60.
5. Writes `summary.csv` (one row per run), the raw outputs, and `math-backend.csv`.

| Fixture | What it is |
|---|---|
| `CpuFountain-<n>` | Reference compile (`OptimizeCpuParticleKernels = false`). Movement, gravity and lifetime colour fade. One burst of n particles; all stay alive. |
| `CpuFountain-aot-<n>` | Distribution compile: the C# kernel peephole (lifetime colour into custom op `0x49`). This is the "AOT" path. There are no generated native kernels today. |
| `CpuFountain-binary-<n>` | The reference package optimised offline by `CpuParticleBinaryOptimizer`. |
| `CpuMatrix-<n>` | New for #144. A matrix-heavy Update. Per particle it does: Transform (TRS from position and velocity), Matrix Multiply with a constant parent, Matrix Inverse, two Transform Points (to local and back), and Decompose (its scale multiplies the velocity). It sets position and velocity. Written by `ParticleBenchmarkFixtures.MatrixVariant`. |

After the rebuild, run the same script on the new main and compare `summary.csv` row by row. Checksums change, because float replaces double. Whether results are correct is covered by tests, not by this benchmark. The fixtures are regenerated by the same writer, so the graphs are identical.

### Machine and build

| Item | Value |
|---|---|
| CPU | AMD Ryzen 9 9950X, 16 cores / 32 logical processors |
| Memory | 94 GB |
| OS | Windows 11 Pro 10.0.26300 |
| Compiler | MSVC 19.52.37029 (Visual Studio 18 2026 generator), CMake 4.4.2 |
| Build flags | `/O2 /Ob2 /DNDEBUG`, no `/arch`, no `/fp` flag (default `/fp:precise`) |
| Threads | One calling thread, hosts advance serially. No EffectWorld workers, no drawing, no GPU work. |
| Source | main `2ab62a96` plus the `CpuMatrix` fixture writer |

### Results

Simulation time is the mean over all instances in ms per frame, averaged over 3 repeats. The p95 is the worst p95 of the three repeats.

Measured 2026-12-12 on main `2ab62a96` with the script above. The mean is over 3 repeats, and p95 is the worst of the three. One cell has fewer runs: the session was stopped for low system memory before the last two CpuMatrix-10000 / 32-host interpreter repeats and before `liberafx_math_backend_benchmarks` ran. Other agents were building on the same machine during the run.

| Fixture | Particles | Hosts | Automatic mean (p95) ms | Interpreter mean (p95) ms | Interpreter / automatic |
|---|---:|---:|---:|---:|---:|
| CpuFountain | 1,000 | 1 | 0.025 (0.029) | 0.646 (1.015) | 26.1x |
| CpuFountain | 1,000 | 8 | 0.286 (0.404) | 6.556 (9.405) | 22.9x |
| CpuFountain | 1,000 | 32 | 1.150 (1.585) | 34.812 (41.930) | 30.3x |
| CpuFountain | 10,000 | 1 | 0.382 (0.465) | 10.457 (12.037) | 27.4x |
| CpuFountain | 10,000 | 8 | 3.256 (3.833) | 88.152 (100.976) | 27.1x |
| CpuFountain | 10,000 | 32 | 14.082 (16.111) | 289.317 (401.375) | 20.5x |
| CpuFountain-aot | 1,000 | 1 | 0.033 (0.049) | 0.849 (0.913) | 26.0x |
| CpuFountain-aot | 1,000 | 8 | 0.388 (0.399) | 6.162 (7.720) | 15.9x |
| CpuFountain-aot | 1,000 | 32 | 1.246 (1.576) | 30.710 (37.076) | 24.6x |
| CpuFountain-aot | 10,000 | 1 | 0.367 (0.473) | 7.244 (11.286) | 19.8x |
| CpuFountain-aot | 10,000 | 8 | 2.330 (3.737) | 69.711 (91.355) | 29.9x |
| CpuFountain-aot | 10,000 | 32 | 13.733 (16.624) | 272.008 (355.776) | 19.8x |
| CpuFountain-binary | 1,000 | 1 | 0.049 (0.049) | 0.898 (0.907) | 18.4x |
| CpuFountain-binary | 1,000 | 8 | 0.374 (0.397) | 5.945 (7.622) | 15.9x |
| CpuFountain-binary | 1,000 | 32 | 1.463 (1.584) | 30.772 (35.485) | 21.0x |
| CpuFountain-binary | 10,000 | 1 | 0.372 (0.461) | 8.837 (11.328) | 23.7x |
| CpuFountain-binary | 10,000 | 8 | 2.949 (3.797) | 68.084 (81.736) | 23.1x |
| CpuFountain-binary | 10,000 | 32 | 13.898 (17.311) | 287.726 (323.449) | 20.7x |
| CpuMatrix | 1,000 | 1 | 5.440 (6.048) | 5.586 (5.918) | 1.0x |
| CpuMatrix | 1,000 | 8 | 44.801 (70.696) | 42.779 (48.380) | 1.0x |
| CpuMatrix | 1,000 | 32 | 136.303 (175.982) | 160.504 (189.133) | 1.2x |
| CpuMatrix | 10,000 | 1 | 54.017 (57.574) | 54.085 (59.356) | 1.0x |
| CpuMatrix | 10,000 | 8 | 371.224 (451.647) | 342.310 (425.722) | 0.9x |
| CpuMatrix | 10,000 | 32 | 1490.255 (1791.085) | 1359.114 (1645.613), 1 run | 0.9x |

A single quiet run just before the full sweep gave CpuFountain-10000 / 1 host 0.278 ms automatic and CpuMatrix-10000 / 1 host 41.5 ms. The sweep numbers above therefore include machine load. **Before the stage 4 comparison, rerun the script on an idle machine and replace this table, then compare before and after under the same conditions.**

Math backend (`liberafx_math_backend_benchmarks`, defaults, median ns/op), from the same run:

Not measured in this run (the session was stopped before it). The last recorded numbers are in `Runtime/MATH-BACKEND-MEASUREMENTS.md`: VM about 6.5-7.5 ns per instruction against 2.65-4.4 ns direct, `invertMatrix` about 41-45 ns, `decomposeTransform` about 58-79 ns, and no consistent SIMD win. The script runs it with its defaults on the next run.

### What the baseline says

- **The batch plan is the fast path; the interpreter is 20-30x slower.**
  - CpuFountain-10000, 8 hosts: 3.3 ms automatic against 88 ms interpreted.
  - The VM rebuild must make the interpreter cheaper (compact records, typed dispatch) and widen what the batch accepts. Speeding up one path alone does not reach the goal.
- **The "AOT" and offline-optimised packages give no measurable gain in automatic mode.** The lifetime-colour fusion removes 5 instructions per stage. Under the batch plan this is within noise; in the interpreter it is roughly 10-25 %.
- **Matrix work costs about 140x the Fountain per particle and never takes the batch path.** CpuMatrix automatic equals the interpreter, about 5.4 µs per particle per frame against about 40 ns for the Fountain.
  - Every matrix node is lowered to rows plus custom nodes outside the batch whitelist.
  - Inverse and Decompose recompute per output row (4 + 1 and 4 calls).
  - This is the case where #144 should gain the most: one instruction per operation, batch-eligible.
- **Host scaling is close to linear,** for example CpuFountain-10000 at 1 → 32 hosts gives 0.38 → 14 ms. The VM change does not affect scheduling.
- **The interpreter is much slower than the 2026-11 numbers in `docs/particle-performance.md`** (12.8 ms then, 88 ms now, for 10,000 × 8). Part of this is load. The idle rerun above decides whether there is also a regression since November. Its outcome does not change the design.

### GPU

There is no GPU throughput harness:
- `Runtime/benchmarks` only covers the CPU.
- `gpuTimeNs` in the statistics ABI (`LbStatistics.h`) is never filled by an engine.
- Unreal has only `stat gpu` scopes ("LiberaFX GPU Simulate", "Render Graph").

Stage 6 below adds one: engine GPU timestamps around the simulate dispatch, with `GpuCurl100k` and a GPU twin of `CpuMatrix`, filling `gpuTimeNs`. Its baseline is taken on the pre-#144 GPU path, run from the same stage before its changes land, so the before/after pair uses one harness. Engine runs need the user's go-ahead (see `build-test-permission`).

## Today (what the code does)

### C# compiler (`Services/Compilation/VfxProgram*.cs`)

**LFXB layout**
- 16-byte header (`"LFXB"`, u16 version 1, instruction count, u16 instruction size 256).
- Then `count × 256`-byte records.
- Tail blocks: curve keys, extra routes, `LFEB` enum branches, `LFIO` Game I/O, `LFLE` logical events, `LFTY` value types.

**Records**
- A standard record holds:
  - the node GUID (16 B);
  - opcode, widths, type flags and source components;
  - two operand indices;
  - two inline defaults of 4 doubles each;
  - an enum id, a branch guard and curve offsets.
- A custom record (opcode 40/41/47) holds:
  - up to 4 inputs: source index, width, component and colour flag;
  - 4 × 4 double defaults;
  - up to 4 branch targets.
- Most of the 256 bytes is zero.

**Slots and operands**
- Every instruction owns one slot of 4 doubles. The slot index is the instruction index, which follows topological order.
- `WorkSizeBytes = count × 4 × 8 + routes + guards × 24` (`VfxProgram.cs:102`).
- There is no constant pool. Defaults are inline per instruction.

**Value types**
- `GraphValueType` is None, Float, Int32, Vector2..4, Color and Enum.
- Bool → Float; Location → Vector4.
- Matrix has no value type. `Width()` throws for Matrix.

### Matrix lowering (`Models/Graph/GraphMatrixLowering.cs`)

**Where it runs**
- `GraphPolymorphism.LowerWithOutputs` runs it before every compile: VM, Render Graph, GPU, parameter deltas and MCP.

**How a matrix is represented**
- A Matrix wire becomes four `FloatX4` row outputs, each with a hashed node id (`SHA256("LiberaFx.matrix:{node}:{key}")`).

**Per operation**
- **Multiply:** 16 Break + 4 Compose (columns) + 16 Dot + 4 Compose, which is about 40 instructions.
- **Transform Point:** Vector3ToVector4 + 4 Dot + Compose + Vector4ToVector3.
- **Inverse:** `MatrixRuntimeInverseRow0..3` + `InverseValid`, five custom nodes. Each one inverts the whole matrix again (`LbBuiltinMatrixNodes.cpp`).
- **Decompose:** four custom nodes, each decomposing again.

**Lowering at the matrix boundaries**
- `CpuEmitterMatrixLowering` and `SpawnInputMatrixLowering` break emitter, draw, owner and spawn-input matrices into four rows at the CPU particle and Spawnable boundaries.
- Game I/O matrix ports carry four runtime node ids (`LFIO` width 16, `rowCount` 4).

**Conventions**
- Column vectors: `p' = M·(p,1)`, and Multiply is `parent × local`.
- Storage is row-major, and the translation is in column 3 of rows 0-2 (`LbInterop.h:917`, `CameraFollowLowering.cs:87`).
- Rotation is in degrees: X roll, Y pitch, Z yaw. The order enum is TRS..SRT, and the rightmost acts first.

### C++ runtime

**Instruction records and the work area**
- Built-ins use the first 96 bytes of each 256-byte record; custom nodes use all 256.
- `Program::workBytes = nodeCount × 4 × 8 + stateBytes_` (`LbVfxProgram.cpp:940`). Defaults are 16 doubles per instruction.

**Dispatch** (`LbVfxInstanceEvaluation.cpp:142-662`)
- A linear `if/else` chain over opcodes.
- A loop over lanes for each instruction.
- `math::arithmetic` (SSE2/NEON) for width > 1.

**Built-in math and matrix nodes**
- They are opcode-40 custom descriptors resolved at load (`LbVfxProgram.cpp:169-199`).
- Singular inverse returns Ok, zeros and `InverseValid = 0`. `invertMatrix` uses a tolerance of 1e-12 and has an affine fast path.
- Decompose uses tolerances 1e-10 and 4e-10.

**Batch path** (`CpuParticles/LbCpuParticleBatch.cpp`)
- Eligible Update and Spawn stages decode into 12-byte `BatchInstruction`s, at most 64 nodes in blocks of 32 particles.
- SoA scratch is `values[(node×4+lane)×32+p]`.
- A whitelist of ops (`BatchOp`) is eligible: arithmetic, copy and broadcast, clamp, compose, sphere, attributes, setters and `LifetimeColor`.
- Anything else, including every matrix node, sends the whole stage to the interpreter.

**Particle storage**
- SoA `std::vector<double>` columns: position 3, velocity 3, colour 4, size 2, custom, age, life.
- `CpuParticleSnapshot` is 80 bytes of double.

**Matrices and time**
- Owner, Draw and emitter matrices are `std::array<double,16>`.
- Owner enters the graph as 16 parameter lanes (`LbNamedIoProperties.cpp:167-197`).
- Time is double everywhere.

**Custom node ABI**
- `CustomNodeInvocation` (`LbVfxRuntime.h:60`) and `LiberaCustomNodeInvocation` (`LbInteropCustomNodes.h:25`).
- `inputs` is 4 double lanes per input, with at most 4 inputs of width 1..4.
- One output of width 0..4. Int32 ports are rejected (`CustomNodeCompilation.cs:753`).

**Floating point and origin**
- No build sets `/fp` or `-ffp-contract`. UE compiles Core inside `LiberaRuntimeCore` with the engine's defaults.
- There is no world-origin code.

### GPU

**Types and registers**
- `GpuType` covers Float..Float4, Int, UInt and Bool. Quaternion (7) is rejected. There is no matrix type.
- Every register is one `uint4` in a global RW buffer, read as `Registers[particle × registerCount + index]`.
- Allocation is SSA with no reuse.
- The limit is 128 natively (`kLbGpuMaxRegisters`) and in Godot, but Unreal allocates `capacity × 256 × 16` bytes regardless of the kernel.

**Instructions and interpreter**
- Instructions are a fixed 64 bytes (`RegisterBytecode.cs:54-81`), with a float4 immediate.
- The interpreter (`GpuInterpreterCore.lsl`, `GpuParticle.lsl:268-366`) does the following per instruction:
  - loads 4 `uint4` instruction words;
  - loads up to 4 registers;
  - computes all 4 lanes for every op;
  - stores the result with `DeviceMemoryBarrier()`.

**Matrices on the GPU**
- Matrices reach the GPU only as rows:
  - `EmitterRows[4]`, `EmitterDeltaRow`, `DrawRow0-3` and `ViewRow0-3` uniforms;
  - six Owner-discontinuity rows in FieldMappings.
- `.lsl` bans `mul()`. The only matrix helper is `LIBERA_TRANSFORM(float4x4, v)`.
- The GLSL dialect maps only `float3x3` and `float4x4`; there is no `float3x4`.

**Particle record** (`LbGpuParticleLayout.h`, `Model.cs:242`)
- A fixed 80 bytes:
  - `positionAge`, `velocityLifetime`, `color` and `sizeRotation` (4 × float4);
  - seed, alive and two spare words.
- Custom0 is `sizeRotation.w`. Custom1 and Custom2 are float bits in `seedAlive.z/w`.
- Named attributes (slot 12 and up) go to a second `CustomData` uint buffer, packed by name with no alignment.

**Engine readers of the record**
- The UE billboard `.usf` reads Custom0-2 directly.
- Godot reads Alive at byte 68.

**Precision in the engines**
- UE handles large worlds only with `PreViewTranslation`, which is added after float world-space math.
- Draw rows are `EffectToHost.Inverse() × DrawTransform`, computed in double and cast to float.
- Godot simulates emitter-local.

### Exchange spaces

**World Field**
- CPU sources are double world-space points.
- The GPU pack (`LWF1`) is float world positions plus effect↔world rows.
- Field reads and writes convert through each system's Draw Matrix (#92).

**Point Sets**
- Columns are float in effect space; tables are double.
- Engine meshes are converted from host space with the coordinate basis.
- GPU Location is `(set×4+domain, index, u, v)` in a Float4, which is exact below 2^24.

### Debugger and Live

**Execution debugger** (`ExecutionDebugConnection.cs`)
- `LFD2` frames of 984 bytes, with up to 16 operands of 4 doubles each.
- A matrix appears as its four lowered rows. The rows have hashed node ids, so their names fall back to raw GUIDs.

**Live parameter delta**
- Edits are addressed per lane (node, input slot, component, double).
- A Matrix Compose edit sends four row ids and 16 doubles.

**Live Game Restart**
- `IsCurrentProgram` hard-codes header 16, instruction size 256 and version 1.

## Core guarantees the meaning

### Types and layouts

Every VM value is one of the types below. Sizes are in 4-byte words.

| Type | Words | Layout | Notes |
|---|---|---|---|
| Float | 1 | f32 | Bool is Float 0/1, as today. |
| Float2 / Float3 / Float4 | 2 / 3 / 4 | x y z w | Colour is Float4 linear RGBA with the colour flag, as today. Location is Float4. |
| Quaternion | 4 | x y z w | Same as Float4 (decided). Nodes that need a unit quaternion define what they do with other input, see below. |
| Int32 | 1 | i32 two's complement | **Stored as integer bits, not as float.** Today Int32 sits exactly in a double lane. Above 2^24 a float would round it, so it gets its own lane type. Enum values are Int32. |
| Matrix3x3 | 9 | row-major `m00 m01 m02 / m10 … / m20 …` | Linear part only. |
| Matrix3x4 | 12 | row-major 3 rows × 4 columns, translation in column 3 | Affine. The implied fourth row is `(0,0,0,1)`. |
| Matrix4x4 | 16 | row-major 4 × 4 | Projective. |

**Convention**
- Column vectors throughout. `TransformPoint(M, p) = M·(p,1)` and `TransformDirection(M, d) = M·(d,0)`.
- `Multiply(parent, local) = parent·local`.
- This is the same order and storage as today's rows. Game I/O, the C ABI and custom nodes all use this row-major order.

**Matrix types are not converted implicitly.** Matrix nodes are polymorphic over one matrix type: Multiply of 3x4 and 3x4 gives 3x4. To mix types, the author adds a conversion node:

| From → To | Rule |
|---|---|
| 3x4 → 4x4 | Append the row `(0,0,0,1)`. Always valid. |
| 3x3 → 3x4 | Translation is 0. Always valid. |
| 3x4 → 3x3 | Drop column 3. Always valid. |
| 4x4 → 3x4 | Drop row 3. Outputs `valid = 1` only when row 3 equals `(0,0,0,1)` exactly after the input is finite. Otherwise `valid = 0`, and the 3x4 output is still the first three rows, so a nearly affine matrix stays usable. |

**Which nodes produce which type**
- **3x4:** Owner Matrix, Draw, Emitter and Delta matrices, Transform (TRS), Extract TR, and Spawn and Group matrix inputs.
- **4x4:** the Render View projection and Compose Matrix 4x4.
- **Choice of output type:** Compose Matrix and Break Matrix get a type setting (3x3 / 3x4 / 4x4), with 3, 3 and 4 row inputs. The default is 3x4.
- **Camera:** the Game I/O Camera matrix becomes 3x4. Projection stays the separate Float4 port it is today.

### Operations and edge cases

These definitions are the contract for CPU and GPU. Every one has a CPU reference implementation in Core (`Runtime/Core/math`, float), and the GPU `.lsl` module computes the same formulas in the same order.

**Arithmetic (Add / Subtract / Multiply / Divide, Float1..4, Int32)**
- Results are per component, IEEE binary32, round to nearest. There is no flush-to-zero promise; denormals follow the platform.
- **Float × FloatN** and **FloatN × Float** are their own ops; there is no broadcast instruction. Today's `ScalarToVectorN` remains only where the graph asks for it.
- **Divide by zero:** whether it is an error stays as it is today. The batch tests compare the first error exactly (`CpuBatch-divide-zero`, `CpuBatch-error-order`).
- **Non-finite values** propagate as in IEEE. Float overflows to ±inf at about 3.4e38, much earlier than double. Positions stay far below that because of the origin rule.

**Multiply (3x3·3x3, 3x4·3x4, 4x4·4x4)**
- Each element is computed as `Σ_k a_ik b_kj` in fixed order k = 0..n-1, with no fused multiply-add.
- For 3x4 the implied row is used: `c_i3 = Σ_k a_ik b_k3 + a_i3`.

**Transform Point / Direction**
- 3x4: outputs `L·p + t` and `w = 1` (point) or `L·d` and `w = 0` (direction). The w port is kept, so graphs that read it still work.
- 4x4: outputs xyz of `M·(p,1)` and the computed w. There is **no** perspective divide, the same as today.
- Summation order is fixed: x, y, z, then w or translation.

**Inverse (one instruction, outputs Matrix and Valid)**
- 3x3: adjugate / determinant.
- 3x4: inverse of the linear part `L⁻¹` with `t' = −L⁻¹·t`.
- 4x4: Gauss-Jordan with partial pivoting in a fixed row order, or the cofactor form. Stage 1 picks one, and the GPU uses the same.
- **Singular:** when `|det(L)| ≤ ε_inv · ‖row0‖‖row1‖‖row2‖` (the Hadamard bound, so the test does not depend on scale), the output is the zero matrix with `valid = 0`. This keeps today's "zero on failure" port meaning.
  - ε_inv = 2⁻²⁰ for float. Today's 1e-12 is an absolute tolerance in double.
  - For 4x4 the same rule uses the 4×4 determinant and four rows.
- **Non-finite input:** zero matrix and `valid = 0`.

**Compose / Transform (TRS + order → 3x4)**
- Euler angles are in degrees (X roll, Y pitch, Z yaw) with today's rotation convention. The order enum stays TRS..SRT.
- Degrees become radians with one multiply by `π/180` as a float constant.

**Decompose (3x4, or 4x4 that passes the affine check; outputs position, rotation, scale, valid in one instruction)**
- Position is column 3.
- Scale is the column norms. The X scale is negative when `det(L) < 0` (reflection on X, as today).
- Rotation comes from the normalised columns. It uses the same Euler extraction as today, including the gimbal branch.
- **Failure:** `valid = 0` and every output is zero. It fails when:
  - any column norm is `≤ ε_dec · max norm`;
  - shear exceeds `|dot(ĉ_i, ĉ_j)| > ε_shear`;
  - the input is not finite;
  - the input is a 4x4 that is not affine.

  ε_dec and ε_shear are stated in float: 2⁻²⁰ and 2⁻¹⁰. Today they are 1e-10 and 4e-10 in double. Stage 1 checks them against the shipped samples.

**Quaternions (Float4 xyzw)**
- Multiply is `a ∘ b` (b applied first, as the port names say today). Conjugate is exact.
- Rotate Vector, To Euler, Slerp and Quaternion-to-matrix normalise their input first.
- A quaternion of length ≤ 2⁻⁶⁰, or one that is not finite, counts as identity `(0,0,0,1)`.
- Normalize on such an input outputs identity.
- Slerp takes the shorter arc and uses nlerp when `dot > 1 − 2⁻¹²`.

**Break / Axes**
- Break Matrix and Break Vector are not operations. Their outputs are sub-ranges of the source value, so the compiler resolves them to offsets and emits no instruction.
- Matrix Axes needs a column gather (stride 4), so it is one instruction.

### The float/double boundary (origin)

Inside an effect, every value is float and **relative to the instance origin `O`**. `O` is a double3. Core, not the engines, applies `O` exactly once at each crossing listed below. The arithmetic at a crossing is done in double, and the result is rounded once.

**Choosing `O`**
- `O` is the translation of the Owner world matrix when the instance starts.
- It stays fixed for the life of the instance (open question 2).
- Child Spawnables inherit their parent's `O`, so parent and child values need no conversion.

**Crossings**

| Crossing | Direction | Rule |
|---|---|---|
| **Owner Matrix** (`libera_game_io_set_owner_matrix`, frame inputs) | in | The host passes a double 3x4 world matrix. Core stores `L` as float and the translation as float `(t − O)`. |
| **Emitter, Draw and Delta matrices out** (draw descriptions, CPU particle snapshots, GPU uniforms) | out | Core outputs effect-relative float 3x4 plus `O` (double3) per instance. The C ABI exposes both, or a convenience double 3x4 = relative + `O`. |
| **Engine rendering** | out | Engines build camera-relative transforms in double: `(O − cameraOrigin) + relative`, then round to float once. In UE this means subtracting the LWC view origin in double before the cast, which replaces "float world position + `PreViewTranslation`". Godot and Unity do the same with their camera position. |
| **GPU simulation uniforms** | out | GPU particles simulate in the same effect-relative space. Emitter rows are the relative float 3x4. No world translation reaches the simulation kernel. |
| **World Field** | both | The Field layer has its own origin `F` (double3), set by the EffectWorld (proposal: the first effect's `O`, or the camera, rebased by the world between frames). Sources and samples cross with the offset `(O − F)`, computed in double per effect per frame and applied as a float translation. The `LWF1` effect↔world rows become effect↔field rows with that offset folded in. |
| **Point Sets** | in | Engine meshes, splines and external points arrive in host space with a double transform. Core converts them into effect-relative float with `(meshWorld − O)` in double. |
| **Game I/O properties** | both | Values pass unchanged as floats. A World Position kind subtracts or adds `O` (open question 3). |
| **Live Game** | — | It carries the same Game I/O values. The Owner Matrix is sent as double 3x4. |
| **Custom node callbacks** | — | Time fields stay double. Value inputs and outputs are float and effect-relative. |
| **Time** | — | Effect time is accumulated in double (`advance`). The VM receives `float(effectTime)`, `float(delta)` and Phase Time as float (open question 4). Per-particle Age and Life are float, accumulated as `age += float(delta)` in fixed order. |

**Result:** an effect running at `O = (1e6, 0, 1e6)` m produces exactly the same particle state as the same effect at `O = 0`. This is a test in stage 5.

### Determinism rules

**1. No contraction, no fast-math, in every Core translation unit.**
- Core gets a header `LbFloatPolicy.h`, included first by every math and VM source. It contains:
  - `#pragma float_control(precise, on)` and `#pragma fp_contract(off)` for MSVC;
  - `#pragma clang fp contract(off)` for clang;
  - `#pragma STDC FP_CONTRACT OFF` for others.

  The pragmas hold even when an engine compiles Core with its own flags (UE builds Core inside `LiberaRuntimeCore`).
- Build flags as a second line of defence:

  | Build | Flags |
  |---|---|
  | `Runtime/CMakeLists.txt` | MSVC `/fp:precise` and never `/fp:fast` or `/fp:contract`; clang and gcc `-ffp-contract=off -fno-fast-math` |
  | UE `LiberaRuntimeCore.Build.cs` | Check what UBT passes for MSVC and clang on each target platform. If any of them enables fast math, set the module override (`bUseFastMathOptimizations`-style switch or `AdditionalCompilerArguments`) and record it here. Stage 1 verifies this by disassembly or by the contraction test below. |
  | Godot (`Runtime/Integrations/Godot/CMakeLists.txt`) and the Unity native plugin (built from `Runtime/CMakeLists.txt`) | Inherit the Runtime flags |

**2. Fixed operation order.**
- Every formula above names its summation order.
- SIMD kernels vectorise **across particles** (one SoA column per component), never across the components of one value. Each particle sees the same scalar operations in the same order whether batched or not, so batch, interpreter and any SIMD width give identical bits.

**3. Only correctly rounded basic operations in the VM.**
- `+ − × ÷ sqrt` are allowed.
- `rcp`/`rsqrt` approximations are not allowed.
- Transcendental functions go through Core entry points (`math::sinf`, …), see open question 1.

**4. A contraction test (ctest).**
- It evaluates `a·b + c` for chosen values where the fused and unfused results differ, through the interpreter and the batch path, and requires the unfused bits.
- It runs in every engine's Core build as well: a UE automation test, a Godot smoke and a Unity verification each call it through the C ABI.

**5. The GPU is not bit-identical to the CPU.**
- GPU compilers contract and their transcendental functions differ.
- CPU/GPU comparison tests use stated tolerances: relative 2⁻¹⁶ for arithmetic chains, and absolute 1e-4 for positions after N frames, as the Actor Field test does today.
- HLSL `precise` is not used: it is too costly for the interpreter.

## Engines carry out the execution

**Unreal**
- Convert `FMatrix`/`FTransform` (double, row-vector) to and from the row-major column-vector 3x4 at the C ABI.
- Build camera-relative render transforms in double from `O`.
- Upload the GPU uniforms and the declared particle layout.
- Read particle attributes through layout offsets in `LiberaGpuBillboard.usf`, the topology draw and the fluid shaders.
- Set module FP flags as rule 1 above requires.

**Godot**
- Do the same with `Transform3D` (which is already 3x4).
- The renderer reads the layout table instead of byte 68.
- Keep the 128-byte push-constant budget (`Dialects.cs:218`); typed uniforms move to a uniform buffer if they no longer fit.

**Unity**
- Do the same with `Matrix4x4` → 3x4 at the C ABI.
- Allocate `ComputeBuffer`/`GraphicsBuffer` from the layout stride.
- Fix the stale `GeneratedShader` capability entry (`GpuBackendCapabilities.cs:20`).

**All engines**
- Engines never interpret the VM, layout or origin rules. They read sizes and offsets from Core (C ABI) and pass doubles at the boundary.

## Execution design (Core)

### Program format (LFXB, rebuilt, still version 1)

| Block | Content |
|---|---|
| Header | `"LFXB"`, version 1, instruction stream bytes, work words, constant words, value count, parameter-map count |
| `CODE` | Compact instruction stream, see below |
| `CNST` | Constant pool: f32 and i32 words, 16-byte aligned blocks. It replaces every inline default. |
| `VALS` | Value table: per value, its type, work offset (words) and producing node index |
| `NODE` | Node GUID table: authored ids, and the matrix nodes now keep their own ids |
| `SMAP` | Per instruction: node index and output index. Used for errors, the debugger and breakpoints. It is always present; it is small. |
| `PMAP` | Parameter map: (node GUID, port id hash) → constant offset and type. Live parameter delta writes through it. |
| Existing tail blocks | Curves, enum branches (`LFEB`), Game I/O (`LFIO`, now one runtime node per port and a type byte instead of width + 4 row ids), logical events (`LFLE`). `LFTY` is folded into `VALS`. |

**Instruction encoding.** Each instruction starts with a 32-bit word: `op` u16, `flags` u8, `operandCount` u8. Operands follow as u32:

- **Destination** is a work-word offset.
- **Sources** are a work-word offset, or a constant-pool offset when bit 31 is set.

A binary op is 16 bytes. A matrix multiply is still 16 bytes. Inverse or Decompose writes one result record (matrix + valid, or pos/rot/scale/valid), so a single destination suffices. Consumers address the sub-fields as offsets into the record, which is how multi-output ops work without extra instructions.

Custom calls carry:
- the type id index;
- an input count with one operand per input;
- the output offset;
- an optional state offset.

Signals, branches and phases keep their current semantics but use the same operand form. Versus today, a CpuFountain Update stage shrinks from `n × 256` bytes to about `n × 16`.

**Work offsets.**
- The compiler assigns each value a word offset. Alignment:
  - Float3, Float4, Quaternion and all matrices start on 4-word (16-byte) boundaries.
  - Float2 starts on 2 words; Float and Int32 on 1.
- Distribution builds reuse dead values' space (linear-scan liveness).
- Live and debug builds (`VfxCompileOptions.LiveTransfer`) keep one slot per value so every value can be inspected.

### Opcode × type specialisation

**One operation table**
- The operation table is `Assets/Vm/Operations.json`. Each entry gives:
  - the operation;
  - the operand types;
  - the result record layout;
  - CPU kernel and `.lsl` function names;
  - batch eligibility.
- From it, a generator (like `Tools/Write-LimitsHeader.py`) emits:
  - the C# opcode enum;
  - the C++ `enum class Op : uint16_t` and dispatch table;
  - the `.lsl` opcode constants.

**Opcodes are (operation, types) pairs:** `AddF3`, `MulF3F1`, `MulM34`, `InvM34`, `XformPointM34`, `DecomposeM34`, …. The compiler chooses one from the resolved port types.

**Interpreter**
- A dense `switch` on `op`, which compiles to a jump table. The `if/else` chain is gone.
- Each case is a call to a kernel templated on the type, so lane counts are compile-time constants: no loop over lanes at run time, and no width byte read per instruction.

**Batch (SoA)**
- The block scratch holds one column per value word: `scratch[word × B + p]`, with B = 32 (or 64 if measurements favour it) floats.
- Each op is a kernel over B particles that unrolls the type's words.
  - `AddF3` is three column loops.
  - `MulM34` is 36 multiply-add pairs per particle, written as separate multiply and add.
- The compiler auto-vectorises these loops across particles. Rule 2 keeps the bits equal to the interpreter.
- Every matrix and quaternion op in the table is batch-eligible, so `CpuMatrix` no longer falls back to the interpreter.
- Custom nodes with a batch entry point (below) are eligible too.
- Today's `BatchOp` whitelist and the 64-node limit go away. Eligibility comes from the table, and the block size is bounded by scratch bytes instead.

**Built-in matrix and math nodes**
- They become table ops.
- The `MatrixRuntime*` and Quaternion custom descriptors in `LbBuiltinMatrixNodes.cpp` and `LbBuiltinMathNodes.cpp` are removed, along with their node JSON (`MatrixRuntime*Row*`).
- `GraphMatrixLowering` is removed from the VM path.

**"AOT"**
- The C# peephole optimizer (`OptimizeCpuKernel`) works on typed instructions.
- `LifetimeColor` stays a fused op in the table.
- `CpuParticleBinaryOptimizer` reads the new format. No native code generation is added in this issue.

### Particle storage

**CPU particles**
- Float SoA columns per declared attribute, in effect-relative space.
- Age and life are float.
- `CpuParticleSnapshot` becomes `{ u64 id; f32 position[3]; f32 color[4]; f32 size[2]; }` (48 bytes, padded to 16) plus a per-host `O`.
- The bulk read API reports `O` once per call.

**GPU particles: declared layout instead of the fixed 80 bytes and Custom0-2**
- The compiler builds a **layout table** per system from every attribute that any stage, renderer, topology, Field or constraint reads or writes.
- Required attributes are always present: Position (Float3), Age (Float), Lifetime (Float), Seed (UInt) and Alive (UInt).
- Velocity, Color, Size, Rotation and named attributes are present only when used. Custom0-2 disappear, and named attributes (today a separate `CustomData` buffer) join the record.
- **Packing:**
  - Attributes are sorted by size, largest first: matrices, then Float4, Float3, Float2, Float.
  - They are placed first-fit into 16-byte rows, so a Float3 is paired with a Float.
  - A value never straddles a row.
  - The stride is rounded up to 16 bytes.
  - The order is deterministic (size, then attribute id), so the CPU, the C# compiler and the shaders agree.
- **Storage:**
  - One `RWByteAddressBuffer` (GLSL: `uint[]` SSBO).
  - Accessors are `LbParticleLoadFloat3(particle, offset)` and so on, with the offsets in the system's constant block.
  - The interpreter, sprite and model instance shaders, topology, metaball, Field gather and reduce, constraints and the UE billboard all read through these accessors. No shader names a byte offset.
  - This also covers the #140 GPU particle → Point Set source (`LbGpuPointSetSource.cpp`, the engines' Point Set install passes), which landed after this survey.
- **Package and limits:**
  - The layout is part of the `LGPK` packet: attribute id, type and offset.
  - `kLbGpuParticleStrideBytes` becomes a maximum in `Limits.json` (proposal 256 bytes). The memory estimate (`limits-and-costs.md`) uses the real stride.
- **Effect:** CpuFountain-like GPU systems drop to 48 or 64 bytes. Systems with many named attributes stop paying for a second buffer.

### GPU registers and `.lsl`

**Register file**
- Typed and counted in words: a Float3 takes 3 words and a 3x4 takes 12.
- The compiler allocates with liveness reuse, as on the CPU.
- Storage is word-major, `Registers[word × capacity + particle]`. Neighbouring threads then read neighbouring words (coalesced) instead of strides of `registerCount × 16` bytes.
- `kLbGpuMaxRegisters = 128` becomes a word budget with the same memory: 512 words = 2 KiB per particle.
- Unreal allocates from the kernel's actual word count instead of 256 registers.

**GPU instruction**
- 32 bytes (two `uint4`): op, flags, dst, a, b, c, d, aux.
- Immediates move to a constant buffer, the same constant pool as on the CPU.

**Interpreter**
- Dispatches on `op` and reads exactly the words the type needs.
- Matrix ops call `.lsl` functions.
- The per-instruction `DeviceMemoryBarrier()` is removed. Each thread only reads registers it wrote itself, so program order is enough. Removing the barrier is verified in stage 6.

**`.lsl` types**
- New portable structs in a shared module `Runtime/Shared/Shaders/Common/LbMatrix.lsl`:
  - `LbMatrix3x3 { float3 r0, r1, r2; }`
  - `LbMatrix3x4 { float4 r0, r1, r2; }`
  - `LbMatrix4x4 { float4 r0, r1, r2, r3; }`
- Each has functions (`LbMul`, `LbInverse`, `LbTransformPoint`, `LbDecompose`, …) that implement the formulas above in the stated order.
- Native `floatNxM` types and `mul()` are not used. HLSL and GLSL disagree on majorness, GLSL has no `float3x4` mapping (`Dialects.cs:117-121`), and the SDK already bans `mul()`. Row structs keep one layout everywhere.
- `LIBERA_TRANSFORM(float4x4, v)` stays for engine-provided view matrices only.

### Custom node ABI v2 (C++ and C)

```c
typedef enum LiberaValueType { LIBERA_FLOAT=1, LIBERA_FLOAT2, LIBERA_FLOAT3, LIBERA_FLOAT4,
    LIBERA_INT32, LIBERA_MATRIX3X3, LIBERA_MATRIX3X4, LIBERA_MATRIX4X4 } LiberaValueType; /* Quaternion = FLOAT4 */
typedef struct LiberaValueSlot { uint8_t type; uint8_t isColor; uint16_t words; uint32_t offset; } LiberaValueSlot;

typedef struct LiberaCustomNodeInvocation {
    uint32_t structSize;
    uint32_t inputCount, outputCount;          /* up to 16 / 8 */
    const LiberaValueSlot* inputSlots;         /* type, width in words, offset into inputs */
    const LiberaValueSlot* outputSlots;
    const float* inputs;                       /* packed by inputSlots[i].offset, 16-byte aligned */
    float* outputs;                            /* packed by outputSlots[i].offset */
    /* constants, state, context, double time fields, quality, Point Set counts, Signal outs: as today */
} LiberaCustomNodeInvocation;
```

**Descriptor**
- It declares `inputTypes[16]`, `outputTypes[8]` and colour flags. Today's `inputWidths[4]` and `outputWidth` go away.
- Int32 inputs are allowed.
- Matrices arrive as one value in row-major order, the same as Game I/O.

**Optional batch entry**
- `functionBatch(invocation, count, const float* const* inputColumns, float* const* outputColumns)` receives SoA columns (one pointer per word), so a worker-safe stateless custom node no longer blocks the batch path.
- Without it, the batch path calls `function` per particle, gathering and scattering through a small AoS buffer, still inside the block.

**Versioning**
- `abiVersion` stays the node's own version. The struct layout is identified by `structSize`.
- No v1 shim (prerelease).
- The UE, Godot and Unity sample custom nodes (`LiberaProjectNodes`) and the #139 custom-engine example are rewritten.

### Debugger and Inspector

**Debugger frames**
- They become variable-length. Each operand record has the value type, word count, source node GUID and up to 16 words.
- The pipe protocol keeps its name family with a new magic. Prerelease: the editor and runtime ship together.

**Display**
- `ExecutionDebugPaneViewModel` shows:
  - a matrix as a 3 or 4-row grid;
  - Int32 as an integer;
  - Float values with `G9` (float round-trip) instead of `G17`.
- Matrix nodes are real nodes now, so names resolve. The hashed lowered ids are gone.
- Inspector: Compose Matrix edits rows according to its type setting. The Inspector plugin contract is unchanged (JSON per parameter type).

### Live Game, Game I/O and packages

**Live parameter delta**
- An update is `(node GUID, port, type, words[])`, resolved through `PMAP`.
- A matrix edit is one update with 9, 12 or 16 words.

**Live Game Restart**
- `IsCurrentProgram` checks the new header.

**Game I/O**
- `PropertyValueType` gains Matrix3x4. Matrix (5) means 4x4.
- `libera_game_io_set_property` keeps `const double*` input: the host gives doubles and Core rounds once. Widths are now 1 to 16.
- `libera_game_io_set_owner_matrix(const double[12])` takes a 3x4.
- Engine Game I/O helpers convert native transforms to and from 3x4.

**Spawn and group boundaries**
- `SpawnInputMatrixLowering`, the four-row `CpuEmitterMatrixLowering` bindings and the `SpawnableGroupSchema` width 16 become typed single values.

**CPU payload**
- IO records carry a type instead of width 4 + row ids.
- The draw-row flag with 4 GUIDs becomes one GUID.

**Versions**
- `FormatVersions` stay 1. All samples are regenerated with `--write-authoring-samples`, which also fixes the ~40 drifted samples. All fixtures are regenerated too.

## Stages

Each stage keeps main green and lands as its own commits. Engine builds and runs need the user's go-ahead.

| Stage | Content | Tests |
|---|---|---|
| **0. Baseline and design** | This document, `Tools/Measure-VmBaseline.ps1`, the `CpuMatrix` fixtures | Baseline recorded above |
| **1. Core typed math and float policy** | `Runtime/Core/math` float kernels for every op in the table, scalar reference. `LbFloatPolicy.h`, CMake flags, the UE flag audit. `Assets/Vm/Operations.json` and its generator. | New ctest `liberafx_typed_math_tests`: edge cases (singular 3x3/3x4/4x4, near-singular scale invariance, non-finite, decompose failure and reflection, quaternion zero length and slerp near ±1, 4x4→3x4). Double-reference comparison within stated tolerance. The contraction test. |
| **2. Compiler** | `GraphValueType` gains Matrix3x3/3x4/4x4 (Quaternion stays Float4). Matrix port types in node JSON, conversion nodes, polymorphic matrix nodes. New LFXB (`CODE`/`CNST`/`VALS`/`NODE`/`SMAP`/`PMAP`), liveness allocation, opcode × type selection. `GraphMatrixLowering` is used only by the GPU path until stage 6. Live parameter delta via `PMAP`. | .NET: program shape tests, the type diagnostics VM test (#121 availability), `--cpu-particles`, `--int32`, `--game-io`, `--live-game-fixtures`, `--time-contract` |
| **3. Interpreter and custom ABI v2** | `Program::load` and the work layout, `switch` dispatch, matrix ops, removal of `LbBuiltinMatrixNodes` descriptors, custom ABI v2 (C++ and C), debugger capture | ctest: interop package, int32, execution debugger runtime, instance Game I/O, interop custom nodes (#139 tests), math backend benchmark |
| **4. Batch, float particle storage, snapshot** | SoA float columns, table-driven batch kernels incl. matrices, custom batch entry, `CpuParticleSnapshot` float, `CpuParticleBinaryOptimizer` | `liberafx_cpu_particle_batch_tests` (batch = interpreter bit for bit, all CI fixtures plus `CpuMatrix`). Benchmark against the baseline: CpuFountain automatic not slower, and `CpuMatrix` automatic must now take the batch path. |
| **5. Origin and the double boundary** | Instance origin `O`, Owner/Draw/Emitter 3x4, Game I/O 3x4 (+ World Position if decided), World Field origin `F`, Point Set conversion, C ABI, then engine glue (UE → Godot → Unity) for transforms and camera-relative rendering | ctest: far-origin equality (`O = 1e6` gives the same bits as `O = 0`); World Field exchange between two effects with different `O`; Point Set mesh at a far origin. Engines: draw placement at a far origin (UE LWC). |
| **6. GPU** | Typed word registers (word-major), the 32-byte GPU instruction, the `LbMatrix.lsl` module, matrix ops in the interpreter, declared particle layout replacing 80 bytes and Custom0-2, layout-driven readers in every shader and engine, GPU timing harness (baseline first on the old path) | CPU/GPU comparison: a new fixture set (`--vm-typed-parity`) runs the same graphs, including `CpuMatrix` and quaternion graphs, on the CPU VM and on the `.lsl` interpreter through the C++ shim, as the constraint and topology parity tests do, within the stated tolerances. `GpuContractParityTests` updated. Engine GPU suites on all three engines. |
| **7. Tools, samples, docs** | Debugger and Inspector UI, MCP descriptions, operator skill, sample regeneration (all, including the ~40 drifted), docs EN and JA, feature graph (`Tools/test-features.json`) | Full .NET suite, full ctest, full UE/Godot/Unity automation, `Measure-VmBaseline.ps1` rerun and compared with the baseline above |

## Progress

- 2026-12-12: stage 0. Baseline measured, design drafted, open questions above.
