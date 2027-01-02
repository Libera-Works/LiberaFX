# Shared contracts from one definition (#291)

Status: design, stage 0 (2026-12-18). Decisions in `.agents/skills/liberafx-design-decisions/references/runtime.md`,
"Shared contracts and one implementation".

## 1. Goal

Some contracts must be the same across languages and execution paths:

- the operator set;
- the GPU particle layout;
- the packet and uniform layout;
- limits and numeric rules.

Today most of them are kept equal by hand and checked by literal-value tests. This note:

1. lists where each contract lives now;
2. proposes one definition per contract, with generated declarations, and CI cross-checks for the parts that stay
   hand-written;
3. removes the value computations that C# repeats (user decision 2, 2026-12-17);
4. fixes the boundary between the GPU side and `EffectWorld`;
5. proposes the converter names (user decision 1) with the impact of each option.

User decisions (2026-12-17, issue #291):

1. The CPU and GPU conversion layers follow one naming rule. They are converters (parsing, pre-folding, lowering),
   not compilers in the strict sense; the name follows the existing term "converter" (for example `Converter/Cpu`,
   `Converter/Gpu`). The final name is chosen after the impact list (§6).
2. C# never re-implements a value computation. When C# needs a value the runtime computes (constant folding, preview,
   validation, twin tests), it calls the native Core over the C ABI. C# keeps only code emission (HLSL and other
   targets).
3. Operators are defined in one place. The native implementation's tables, the C ABI declarations and the GPU lowering
   table are generated from it.

## 2. Inventory: where the contracts live today

### 2.1 Existing single sources (keep and extend)

| Definition | Generator | Outputs | Check |
|---|---|---|---|
| `Editor/Assets/Vm/Operations.json` (the catalogue: operations with their types and their numbers on the CPU, the GPU and in pictures) | `Tools/Write-VmOperations.py` | `Core/include/liberafx/engine/Vm/LbVmOperations.generated.h`, `Converter/Cpu/VmOperations.generated.cs` and those of §3.1 | ctest `liberafx_vm_operations_generated` (`--check`) |
| `Editor/Assets/Limits/Limits.json` (limits and the counters they drive) | `Tools/Write-LimitsHeader.py` | `Core/include/liberafx/engine/Host/LbLimits.generated.h`; the editor and MCP read the JSON | `--check` in CI |
| `Editor/Assets/Package/Blocks.json` (the records of the binary blocks in a package, [effect-ir.md](effect-ir.md) 4.3) | `Tools/Write-PackageBlocks.py` | `Core/include/liberafx/engine/Package/LbPackageBlocks.generated.h`, `Converter/Gpu/PackageBlocks.generated.cs` | ctest `liberafx_package_blocks_generated` (`--check`) |
| `Core/Shared/PostProcess/Modules.json` (what an effect can ask for on the screen) | `Tools/Write-PostProcessModules.py` | `Core/include/liberafx/engine/Renderer/LbPostProcessModules.generated.h`; the editor and the converter read the JSON | `--check` in CI |
| `Core/Shared/Shaders/**/*.shader.json` + `.lsl` (Shader SDK modules) | `Converter/Cli` `shaders` command (`LiberaFx.Shaders.Backends`) | Unity `.compute`, Unreal `.usf`, Godot `Shaders/*.cpp` | `shaders --verify` |

`Operations.json` already does what decision 3 asks for **on the CPU side**: the C++ opcode enum and the C# opcode table
both come from it. The `.lsl` table was planned for #144 stage 6 and was never built.

### 2.2 Operators: hand-synchronised copies

| Copy | What it holds | Kept equal by |
|---|---|---|
| `Converter/Gpu/RegisterBytecode.cs` `enum GpuInstructionOpcode` (63 opcodes, 0..77) | the **packet contract**: the numbers in LGPK instructions | nothing but review (until stage 1a) |
| `Core/Shared/Shaders/` interpreters: `GpuShared/GpuInterpreterCore.lsl` (`op == 19u` … `op >= 70u && op <= 76u`), `GpuParticle.lsl` (18, 52–59, 69), `GpuRenderGraph/GpuRenderGraphEval.lsl`, `GpuTopologyCustom.lsl`, `GpuTopologyRender.lsl` (1, 2, 18) | the same numbers as literals | engine GPU suites and `GpuMathParityTests` (math only) |
| `Converter/Gpu/GpuOperators.generated.cs` `enum GpuOp` (0..76; hand-written in `Model.cs` until #318) | authoring node kinds of the GPU graph. Where a node becomes one instruction the number is the same; Spring, Arrive, Scalability, Collide Shape, Transform Point / Direction, Emitter shapes, F-Curve and Reroute are lowered or replaced before packets | converter-internal; never read by a runtime |
| `Converter/Gpu.Nodes/operators.json` (until #318 C# in `GpuOperationRegistry.cs`) | per-node input ports, defaults, type policy, display and DSL names | `Write-VmOperations.py --check` against `Operations.json` |
| `Editor/Assets/Vm/Operations.json` | CPU typed opcodes for the same operations under other names (`AddF3`, `FastFunction` …) | nothing links a GPU instruction to its CPU operation |

There is no table saying "GPU `Add` (3) is CPU `Add*`". The CPU and GPU sides each have their own number space, which is
fine. What is missing is one record per **operation** that both number spaces hang from.

### 2.3 Values computed twice (C# and native)

C# copies of runtime maths, all in the GPU converter project, as found on 2026-12-17. Production converter code did not
call them; only tests and a few constants did. **Stage 1c removed every row below except the SDF bake** (§4), and stage 3 that one.

| C# | Native twin | Used by |
|---|---|---|
| `GpuMath.cs` (guarded abs/floor/mod/pow/exp/log, Fast dispatch) | `LiberaMath.lsl` / GPU interpreter rules | `LiberaFx.Converter.Gpu.Tests` (Constraint, Goal, MathNoise), `Tests/MorphColorTests.cs` |
| `GpuShaderMath.cs` (statement-for-statement twin of `LiberaMath.lsl`, `F*` = Core `LbFastMath`) | `Core/Source/Math/LbFastMath.cpp`, `LiberaMath.lsl` | `FastMathTwinTests.cs` (digests), `MathNoiseTests.cs`, `GpuMath.cs` |
| `GpuDecompose.cs` (matrix decompose, Euler ↔ quaternion) | `Core/Source/Math/LbTypedRotation.cpp` | `MathNoiseTests.cs`, `MatrixTests.cs` |
| `GpuNoise.cs` (gradient / fractal noise) | `Core/Source/Math/LbNoiseNodes.*`, noise `.lsl` | `MathNoiseTests.cs`, `Tests/NoiseNodeTests.cs` |
| `GpuRandom.cs` (sample streams, particle seed) | Core shared random (`docs/design/shared-random.md`), `Random.lsl` | stream **constants** in `GpuEmitterShapeLowering.cs` and `Editor/Services/Gpu/GpuRenderGraph.cs` (keep); value functions in `GpuRandomTests.cs`, `Tests/ParticleRandomTests.cs`, `Tests/GpuModuleTests.cs` |
| `Editor/Models/Graph/FCurve.cs` `Evaluate` (key interpolation in double) | Core's curve evaluation (`LbVfxInstanceEvaluation.cpp`, exact-keys mode) | `FCurveLut.Bake` (the LUT is baked from the C# evaluation), curve previews |
| `Converter/Cpu/WorldFieldTable.Sdf.cs`, `Editor/Services/Bake/SdfBaker.cs` | `Core/Source/Fields/LbWorldFieldSdf.cpp` | **done (2027-01-01):** it was a second copy of the runtime's formula. The bake now asks Core (`libera_sdf_shapes_distance`), a slice of the grid at a time |

Editor UI maths (colour wheel, timeline, viewport, preview motion pad) is not a runtime value and stays in C#.

### 2.4 GPU particle and packet layout: hand-synchronised copies

| Copy | Holds |
|---|---|
| `Core/include/liberafx/engine/Gpu/LbGpuParticleLayout.h` | stride 80, uniform 48 B, packet header 64 B, instruction 32 B, register and flow limits, FieldMappings rows (16, 22, 27, 35, 40), attribute types, uniform names and offsets |
| `Core/include/liberafx/Gpu.h` | the C view of the same constants (`LiberaGpuParticleLayout`) |
| `Converter/Gpu/Model.cs` (`Stride = 80`), `CompiledGpuProgram.cs` (`ParticleStride = 80`), `Editor/Services/Preview/GpuBatchReport.cs` (`* 80`) | stride |
| `Plugins/Unity/Runtime/**/*.cs` | 35 literal `80`s (ComputeBuffer strides, byte counts) |
| 12 `.lsl` particle structs (until stage 1b; now one generated struct): `LiberaParticle` (GpuInterpreterCore) and `LiberaConstraintParticle`, `LiberaGatherParticle`, `LiberaFieldParticle`, `LiberaMetaballParticle`, `LiberaModelParticle`, `LiberaBlendParticle`, `LiberaSortParticle`, `LiberaPointSetParticle`, `LiberaReceiptParticle`, `LiberaSpriteParticle`, `LiberaTopologyParticle` | the five `float4/uint4` rows (`positionAge`, `velocityLifetime`, `color`, `sizeRotation`, `seedAlive`) |
| `GpuParticle.lsl` `LiberaGpuDiscontinuityRow() { return 16u; }`, `LiberaGpuEmitterDeltaRow() { return 22u; }`, `slot < 12u` | FieldMappings rows, built-in attribute count |
| C++ structs `LbGpuPointSetSource.h`, `Renderer.h`, `LbCpuSpriteGpu.h` (`seedAlive[4]`, word comments) | the particle words |
| `Core/tests/Gpu/GpuContractParityTests.cpp` | the same numbers again, as literals |

Godot and Unreal glue include `LbGpuParticleLayout.h` and so follow it; Unity's C# and every shader do not.

## 3. The definitions

### 3.1 Operators: extend `Editor/Assets/Vm/Operations.json`

One file stays the operator definition; there is no second operator file. Since 2026-12-31 (P2 of [foundation-2.md](foundation-2.md)) it is
one catalogue: an operation stands there once, with its real types and with its number on each target.

```jsonc
"types": [ { "id": "Float3", "words": 3, "cpu": {...}, "gpu": 5 } ],  // the types of all targets
"families": { "Floats": ["Float", "Float2", ...] },
"operations": [
  { "id": "Sin", "inputs": "value: Floats", "result": "Floats", "flags": ["laneByLane"],
    "cpu": { "group": "Function", "forms": ["55 Sin: Float -> Float"] },  // one number per combination of types
    "gpu": { "number": 7 },           // the number in a packet; it is the contract
    "picture": { "number": 7 } },     // the step in a picture's program
  { "id": "WriteAttribute", "inputs": "value: Values", "flags": ["hasEffect", "noValue"], "gpu": { "number": 18, "operator": false } }    // no "cpu": the CPU has no such instruction
]
```

- A target that has no entry does not have the operation. The difference tests (§5) run the same vectors on the CPU and on the GPU where an operation has both.
- The authoring side of an operator (ports, defaults, type policy) is in the built-in pack's `operators.json` (#318, §8.2). It is
  converter data, not a runtime contract: no runtime reads it. `gpuWithoutInstruction` holds the numbers of the
  operators that are replaced before packets, so no instruction can take them, and `"operator": false` marks the two
  instructions that are no operator (`WriteAttribute`, `CurveLut`). Neither is part of the table hash.
- A number is never reused or changed (§8.6); the packet format stays version 1.

Generated by the one generator, `Tools/Write-VmOperations.py`:

| Output | Content |
|---|---|
| `LbVmOperations.generated.h`, `VmOperations.generated.cs` (existing) | unchanged |
| `Core/include/liberafx/engine/Gpu/LbGpuInstructions.generated.h` (stage 1a) | `enum class LbGpuInstruction`, `kLbGpuInstructionLimit`, `kLbGpuInstructions` (op, id, CPU link) |
| `Converter/Gpu/GpuInstructionOpcode.generated.cs` (stage 1a) | `enum GpuInstructionOpcode`; replaces the hand-written enum, with the same 63 numbers |
| `Converter/Ir/IrOperations.generated.cs` | `IrOp`, `IrType`, and what each operation reads and gives (`IrCatalogue`) |
| `Core/Shared/Shaders/GpuShared/GpuOperations.generated.lsl` | the names `LIBERA_OP_…` of the GPU interpreters |
| `Core/Shared/Shaders/Procedural/PixelOperations.generated.lsl`, `Converter/Cpu/PixelOperations.generated.cs`, `Core/include/liberafx/engine/Procedural/LbPixelOperations.generated.h` | the steps of a picture: the names `LIBERA_STEP_…`, `PixelStepKind`, `PixelOperation` |
| C ABI (stage 1c) | `libera_vm_operation_info` / `libera_vm_evaluate` (§4). Their declarations are hand-written once; the table they serve is generated |

Checks (stage 1a):

- `--check` (ctest `liberafx_vm_operations_generated`) fails when an output is stale.
- It scans the interpreter shaders and fails when
  - one compares the operation with a number and not with a name, or with a name that the catalogue does not have;
  - a range (`op >= LIBERA_OP_A && op <= LIBERA_OP_B`) covers a number that belongs to no operation;
  - no interpreter handles an operation that comes in packets.
- `WorldField.lsl` numbers its own shapes and outputs and is not part of this.
- `GpuContractParityTests` checks that the C++ table is in opcode order and that every `cpu` link names an entry of
  `kLbVmOperations`.

### 3.2 GPU particle and packet layout: `Editor/Assets/Gpu/Layout.json`

Built differently from this sketch: see [particle-layout.md](particle-layout.md) §5. The file holds the particle record only.

```jsonc
{
  "particle": {
    "rows": [
      { "name": "positionAge",      "type": "float4" },
      { "name": "velocityLifetime", "type": "float4" },
      { "name": "color",            "type": "float4" },
      { "name": "sizeRotation",     "type": "float4" },
      { "name": "seedAlive",        "type": "uint4"  }
    ],
    "builtinAttributes": [ { "slot": 0, "name": "Position", "row": "positionAge", "lanes": "xyz" }, ... ]  // 12 slots
  },
  "constants": { "uniformBufferBytes": 48, "packetHeaderBytes": 64, "instructionBytes": 32, "kernelThreadsX": 64, ... },
  "fieldMappings": { "rowsPerSlot": 4, "slots": 4, "discontinuityRows": 6, "emitterDeltaRows": 5 },
  "uniforms": [ { "name": "...", "offset": 0 }, ... ]
}
```

Generated:

| Output | Replaces |
|---|---|
| `Core/include/liberafx/engine/Gpu/LbGpuLayout.generated.h` (included by `LbGpuParticleLayout.h`) | the hand-written constants; the derived ones (`kLbGpuDiscontinuityRow` …) are computed by the generator, not by hand |
| `Core/Shared/Shaders/GpuShared/GpuLayout.generated.lsl` | one `struct LiberaParticle` and the row functions; the 11 per-kernel copies use it (a kernel that names its struct differently gets a `typedef`-style alias in the dialects, or is renamed) |
| `Gpu/<converter>/GpuLayout.generated.cs` | `Model.cs` `Stride`, `CompiledGpuProgram.ParticleStride` default, `GpuBatchReport` |
| `Plugins/Unity/Runtime/Gpu/LiberaGpuLayout.generated.cs` | the 35 literal `80`s and the row offsets in Unity C# |
| `Gpu.h` (C ABI) | stays hand-written; its values come from the generated header, and a ctest compares the C view with the JSON |

Not generated, cross-checked instead: the C++ structs that mirror particle words for CPU-side upload
(`LbGpuPointSetSource.h`, `Renderer.h`) get `static_assert`s against the generated offsets.
`GpuContractParityTests.cpp` reads the JSON (path from CMake) instead of repeating literals.

### 3.3 Format of every definition

- JSON with comments (`.json`, read by the existing loaders), under `Editor/Assets/<Area>/`. One file per contract area.
- Generators are Python 3 in `Tools/Write-*.py`, standard library only, deterministic output, `--check` mode.
- Generated files carry `Generated from … by …. DO NOT EDIT.` and are committed (engines and the Unreal plugin build
  without Python).

## 4. C# calls the native Core (decision 2)

The C ABI as built (stage 1c, `Math.h`, `Core/Source/Interop/LbInteropMath.cpp`):

```c
/* The generated VM table: its size and one row (types, offsets, batch). */
uint32_t     libera_vm_operation_count(void);
LiberaResult libera_vm_operation_info(uint16_t op, LiberaVmOperationInfo* info);
/* One VM table operation over `lanes` lanes, inputs packed per lane; evaluateReference's bits.
   LIBERA_ARITHMETIC_OVERFLOW (and the lane) for an Int32 error. */
LiberaResult libera_vm_evaluate(uint16_t op, const float* inputs, uint32_t inputWords, float* result,
                                uint32_t resultWords, uint32_t lanes, uint32_t* failedLane);
/* The authored F-Curve (weighted tangents included) at `count` times: what the editor previews and bakes from. */
LiberaResult libera_curve_sample(const LiberaCurveKey* keys, uint32_t keyCount, const double* times,
                                 double* values, uint32_t count);
/* The keys with weighted cubic segments split into unweighted ones, as packages hold them. */
LiberaResult libera_curve_expand_weighted(const LiberaCurveKey* keys, uint32_t keyCount, LiberaCurveKey* expanded,
                                          uint32_t* sourceKeys, uint32_t capacity, uint32_t* expandedCount);
/* One operand-only operation of the GPU interpreter, computed by its shader source compiled into Core (tools only). */
LiberaResult libera_gpu_pure_operation(const uint32_t instruction[8], const uint32_t operands[16],
                                       const uint32_t* constants, uint32_t constantWords, uint32_t result[4]);
/* A stateless built-in node of Core's own table, called once as the VM calls it. */
LiberaResult libera_builtin_node_evaluate(const uint8_t typeId[16], const float* inputs, uint32_t inputWords,
                                          float* outputs, uint32_t outputWords);
/* The shared random rule. */
uint32_t libera_random_word(uint32_t seed, uint32_t sampleIndex, uint32_t stream);
double   libera_random_unit(uint32_t seed, uint32_t sampleIndex, uint32_t stream);
```

- **The editor and the command-line converter both ship `liberafx_native` beside the program and load it** (user
  2026-12-18). Both convert through the same Core, so a package converted by either has the same bits. The build rule
  is shared: `Tools/Packaging/Native/LiberaFxNative.targets` (imported by `LiberaFx.csproj` and
  `Converter/Cli/LiberaFx.Converter.csproj`) runs CMake's incremental build through `BuildNativeLibrary.cmake`, which
  locks the build directory so a solution build never builds it twice at once, and copies the library to the output
  and publish folders. Without CMake and without an earlier library the build stops and says what to install;
  `-p:SkipNativeRuntimeBuild=true` builds without the library (#648). The release workflow copies the same library into `Editor` and `Converter`.
- C# reaches Core through `Editor/Services/Native/CoreLibrary.cs` (it finds the library as the preview does:
  `LIBERAFX_PREVIEW_NATIVE_LIBRARY`, beside the program, or `Core/build-native` in a checkout).
- `FCurve.Evaluate` and the table bake (`FCurveLut.Bake`) call `libera_curve_sample` (`Editor/Models/Graph/CoreCurve.cs`);
  the C# evaluator is gone. `Tests/CurveLutTests.cs` holds the digest of 400 random curves' samples and tables as the
  C# evaluator gave them, so the move kept every bit. `FCurve.ExpandWeightedCurves` (splitting weighted segments
  for the package: the CPU program, the GPU render graph, live parameter changes) calls `libera_curve_expand_weighted`;
  a second digest there (400 random curves, weights out of range and slopes up to 1e4 included) shows the same bits
  as the C# expansion gave. `LbInteropMath.cpp` now includes `LbFloatPolicy.h` first, so both stay bit-exact under
  any compiler.
- Constant folding in the #270 converter IR (pass 4) uses `libera_vm_evaluate`, and `libera_builtin_node_evaluate` for a call that the catalogue lists under `ahead` (#648), in the editor and in the CLI alike.
- The GPU interpreter's operand-only operations (`LiberaGpuPureOperation` in `GpuInterpreterCore.lsl`, with
  `GpuSupport.lsl`, `LiberaMath.lsl` and `Random.lsl`) are compiled **from the shader source** into `liberafx_native`
  and exposed as `libera_gpu_pure_operation` (`Core/Source/Gpu/`: `GpuReference.cmake` turns the shader text into C++
  at configure time, `LbLslCpp.h` is the small shader-language layer). So the GPU's expected values have one source,
  the shader itself: the gpu-core tests (`Converter/Gpu.Tests/CoreGpu.cs`) and the engine reference cases
  (`math.reference.json`, `noise.reference.json`, written by `--export`) read it there. A GPU may still round differently
  (fused multiply-add, approximate `rsqrt`), so the engines compare with the tolerance the cases state.
  `liberafx_gpu_reference_tests` checks it against Core's CPU functions (fast maths bit for bit, noise against the CPU
  noise nodes). The exported reference values moved by at most 1e-5 (the Decompose test matrices now come from
  Core's Compose Transform); the noise cases are identical.
- The C# twins `GpuMath`, `GpuShaderMath`, `GpuDecompose`, `GpuNoise` and the value functions of `GpuRandom` are
  deleted (stage 1c). `GpuRandom` keeps the reserved samples and streams the compiler writes into programs.

## 5. CPU / GPU difference tests over the whole operator set

- The generator writes `Core/tests/fixtures/operator-vectors.bin` metadata: for each operation linked in
  `Operations.json`, its types and a vector set (zero, ±0, ±1, ±min normal, subnormals, ±max, ±inf, NaN, near-π
  multiples, integer overflow edges, a splitmix64 sample).
- ctest runs each vector through `evaluateReference` (CPU) and the `.lsl` interpreter through the C++ shim (the
  `GpuMathParityTests` approach, extended from math functions to opcodes), within the stated tolerances
  (bit-equal for Fast math and integer ops).
- Engine GPU suites run the same vectors once per engine (one packet that evaluates the table) to catch device
  behaviour (division, subnormals).
- Replaces the digest-only `FastMathTwinTests`.

**As built (2027-01-01), the first part:** `--operation-differences` (`Tests/OperationDifferenceTests.cs`) needs no list of its own. It takes every node that is one operation of the GPU
(`GpuOperationRegistry.RenderNodes`, 66 nodes) and compares an effect that plays with the shader's text in `liberafx_native`, over 100,355 vectors: signed zeros, the ends of a float, subnormal numbers, angles and drawn numbers.
48 nodes have the same bits. The others have the differences below; any other one is red. Nothing was changed on either side for it.

| Nodes | Difference | Size | Cause |
| --- | --- | --- | --- |
| + − × ÷, with vectors | the result is larger than a float | CPU 0 with a message, GPU ∞ | the GPU's four operations have no check; Mad, Length and the others do. The [page for users](../site/scalar-math-nodes.md) promises 0 on both |
| ÷ | the quotient is one step beside a whole number | 1 step: 1 / 0.001 is 999.99994 on the CPU, 1000 on the GPU | the GPU takes the whole number when that times b is a, for cards that divide inexactly (#562) |
| Sin, Cos, exact, up to 65,536 | last digits | at most 4e-7 | the CPU calculates in double, the GPU in float |
| Sin, Cos, exact, beyond 65,536 | grows with the angle | 8e-5 at 1e6, 1.3e-3 at 8e6, anything from 1e10 on | the GPU wraps such angles in float, so that every card gives the same |
| Pow, exact | last digits; the largest float to the power 1 | relative 1.2e-5; GPU 0 | the exponent is rounded in float, and then lies above the largest one |
| Exp, Log, exact | last digit | 1 step | as Sin |
| ATan2, exact | last digits | 6e-7 | the GPU has only the fast one ([told to users](../site/scalar-math-nodes.md#precision)) |

The fast formulas, which a project uses unless it says otherwise, have the same bits. Not in it: real graphics cards, operations that a node makes several of, whole numbers, and noise, Ease, random numbers and Decompose Transform,
which have tests of their own.

## 6. Naming (decision 1): options and impact

### 6.1 What exists

| Thing | Today | Role |
|---|---|---|
| GPU converter | `Gpu/LiberaGpu.Core/` (assembly and namespace `LiberaGpu.Core`, 43 `.cs`) | graph → GPU program, packets, HLSL lowering |
| CPU converter | `Services/Compilation/` (75 files, namespace `LiberaFx.Services.Compilation`) inside the editor assembly `LiberaFx.csproj` | graph → `.lfxp` bytecode, package |
| CLI | `Converter/Cli/LiberaFx.Converter.csproj` (links 197 editor files one by one; references `LiberaGpu.Core`) | the user-facing converter: projects → packages, `shaders` |
| Unreal export | `Converter/UnrealExport/` | GPU bundles for Unreal |

The word "converter" is already the CLI's name in docs and release notes ("editor, converter and SDKs"). The new
names must not make the CLI ambiguous.

### 6.2 Impact counts (2026-12-18, `batch/10`)

| Rename | Files touched | Notes |
|---|---|---|
| namespace / assembly `LiberaGpu.Core` | 182 `.cs` (59 in `Gpu/`), 4 csproj references, `LiberaFx.slnx` | mechanical |
| path `Gpu/LiberaGpu.Core/` in comments | 4 `.lsl`/`.shader.json` → 42 generated engine shaders (Unity `.compute`, Unreal `.usf`, Godot `.cpp`) | regenerate with `shaders`; **engine shader text changes, so one engine run per engine** |
| docs and skills | 19 `.md`, 2 skills, `Tools/test-features.json`, `Tools/test-impact.json`, Godot `RunGpuCanonical.py`, `smokes.json`, Unity `verifications.json` | test-feature ownership must follow or `--check` fails |
| namespace `LiberaFx.Services.Compilation` | 421 files (75 own, about 200 tests, the rest in Views, ViewModels, Models and Tools) | mechanical; only if the CPU side is renamed too |
| moving `Services/Compilation` into its own assembly | depends on `Models.Graph`, `Services.Gpu`, `Services.Assets`, `Services.Sprite` … | a dependency split, not a rename: large |
| CI workflows | none name the projects directly (they build the solution and run `Select-Tests`) | |

### 6.3 Options

**A. `Converter/Gpu` + `Converter/Cpu` folders, names `LiberaFx.Converter.Gpu` / `LiberaFx.Converter.Cpu`
(recommended, staged).**

- GPU: `Gpu/LiberaGpu.Core/` → `Converter/Gpu/` (assembly and namespace `LiberaFx.Converter.Gpu`). Its tests go to
  `Converter/Gpu.Tests/`. The Unreal export stays in `Converter/UnrealExport/` (an exporter, not a converter) or
  moves to `Converter/Gpu.UnrealExport/` with it.
- CPU: `Services/Compilation/` → `Converter/Cpu/`, namespace `LiberaFx.Converter.Cpu`. It **stays compiled into the
  editor assembly** for now: a folder and namespace move, no dependency split. The #270 converter IR goes there.
- CLI: stays `Converter/Cli/` (`LiberaFx.Converter`). The two layers read as parts of the converter, which is what
  they are: the CLI is the converter run without the editor.
- Cost: about 600 files, all mechanical, in two commits (GPU, then CPU). Engine shaders are regenerated once, so one
  engine run per engine.
- Later, only if needed: split `Converter/Cpu` into its own assembly.

**B. GPU only, CPU later with #270.**

- `Gpu/LiberaGpu.Core/` → `Converter/Gpu/` (`LiberaFx.Converter.Gpu`) now.
- `Services/Compilation/` moves when #270's converter IR lands.
- Cost: about 280 files now. For a while the two sides do not match, which is the confusion the decision wants gone.

**C. Keep the folders, rename the assembly only.**

- `LiberaGpu.Core` → `LiberaGpu.Converter`; `Services/Compilation` unchanged.
- Cost: lowest (182 files). It does not give one naming rule across CPU and GPU, so it does not meet decision 1.

**Decided (user, 2026-12-18): A.** The rename is done in one go at the end of batch 10, after the batch's other branches
land, then the full batch run. It stays in commits separate from any functional change.

**Done (2026-12-18):** `Gpu/LiberaGpu.Core/` is `Converter/Gpu/` (`LiberaFx.Converter.Gpu`), its tests
`Converter/Gpu.Tests/`; `Services/Compilation/` is `Converter/Cpu/` (`LiberaFx.Converter.Cpu`, still compiled into the editor
assembly). The CLI stays `Converter/Cli/`. `Converter/UnrealExport/` is gone since 2027-01-01 (foundation-2.md, section 2.10). The tables above
keep the names they were written with.

## 7. GPU side and `EffectWorld`: who owns what

Facts (2026-12-18):

- `EffectWorld` (`LbEffectWorld.cpp`, 841 lines) has no GPU code at all.
- GPU particles run in each engine's GPU runtime:
  - Unreal `LiberaGpuRuntime`;
  - Unity `Runtime/Gpu`;
  - Godot `src/Gpu`.
- Each engine runtime gets its work from Core's engine-neutral GPU layer (`liberafx/engine/Gpu/*`, `LbGpuPayload*.cpp`,
  `LbGpuBatch.cpp`).
- The CI failure quoted in the issue (`Shared Core frame allocated after preparation.`) was a CPU pool-host
  allocation. It was fixed in `eaa2c0aac` (#270), so it was not a GPU lifetime question.

| Responsibility | Owner | Notes |
|---|---|---|
| Parse and validate GPU payloads (packets, resource / Field / renderer contracts, Render Graph bindings) | Core `liberafx/gpu` (`LbGpuPayload*`) | engines never parse the JSON (#139) |
| Batch eligibility, pool keys, generation epochs, emitter delta, verification rules | Core `liberafx/gpu` | same answer in every engine (#274, #278) |
| GPU buffers, textures, pools, dispatch, readback, their lifetime and release on stop / world teardown | engine GPU runtime | release at once on stop (#274 follow-up decision); one pool keyed by program content (#278) |
| Per-frame CPU inputs the GPU reads (owner / emitter matrices, spawn rates, discontinuities, World Field GPU data, Scene Depth binding) | Core produces (`SpawnableHost`, `libera_spawnable_host_world_field_gpu_data`), engine uploads | Core never touches a GPU API |
| Frame inputs, World Field snapshot, shared Point Sets, scheduling and threads, budget | `EffectWorld` | CPU only |
| Contract definitions (§3) | `Editor/Assets/Vm/Operations.json`, `Editor/Assets/Gpu/Layout.json` | owned by Core; the converter and the engines consume generated output |

Proposed `EffectWorld` split, with no rewrite and no behaviour change:

- Move `advance` (about 300 lines) into named phases in their own files:
  - frame inputs: `LbEffectWorldInputs.cpp`;
  - World Field snapshot: the existing `LbWorldField*`;
  - shared Point Sets: `LbEffectWorldPointSets.cpp`;
  - scheduler: `LbEffectWorldSchedule.cpp`;
  - budget: the existing `LbEffectWorldBudget.cpp`.
- `EffectWorld` keeps the order of the phases.
- Each new `.cpp` gets its Unreal wrapper.

## 8. Node packs: GPU operators as extensions (design, 2026-12-18)

Issues (user, 2026-12-18):

- **#294** (RC前, batch 11, after the rename): the format and engine contract only. That is `pack/op` names in graphs and
  packages, numbers 0..1023 for the built-ins and from 1024 for packs, and the instruction-table hash in packets.
- **#293**: everything else, split into the small issues #318 to #329, at least one in every batch (user, 2026-12-19; before that: at the
  very end of RC前).

The user's answers on §10:

- Project `lsl` operators get a project interpreter variant: yes.
- CPU sides: all three are allowed (C++ twin, graph lowering, GPU-only mark).
- Which packs are used is chosen on a settings screen. It lists the packs and DLLs found in the node folder, with one
  checkbox per pack, like the extension DLL section of the settings. The editor's node lists follow that choice, and the
  headless converter uses the same saved selection. This replaces the `packs.lock.json` idea.
  Built with #324: the page **Node Packs**; `nodePacksOff` in `project.lfxsettings` names the packs without a tick, so a new pack in the folder is used.

The user's request (2026-12-18):

- Adding a GPU operator must not mean editing or rebuilding the converter.
- A **node pack** is one definition JSON plus one C# DLL, not one DLL per node.
- LIBERA FX ships all of its own GPU nodes as one pack.
- A project adds its own pack the same way, as projects can already add nodes on the CPU side.

Decision 2 still holds: a pack's C# does conversion and emission only, never value maths.

### 8.1 What a project can add today (mirror this)

| Piece | How it is added | Where it runs |
|---|---|---|
| Node definitions (ports, parameters, `places`, `runtime.kind`) | JSON files in the profile's **Project node definitions directory** (Settings → Project → Projects and Folders). Saved projects record them under `nodes/`. Data only, with no editor rebuild | editor and converter (graph, Inspector, validation) |
| CPU behaviour of a `custom` node | C++ against the custom node ABI v2 (`CustomNodes.h`: `float` values, typed ports, up to 16 in and 8 out, an optional `functionBatch`). It is compiled into the **game** and registered through `FLiberaNativeNodes::Register` (Unreal) or `host::ProjectNodeRegistry` (Unity, Godot), with a `CustomNodePolicy`. The package calls it by type id (`CallParameter` / `CallSignal`) | game runtime, every platform: no runtime loading, because the game build links it |
| Editor code | trusted extension packages (`liberafx-extension.json` + `IEditorExtension`, `docs/extension-sdk.txt`): commands, providers, Inspectors. Manifest first, explicit trust, the fingerprint is reset when contents change, restart to load | editor process only. Today it is **not** loaded by the headless converter or any runtime |
| GPU operators | **not possible.** `GpuOp`, `GpuOperationRegistry`, the lowering passes, the node-kind switches and the interpreter `.lsl` are all inside the converter and the shipped shaders | — |

A pack therefore combines three existing ideas:

1. node JSON for the definitions;
2. the extension loader, given a new `converter` target;
3. the Shader SDK for the `.lsl`.

The CPU side stays on the custom node ABI.

### 8.2 Pack format

```
<pack>/
  liberafx-node-pack.json   manifest: id, version, apiVersion range, assembly (optional), dependencies
  nodes/*.json              node definitions (existing schema; + "gpu" block naming the pack operator)
  operators.json            the pack's operators (below)
  shaders/*.lsl             interpreter functions of the pack's operators (Shader SDK portable source)
  cpu/                      optional C++ CPU twins for the game build (custom node ABI v2) — source, not loaded
  <Pack>.dll                optional: handlers for operators that data cannot express
```

**Ids (decided by the user, 2026-12-18).**

- A pack id is `<owner>.nodes.<area>`, for example `libera.nodes.gpu` or `studio.nodes.gpu`.
- The `libera.` prefix is reserved for packs that LIBERA FX ships. A project uses its own owner prefix.
- An operator id is local to its pack, and the full name is `<pack id>/<operator id>` (`libera.nodes.gpu/Add`).
  Graphs and packages store the full name, never a number, so two projects cannot collide.
- The name "core" is not used for packs, because it already means the native runtime Core.

**`operators.json`, one entry per operator:**

- `id`;
- `inputs`: id, type, default, optional, min, max — today's `GpuInputDescriptor`;
- `outputs`: one or several, with types;
- `typePolicy`: one of the built-in policies by name (`FloatUnary`, `ArithmeticBroadcast`, …), or `"handler"`;
- `implementation`, one of:
  - `{ "lsl": "StudioGpuMyOp" }`: an interpreter instruction that calls this `.lsl` function, element-wise over the
    operand lanes;
  - `{ "graph": [...] }`: lowered into other operators (of any loaded pack) by a data template, as Arrive is
    written in C# today;
  - `"handler"`: the DLL does it;
- `cpu`: optional. Either the CPU VM operation it equals (built-in pack only), a custom node type id (C++ in `cpu/`),
  or `"graph"` (the same template, run on the CPU).

**As built for the built-in pack (#318):** `Converter/Gpu.Nodes/operators.json`.

- Fields per operator: `id`, `displayName`, `dslName`, `typePolicy`, `inputs`, `minInputs`, `maxInputs`, `outputs`, `renderGraph`,
  `comment`.
  What is left out has a default: the names follow from the id, the input counts from `inputs`, and an input's `default` is 0
  (Matrix: identity; one number fills every component). An unknown field is an error.
- `outputs` is given only where the type does not follow from the inputs. The type policies read it, so Curl Noise and FBM share one
  policy without naming either.
- `renderGraph: true` (#320): a GPU Render Graph may use the operator.
- The Render Graph nodes that are exactly one operator stand in the catalogue (#648), `"nodes"` in `gpu` of `Editor/Assets/Vm/Operations.json`, or `"nodes"` of the
  operation itself when the CPU has the same nodes: as a node kind, or `{ "node", "inputs" }` with the
  ports in the order of the operation when they have other ids than its inputs. The order of the ports in the node's file never
  decides which operand is which: they are found by id, and what does not fit is refused. A call of the CPU takes them in that
  order, so `"pins"` of the call has it too and a port that moves is refused (`Tools/liberatools/vm_nodes.py`). A node that is several operators is one entry in
  `Editor/Services/Gpu/GpuRenderGraph.Nodes.cs`. A new operator therefore needs no change in a switch of the Render Graph. A pack
  of a project still names its nodes in `renderNodes`.
- **The JSON is not read at run time.** `Tools/Write-VmOperations.py` (`Tools/liberatools/gpu_operators.py`) turns it and the numbers
  into `Converter/Gpu/GpuOperators.generated.cs`: the `GpuOp` enum, the descriptors and every full name as a constant. Reading the
  file at start added about 10 ms to a start in a prototype; the generated table costs the same as the old C# table. The
  loader for project packs (#323) reads the same format at run time and needs the same rules as `gpu_operators.py`.
- The check fails when an operator is missing in one of the two files, a number or name is used twice, or an instruction has more than
  four inputs. It runs as ctest `liberafx_vm_operations_generated` and in the suite `docs-links`.
- **Not in the file yet:** `implementation` (which operators are an instruction follows from `Operations.json`; handlers come with #320
  to #322), `cpu` (stays the link in `Operations.json`), and the selectable outputs of World Field, Scene Depth, Collide and Point Set
  Read, which stay in `GpuWorldFields`, `GpuSceneDepth`, `GpuCollideLowering` and `GpuPointSets` until their handlers move.

**Handlers of the built-in operators (#321, #322):** converter-internal classes, one per group of operators.

- A **lowering handler** (`GpuLowering.cs`) replaces the nodes of its operators in one kernel: Decompose, Transform Point and Direction;
  Goal; Collide Shape; Scalability. Its stage and id prefix stand in `LiberaGpuPack` (`GpuNodePacks.cs`, #320),
  where the built-in pack registers all its handlers. The converter's own
  steps (matrix rows, the Spawn shape, Home and Source Color, constraints, Orientation) run between the stages (`GpuCompiler.Lower`).
- An **instruction handler** (`GpuInstructionHandlers.cs`) fills the extra words of one instruction: F-Curve, Decompose,
  World Field, Scene Depth and Collide, Point Sets. An operator without one has none.
- Generated node ids decide the order of instructions. A changed prefix or a changed order of calls in a handler changes converted files.
- **Checks** (`GpuOperatorChecks.cs`): a handler also says which settings its nodes may carry and checks them, their stage and their
  resource. `GpuCompiler.Validate` keeps what holds for every node (input count, types, literals) and the operators without a handler.

*The details of the contract are drafted in [node-pack-contract.md](node-pack-contract.md) (#320); where it differs from the sketch
below, the draft is newer.*

**The DLL contract** lives in a new UI-independent assembly next to `LiberaFx.Extensions.Abstractions`. The converter
loads it through the extension host's trust and fingerprint rules, with the new `converter` target:

```csharp
public interface IGpuNodePack { void Register(IGpuOperatorRegistry registry); }
public interface IGpuOperatorHandler
{
    GpuTypeResult InferTypes(IGpuTypeContext context);       // a type rule no built-in policy covers
    void Lower(IGpuLoweringContext context);                  // replace the node by instructions or other operators;
                                                              // several outputs (Decompose), helper nodes (Goal, Collide)
    void DeclareResources(IGpuResourceContext context);       // texture / buffer slots (Fields, Point Sets, depth, flow maps)
    void Encode(IGpuEncodingContext context);                 // aux / immediate / integer words, constant-pool data (CurveLut)
    void Validate(IGpuValidationContext context);             // diagnostics with the existing codes
}
```

Each context gives access to the graph node, the builder of built-in instructions and diagnostics. It gives **no**
maths: a pack that needs a folded value asks the C ABI (`libera_vm_evaluate`), as the converter does. With these
hooks, every operator that is "C# by nature" today becomes pack code instead of converter code:

- Goal, Collide Shape, Scalability, Decompose;
- CurveLut, flow maps;
- Fields, Point Sets, Scene Depth.

**Versioning.**

- A pack has a semver `version`. Its `apiVersion` range follows the extension SDK rules.
- A package records the packs of the shader operators it uses: §8.8. Formula operators need no record.
- A graph whose pack is missing keeps its nodes. They show as missing (as missing custom nodes do today) and conversion
  fails with the pack's name.
- The package format stays version 1.

**Discovery and trust.**

- The editor looks in two places: the profile's pack folders (next to the node definitions directory) and the bundled
  `libera.*` packs.
- **Built with #325, and different from the two next points in one respect:** the command line trusts what its arguments name, not a file in the project.
  See [node-pack-contract.md](node-pack-contract.md) §9.2.
- The DLL loads only after explicit trust. The data parts (JSON and `.lsl`) need no trust.
- The headless converter has no UI. It trusts what the project's `packs.lock.json` lists: id, version and DLL hash.
  CI checks that file into the repository.
- None of this is a sandbox: a trusted pack DLL is code in the converter process, as editor extensions are.

### 8.3 Runtime side: no C# reaches a runtime

Consoles and iOS forbid both JIT and loading code at run time. A pack therefore reaches the engines only as data and
as shaders built offline.

**GPU.**

- The interpreter is one fixed shader today (`GpuParticle`, `GpuRenderGraph*`, `GpuTopology*`).
- The built-in pack keeps instruction numbers 0..1023 (today 0..77, from `Operations.json`).
- A project with `lsl` operators gets a **project interpreter variant**:
  - The converter's `shaders` step composes the interpreter modules with the project packs' `.lsl`.
  - It numbers the pack instructions from 1024, in a stable order: pack id, then operator id.
  - It writes the variant's engine shader files into the game project: Unity `Assets/`, Unreal a project shader
    directory, Godot a project folder.
  - The engine cooks those files like any other shader.
- Every packet records the hash of its instruction table. An engine whose interpreter variant has another hash
  refuses the packet and names the pack, so instructions are never silently mis-dispatched.
- A project still has **one** interpreter, so the GPU pool (#278) and batching (#274) stay as they are.
- `graph` and `handler` operators that lower to existing instructions need no variant: they run on the stock
  shaders.

**CPU.**

- The runtime cannot load a pack's code, but the game build can compile it. A pack's CPU twin is therefore C++ in
  `cpu/`, registered as a custom node in the game, exactly like today's project nodes.
- The editor's own preview uses the editor's native Core, which has no project C++. A node whose CPU twin is C++ is
  either previewed in the engine (live preview) or marked "GPU only" in the editor preview.
- Operators with `cpu: "graph"` (lowered to built-in operations) run everywhere with nothing compiled.
- Allowed per operator: GPU-only operators, graph-expressed operators (both CPU and GPU), or a C++ twin.

**As built (#328):** [node-pack-contract.md](node-pack-contract.md) §1.2. An operator without `cpu` is GPU only; the converter and the
editor refuse it in every place that a CPU computes, whatever `places` of its node says.

### 8.4 LIBERA's own operators as `libera.nodes.gpu`

| Stage | Content | Engine runs |
|---|---|---|
| P1 | Contract assembly, the `converter` target in the extension host (editor and CLI), `packs.lock.json`. `libera.nodes.gpu` is built in the repo and registered through the interface | no (no shader change) |
| P2 | Move today's built-ins into the pack: the `GpuOperationRegistry` data → `operators.json`; Goal, Collide, Scalability, Decompose, CurveLut and the resource operators → handlers; the node-kind switches (`GpuRenderGraph.cs`; `EffectLengthMeasurement.cs`, since #290 `GpuLifetimeBound.cs`) → lookups. Instruction numbers do not change. **Data and lookups are done (#318, #319)**: the lookups go by `GpuOp` and node kind, which the generator ties to the full names, so nothing looks up a string per operator. Handlers are left | one run per engine (packets must be identical: compare the regenerated fixtures byte for byte first) |
| P3 | Project interpreter variants: `.lsl` composition, numbering from 1024, the table hash in packets and the engine check, engine output folders | yes, three engines |
| P4 | CPU twins: `cpu: "graph"` in Converter/Cpu, `cpu/` C++ through the custom node ABI, "GPU only" in the editor preview | yes |
| P5 | A sample project pack, `docs/extension-sdk.txt`, a site page (EN and JA), MCP descriptions, operator skill. **Done (#329)**: `Samples/NodePack.Studio`, `docs/site/node-packs.md`; the sample has no DLL yet | no |

- The order is the one of the small issues: the built-ins' data and lookups first (#318, #319), then the contract (#320).
  #326 tries one project shader operator in one engine before the other two are planned.
- P1 starts after the batch-10 rename, so the pack code is written once under `Converter/Gpu`. The built-in pack's
  assembly sits beside it (`Converter/Gpu.Nodes/`, assembly `Libera.Nodes.Gpu`).
- Stage 1a (the instruction table from `Operations.json`) stays the built-in pack's numbering source. Stages 1b (the
  shared layout) and 1c (the C ABI for values) are unchanged and come first: packs need both.

### 8.5 Trade-offs and recommendation

| | For | Against |
|---|---|---|
| Data-only operators (`lsl`, `graph`) | most new maths needs no C# at all; reviewable; safe | `lsl` operators need a project interpreter variant and a shader cook in each engine |
| Handler DLLs | everything converter-side is extensible, the built-ins included | trusted code in the converter, and the CLI needs a lock file; a public API to keep stable from RC on |
| CPU twin by C++ custom node | reuses an ABI every engine already supports; works on consoles | the editor preview cannot run it; the user's game must be rebuilt |
| Graph-expressed CPU twin | runs everywhere, deterministic, no build | only operators that decompose into existing ones |

Recommendation:

1. Build P1 and P2 first. They move the built-ins behind the pack interface with identical packets, and they prove the
   interface on the hardest real operators.
2. Then P3 (project `.lsl` operators) and P4.
3. Project packs start with `graph` and `lsl` operators. `handler` DLLs for projects come with the same release.
   They use the same interface, so there is no extra cost; the cost is the public API.

### 8.6 #294: names, numbers and the table hash (2026-12-18)

**Where a name is written and read.** The full name is `<pack id>/<operator id>`; `libera.nodes.gpu` is the pack of
every operator LIBERA FX ships (by name only; moving the code is #293).

| Place | Form |
|---|---|
| Graph JSON: a GPU node's `op` (projects, undo history) | `"libera.nodes.gpu/Add"`, written and read by `GpuNode.Op`'s JSON converter. A name without a pack, or of a pack that is not there, is an error that names it |
| Package: every JSON object that carries an LGPK packet (a program's kernels, GPU and CPU renderer Render Graphs, ribbon Render Graphs, Custom Topology) | `operators`: `[{ "op": 3, "name": "libera.nodes.gpu/Add" }]`, one entry per operator the packet uses; `operatorPacks`: `[{ "id": "libera.nodes.gpu", "table": "<8 hex digits>" }]` |
| LGPK packet | the low 16 bits of an instruction are a key into `operators`, and byte 24 of the header is the **instruction table hash** (it held the particle stride, always 80, which the hash now covers) |

**Resolved once, at load.** Core looks each name up in the engine's table while it validates the packet and, only if the
engine's number differs from the key, writes the engine's number into the loaded copy. The converter uses the engine
numbers as keys, so for the built-in pack nothing is rewritten. The GPU sees numbers only: no cost per frame, and no
shader change.

**Numbers.** 0..1023 belong to `libera.nodes.gpu`: a number in `Editor/Assets/Vm/Operations.json` is never reused or changed,
a new operator takes the next free one (the numbers in `gpuWithoutInstruction` are taken), and `Tools/Write-VmOperations.py` refuses one outside the range. Packs start at
1024, numbered by pack id, then operator id (ordinal order), up to 65535 (the packet's 16 bits). A pack's numbers may
therefore change when a project adds another pack; names make packages survive that.

**The hash.** The built-in pack's table hash is the first 32 bits of the SHA-256 of a text: the pack id, the instruction size, the
particle stride and `GPU_CONTRACT`, a number in `Write-VmOperations.py`. **It has no list of the instructions** (since 2026-12-30): names are resolved at load, and a runtime that
does not know one refuses the package and names it. So a new instruction asks nobody to export again. `GPU_CONTRACT` goes up when an instruction that exists gets another meaning. A project's pack has a hash of its calls (§8.8). The built-in one is generated into C++ and C# beside the table. The
header's hash is FNV-1a (32 bits) over `id=table` lines of the packs the packet uses, in ordinal order (the built-in pack
is always one of them). Core compares it with its own; a package that does not match is refused, and the message names
the pack whose `table` differs or is missing. The hash covers the layout and the contract, not the maths: a
shader bug fix does not refuse packages. The shaders themselves carry no hash: they ship with the Core
whose table is generated from the same file, and `Write-VmOperations.py --check` (a native test) compares the two.

**The record of #225** differs per program, so its size is not in the hashed text. Each packet has the layout word of its particles
at header byte 52 ([particle-layout.md](particle-layout.md) §3.1).

**Owner prefix.** A project's pack ids use the same owner as its material parameters (#300): the top-level `owner` in
`project.lfxsettings` is the one setting. #293 must read it, not add a second one.

**A bare name** (`"Add"`) is not read: the error gives the node and the name.

### 8.7 #326: the trial of one project shader operator (2026-12-20)

**Built: Godot (`project_shader_smoke`; in an exported game `project_shader_game_smoke`) and, since #327, Unity (`LiberaProjectShaderVerification`; see *Unity, as built* below), simulation only.** The trial in Godot answers: does one `.lsl` function of a project run in an engine with right values, and what does it cost?

**Engine: Godot.** It is the only one where a project can replace the interpreter without a build step.

| | How the interpreter reaches the GPU today | What a project variant needs |
|---|---|---|
| **Godot** | GLSL text inside the plugin, compiled by the engine on first use and kept for the process (`sharedCompute`) | other text at the same place; no plugin build, no import |
| Unity | `.compute` files loaded by name from `Resources` | files under `Assets/` and another name to load; Unity imports them with FXC, the slowest compiler here |
| Unreal | global shaders of the plugin, `.usf` | a stub include that the project's folder replaces. `/LiberaProject` is mapped already (#300), but every shader that includes it compiles again, for each platform |

**One interpreter for each project, not one for each pack.** All packs that are switched on go into it, and it takes the place of the shipped one for
every system of the project. Pools and batches (#225, #274, #336) group by template and layout, so they do not notice it. The price: each effect
pays for the larger shader, also one that uses no project operator. This is measured below.

**What is built**

1. *Pack file:* `"lsl": "StudioWobble"` instead of `graph`, and `shaders/*.lsl` in the pack. The function takes one float for each input and gives one
   float. It is called once for each lane, from one place, and a result that is not finite becomes 0, as for the built-in maths. Policies in the trial:
   `FloatUnary` and `FloatBroadcast`, 1 to 4 inputs. The shader rules of the SDK are checked; names start with the project's owner.
   **Floats in, a float out:** the function sees no buffer and no field of the record, so that the layout can change (#225). The converter refuses names that
   start with `Libera`, `#` lines, other parameter types and other policies, and names the file and the line. It is a check for mistakes, not a wall.
   Opening such a project runs shader text only, no C#, so the question of trust of #325 does not come up.
2. *Shader:* one branch `op >= 1024` in `LiberaGpuPureOperation`, written only into a project variant, at two places that the converter looks up in the shipped source (it stops when they are gone). **The shipped shaders
   stay byte-identical.** Five modules have a copy of the interpreter (simulation, Render Graph and its batched form, two topology ones). The trial
   writes the simulation's only; an operator in a Render Graph is refused.
3. *Converter:* `LiberaFxConverter shaders --project <file> --nodes <folder> --engine godot --outdir <folder>` writes one file,
   `libera-interpreter.lfxshaders` (the block `LFSH`, [effect-ir.md](effect-ir.md) 4.3; a `.json` before 2026-12-30): the shader text, the packs with their versions, operators and numbers, and the hash of the shipped text it was made from. One file, because
   text and numbers must fit together; not `.glsl`, because Godot imports that by itself. Numbers follow §8.6. What a package records about the pack, and when it is refused, is §8.8.
4. *Package:* `operatorPacks` names the project's pack only when a packet uses one. Other packages stay byte-identical.
5. *Core:* the operator table becomes data that an engine can extend with that file, and packet validation takes number of inputs and types of a project
   operator from it. A runtime without the pack refuses the package by name. **That is what the new header flag of U3 was for, so no flag is needed.**
6. *Godot:* the project setting `libera_fx/shaders/project_interpreter` names the file. Nothing set: exactly as now. An export plugin puts the file into the
   exported game, which would leave it out otherwise (`project_shader_export_smoke`).
7. *A function that does not compile* is one error with the pack's file and line. The project then runs on the shipped interpreter: effects without
   project operators play, the others are refused by the pack's name. The same happens when the file is missing or was made for another plugin version.
   This cost little: the text is one more entry of the same program cache.
8. *After a plugin update* whose interpreter text changed, the error says that the file was made for another version and names the command,
   `LiberaFxConverter shaders --project`, to run again with the converter of the new version. Only that one file is made again; the packages keep their packs' hashes.

The trial runs an operator in Spawn and Update only. It has no CPU side (#327).

**What is measured.** The project operator computes exactly what a built-in one does (`Smoothstep`, three inputs):

| Question | Compared | Quiet machine |
|---|---|---|
| Right values | project operator beside the built-in one and beside Core's CPU result, for the edge values of §5 | no |
| Build time, Godot | text to SPIR-V and pipeline creation: shipped, with 1 and with 32 operators | yes |
| Build time, the others | the same variant through `fxc` and `dxc` from the command line, without an engine: time and number of instructions | yes |
| Run time of the operator | the same kernel with the built-in operator, with the project operator, and as a `graph` formula; GPU time of the dispatch at 1 million particles | yes |
| Run time of everybody else | a bundled effect without project operators, shipped shader against variants with 1 and 32 operators | yes |

`Tools/Benchmarks/Measure-ProjectShader.py` takes all of them. The last row decides whether one interpreter for each project is right.

**Known without a quiet machine**

- Size: 1 function adds 0.4 % to the DXIL of the simulation (154,696 to 155,288 bytes) and 49 instruction slots to the 11,902 that fxc makes of it.
- dxc needs about 4 s for the simulation, shipped or with 1 function. **fxc needs minutes:**
  302 s for the shipped one and 160 s with 1 function, one run each on a busy machine, so only the size of the number counts.
- The compilation happens at the first play of any GPU effect, or in the prewarm of #304 when the game calls it. A project variant moves that stop, it adds
  no second one: the shipped text is compiled only when the project's fails.

**Measured** (quiet machine, 2026-12-21, Godot, 1 million particles, commit 60a587031 of the trial)

| | Shipped | 1 function | 32 functions |
|---|---|---|---|
| Dispatch, the project's curve against the built-in one | - | -3.4 % | +2.2 % |
| Dispatch, effects without project operators | - | within 0.6 % | curl +0.7 %, the others within noise |
| First pipeline creation in Godot | 4.68 s | 4.69 s | 4.82 s |
| dxc | 1.7 s | 1.7 s | 1.8 s |

One interpreter for each project is right: those who do not use an operator pay nothing that can be seen. The open cost is fxc in Unity.

**The other engines (plan for #327; read from the code, not tried)**

Shared by both: the shader sources are beside the converter since #327 (`--root` still takes those of a checkout). **The other four modules with a copy of the
interpreter wait** (Render Graph, its batched form, the two topology ones): Unity would compile four more shaders of minutes each. Since #328 a node
can be a pack's operator, so an author can put one into a Render Graph of GPU particles; one with a shader function is refused there by name.

| | Unity | Unreal |
|---|---|---|
| Shader | The converter writes the `.compute` files into a `Resources` folder of the project under other names; the load calls of the five interpreter shaders ask for those first | One generated include in `/LiberaProject` (mapped already, #300), and a stub in the plugin that the five `.usf` files include |
| Numbers and packs | `setProjectOperators` needs a C ABI function (added at the end); the JSON beside the shaders as a `TextAsset` | Core is linked in: read the file at module start, before the first package |
| A function that does not compile | Unity reports it at import; `ComputeShader.HasKernel` is false, then fall back as in Godot. Line numbers through `#line` | Global shaders that do not compile stop the editor with a dialog. The converter therefore compiles the text with dxc and writes nothing when that fails |
| Cooked game | `Resources` is always included | The shader library has it when the cook saw the folder; the JSON needs an entry in the files to stage |
| Work | Medium: loading and fallback are small, most of it is the import time below and its tests | Large: stub, start order, staging, and a test in a cooked game |
| Risk | Medium. The fxc time is known; the ways round it are not tried in Unity | High. Not known: whether an installed engine and the shared derived data notice a changed file in `/LiberaProject`, and how many shaders compile again |
| Try first | One `.compute` with `use_dxc` in a D3D12 and a D3D11 project | Change one line of a mapped include in an installed engine; then the same in a cooked game |

Unity goes first: its risk can be measured in one step, and nothing in it can stop the editor.

**Unity, as built (#327).** `shaders --project --engine unity --outdir <a folder named Resources>` writes three files, found by name, without a setting:

- `LiberaProjectGpuParticle.compute`: the shipped simulation with the project's functions. `#line` names the pack's file. `LiberaProjectShaders.bytes`: the list for `setProjectOperators` (the block `LFSH`).
- `LiberaProjectGpuParticleD3D12.compute`: the same text with `#pragma use_dxc`, for Direct3D 12 only (decided by the user, 2026-12-23; see point 2 below).
- `shipped` in the list is the hash of the shipped shader's text. The package has the same hash in `LiberaGpuParticle.hash.txt` (for a module with `"fingerprint": true`), so a built
  player can compare too, without JSON. Another one: an error that names the command.
- `table` in the list is a hash of the shipped text, the functions and the numbers; the shader has an empty kernel `LiberaTable_<table>`. Two files of different runs (a half copied
  folder, a merge) are found that way. A new pack version alone changes the list only, and a file with the same text is not written again, so the shader compiler does not start.
- `LiberaFxProjectShaders` (runtime) falls back as Godot does: one error, the shipped shader, and only effects with the project's operators are refused, by pack name. In the editor the files are read again
  after an import; an effect that was prepared with the old numbers must be played again, and says so.
- One interpreter for the project; pools keep merging. Point 3 of the proposal below is not built.

**Unreal: the include must exist in every project.** `/LiberaProject` is mapped only when the project has the folder `LiberaFx/Shaders`
(`LiberaMapProjectShaders`), and an include that is not found stops the global shaders. So the operators need a second virtual folder that is always
mapped when the module starts: to the project's folder when the converter has written the file, otherwise to one in the plugin with empty functions.
The first time a project writes its shaders, the editor must be restarted; later changes are found by recompiling the global shaders.

**fxc in Unity: 160 to 300 s for each change of a function.** It is the time of the whole interpreter: the shipped one, without any project function, takes as long. Proposal, in this order:

1. **Write only what changed.** The converter leaves a file alone when its text is the same, so Unity imports nothing. The text depends on the
   project's `lsl` operators only: work on effects, on `graph` formulas and on other packs' data never starts a compiler.
2. **DXC on Direct3D 12 (built; decided by the user, 2026-12-23: Direct3D 12 only).** Seconds instead of minutes. One source: the converter writes the
   text twice, and `LiberaFxProjectShaders.NameFor` takes the file by the graphics API. Measured in Unity 6.3 on a Radeon RX 6700 XT, one run each, until the shader is ready:

   | | FXC | DXC |
   |---|---|---|
   | Direct3D 12 | 151 to 206 s | 2.8 s |
   | Direct3D 11 | 196 to 233 s | does not run |
   | Vulkan | 548 and 677 s | 3.4 s (not used) |

   - The particles of nine packages: bit-identical in eight; in the ninth 11 of 320 numbers differ, by at most 2.4e-7.
   - On Direct3D 11 the DXC shader says `IsSupported` and does nothing, without an error. So the API decides, never `IsSupported`.
   - `only_renderers d3d11` and `use_dxc d3d12` do not help in Unity 6.3: it has one compiler platform for Direct3D 11 and 12, and does not know the name `d3d12`.
     Hence two files, written in one step from one string; `--project-shader` compares them without the pragma. (The manual of Unity 6.6 does list
     `d3d12` for `use_dxc`: one file is possible once that is the oldest supported version.)
   - The editor compiles a file at its first use, so the one that the API does not load costs only its import: 0.08 s for the DXC file on Direct3D 11, 0.09 s for the
     FXC file on Direct3D 12. After a change of the graphics API the other file is loaded, without a new export. In a build `LiberaFxProjectShaderBuild` leaves out what the player's APIs do not load;
     a build for both keeps both. Measured with a tiny player: Direct3D 12 alone 11 s, both 355 s, an export without the second file 278 s.
   - An export without the second file still works: Direct3D 12 loads the first one, slowly, and one warning asks to write the shaders again.
   - Vulkan stays on FXC, because Unity calls DXC there not ready for production.
   - Since #577 the shipped interpreter has the same second file (`LiberaGpuParticleD3D12.compute`, from `"direct3D12Path"` in `GpuParticle.shader.json`), and the build leaves out
     the one that the player does not load. All other shipped shaders keep FXC (`shader-sdk.md` §6.1 has the reasons).
   - FXC against DXC for the shipped one (#577; Unity 6.3, Direct3D 12, Radeon RX 6700 XT, sixteen samples, five of them with fluids, 180 frames each): ready in 2.6 to 6 s instead of 161 to 308 s.
     The same particles are born, alive and dead in each frame, with the same slots and seeds. After one step the largest difference is 6.3e-6 (tolerance 1e-5). Over 180 frames
     single particles near many points drift apart: at most 0.48 in a velocity (`GpuRibbonDust`, 394 of 1,120,000 numbers over 1e-5). The pictures are the same to the eye:
     at most 17 pixels of a picture differ visibly in value.
   - Direct3D 11 stays on FXC. `LiberaPointSetRead` reads its columns from one call in a `LIBERA_LOOP`: 10,634 to 9,289 instructions, 308 to 161 s in Unity, results bit-identical.
     The largest part left is `LiberaWorldFieldRead` (without it 98 s). Before a long compile the editor says once what it waits for and about how long (`LiberaComputeClone`).
3. **Check before the import.** The converter compiles the text with dxc and reports a mistake with file and line in seconds, before any
   engine sees it. A mistake then never costs an fxc run.
   Found with #327: a mistake costs little in Unity either way. fxc stops at it after 0.1 s, with the pack's file and line. Only a function that compiles
   costs the minutes. The check is therefore for Unreal, where a mistake would stop the editor.
   Built for Unity and Godot (#327, `Converter/Gpu/ProjectShaderCheck.cs`): DXC compiles only the functions, `LiberaMath.lsl` and a small kernel that calls
   each of them, in 0.05 to 0.10 s; the whole interpreter takes 9 to 11 s and finds no more of the author's mistakes. `shaders --project` refuses before it
   writes, and the card of the pack in the settings shows the same mistake while the pack stays in use, because its formulas are not concerned.
   LIBERA FX does not ship `dxcompiler.dll` (user, 2026-12-24): the editor gets it from the publisher's release after a click, or takes a file that the user
   brings, and keeps it in the user's data folder, where the converter looks too (`Converter/Gpu/ShaderCheckCompiler.cs`). The zip and the library are fixed by
   SHA-256, and the library's is checked again at every load. Without it, or not on Windows x64, the check is skipped and says so. A mistake that the compiler places outside the pack's files is left to the engine. `LIBERAFX_SHADER_CHECK=off` is for the tests that need a broken function in an engine.
   Unreal can take the same check when it gets project functions.
4. **Write the function as `graph` where possible.** A formula needs no shader at all and is the advice in the docs.

What stays: a D3D11 project waits for fxc once for each change of a shader function, and every computer without a shared import cache does so once. Not
recommended: skipping fxc's optimizer in the editor. It makes another shader than the one in the game, and the cost of the interpreter would be measured wrongly.

**Not known yet**

- Godot: whether stored SPIR-V instead of text is worth it. It would remove a part of the stop at first use, not the pipeline.
- One shader for each project means that two effects packages made for different projects cannot run in one game, unless both packs are installed there.

### 8.8 What a package records about the packs of its shader operators (decided, 2026-12-22, #326)

**Decided by the user on 2026-12-22: alternative A below, with the `source` field and the version note in the log and the statistics (never a warning or an
error). Built in the converter, Core and Godot.** It is a part of the package format. "Trial" is what the first version of §8.7 did: one hash over the
whole pack, shader text included.

**What can go wrong.** A package holds the operator's name and which values go into which input. The function itself is only in the game's
shaders. So a package cannot hold half of an old function; what can differ is the *call*:

| Changed in the pack after the export | Trial | Now | Why |
|---|---|---|---|
| The maths of a function | refused | **plays, with the new maths** | U4: a change must reach every effect that uses the operator. The built-in table hash does not cover the maths either (§8.6) |
| An input added, removed, renamed or moved; another type or `typePolicy` | refused | **refused** | values would go into the wrong input without an error |
| Another operator of the pack added, removed or changed | refused | **plays** | this effect does not use it. Numbers are found by name when the package loads |
| The operator removed or renamed | refused | **refused**, names the operator | nothing can run it |
| The pack is not in the game's interpreter | refused | **refused**, names the pack | as now |

**The record.** One entry for each pack in `operatorPacks`, with two new fields for project packs, `version` and `source` (see *How an author notices* below):

```json
"operatorPacks": [
  { "id": "libera.nodes.gpu", "table": "9f03c2aa" },
  { "id": "studio.nodes.fx", "table": "5be1d07c", "version": "1.2.0", "source": "c40a7e19" }
]
```

- `version`: the pack's own version at the export. **It is only told, never compared** (U4: no comparison of versions). It makes the
  message useful. The built-in pack has none, so packages without project operators stay byte-identical. A project pack without `version` or `source` is refused as broken.
- `table`: for a project pack, FNV-1a (32 bits, as the packet header) over one line for each operator **this packet uses**, by operator id in ordinal order:
  `<id> <typePolicy> <input id>:<type> ...`. The built-in pack keeps its generated hash.
- The 64-byte packet header does not change: its hash runs over `id=table` as before. No header flag, no new format version.
- The list gets each pack's `version` and `source`, and for each operator `typePolicy` and the inputs with id and type instead of their number. Core
  works out the same line from it, so the engine needs no hash from the converter. One example of the hashed text is in the tests of both sides (`ProjectShaderTests.SharedExample` and
  `projectOperators` in `GpuPayloadTests.cpp`); the first also checks that the second has the same one.

**Where it is checked.** In Core, once, while a package loads (`resolveOperators`), for the three engines alike. Nothing per frame. The order is: pack
there, operators there, calls the same, so that a removed operator is named as such. `validateKernelPacket` works out the same hash again from the
instructions, because a packet can also reach it another way.

**Messages** (the package's path comes first, as today):

| Case | Message |
|---|---|
| Pack missing | `GPU node pack 'studio.nodes.fx' 1.2.0 is not in this game's shaders. Run LiberaFxConverter shaders --project with the pack switched on.` |
| Operator missing | `GPU node pack 'studio.nodes.fx' in this game's shaders (1.3.0) has no operator 'Step'; the effect was exported with 1.2.0.` |
| Call differs | `The inputs of 'studio.nodes.fx/Step' changed: the effect was exported with pack version 1.2.0, this game's shaders have 1.3.0. Export the effect again, or write the shaders again if they are older.` |

When both versions are the same text, the last message says so ("both 1.2.0, but the pack was changed without a new version"). With several operators the
message names all that the packet uses from the pack, because a hash cannot say which one differs.

**How an author notices changed maths.** The effect plays, so this is never an error or a warning:

- **One log line for each pack**, at the normal level, once per run of the game or editor, when the first package with other maths plays:
  `GPU node pack 'studio.nodes.fx': this game's shaders have 1.3.0, 'Sparks' was exported with 1.2.0. It plays with the functions of 1.3.0.`
  A package does not know its effect's name, so the name is the one of the player's node, as in the other messages of a player.
- **The statistics** of an effect name its packs with both versions and mark the ones that changed (Godot: `node_packs` of `get_statistics()`). This
  finds every such effect, not only the first.
- **`source` decides, not the version.** A new version with the same shader files is no change: both versions are in the statistics, nothing is marked or logged.
- The version alone is not enough: an author may change a function and keep the number (U4 has no rule). The record therefore has a third field, `source`,
  the first 32 bits of the SHA-256 of the pack's shader files (line ends do not count). It is told, never a reason to refuse. When the
  versions are the same and `source` differs, the log line says `1.2.0, changed since the export of 'Sparks'`.
- An edit that only touches a comment is reported too. That is accepted: it costs one line.
- To make the line go away, export the effects again. Nothing has to be done when the new look is wanted.

**What it costs an author.** A new formula in a function: write the shaders again, no effect is exported again. Changed inputs: export the effects
that use this operator; a batch export does it.

**Alternatives**

| | For | Against |
|---|---|---|
| **A. Hash over the calls that the packet uses (chosen)** | refuses exactly what would be wrong; follows U4 | a package plays with maths its author never saw, which U4 wants |
| B. Hash over the whole pack and its text (the trial) | package and shader are always of one state | every edit of any function stops every effect of the pack until all are exported again; against U4 |
| C. Compare the version | simple to explain | relies on authors who raise it; U4 says no comparison |

**Through the C ABI** (#327): `libera_gpu_set_project_operators`, `nodePackCount` of a program with three strings for each pack, and
`libera_gpu_payload_node_pack_notice`, Core's text of the log line (`nodePackNotice`), so that all engines say the same. Unity's statistics have `NodePacks`. Unreal has no project operators yet and refuses them by pack name.

## 9. Stages

| Stage | Content | Needs the naming decision | Tests |
|---|---|---|---|
| **0** | This note; decisions recorded | no | — |
| **1a** (done) | `Operations.json` `gpuInstructions`; the generator writes the C++ table and the C# `GpuInstructionOpcode` (same 63 numbers as the hand-written enum) and scans the interpreter shaders | no | `--check` (shader scan included); .NET build; `GpuContractParityTests` (order, CPU links) |
| **1b** (names: done, P2 of foundation 2) | `GpuOperations.generated.lsl`, interpreter literals → names; `Editor/Assets/Gpu/Layout.json` and its outputs (C++, `.lsl` struct, C#, Unity C#) | no | `shaders --verify`; `GpuContractParityTests` reads the JSON; **engine GPU suites (3 engines)** because shader text changes |
| **1c** (done) | C ABI (§4) and `CoreLibrary`; the converter CLI ships and loads Core; `FCurve` (evaluation, table bake, weighted expansion) through Core; the GPU interpreter's operand-only maths compiled from the shader into Core; move the twin tests to the ABI; delete the C# twins | no | ctest for the ABI; the moved .NET tests; fixtures-regen; packaging-verify |
| **2** | Rename per §6 (GPU half, then CPU half) | **yes** | full .NET; `shaders --verify`; engine run once |
| **3** | Operator vectors and the CPU / GPU difference tests over every linked operation (§5); the SDF bake through Core | no | new ctest; engine GPU suites |
| **4** | `EffectWorld` phase files (§7) | no | full ctest; engine runs |

Stage 1b and stage 2 both regenerate the engine shaders. If the naming decision comes early, run them as one engine
pass.

## 10. Open questions

1. ~~Naming~~: decided A, at the end of batch 10 (§6.3).
2. ~~`GpuOperationRegistry` port data~~: replaced by node packs (§8).
3. ~~Pack ids~~: decided, `<owner>.nodes.<area>` with the reserved `libera.` prefix (§8.2).
4. ~~Project interpreter variants, CPU sides, pack selection~~: decided (§8, top). The contract goes in #294, the rest in
   #293.
5. ~~Does the command-line converter load Core?~~ Yes, always, shipped beside it (user 2026-12-18, §4).
