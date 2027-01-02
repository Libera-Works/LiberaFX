# One source for the CPU and the GPU VM (#395)

A study, 2026-12-23, on batch/15 at 19ab05b27. Nothing is built and nothing was timed for it. Counts come from the source and from the
92 bundled sample packages with GPU programs. The speed facts are those of [vm-speed.md](vm-speed.md).

The idea: as `.lsl` gives every engine its shaders, one intermediate language gives both VMs, with one optimiser, and perhaps a
VM made for the effect.

**The goal (user, 2026-12-23): one shared VM.** Its source is written once. The C++ and the GPU version are generated from it when
that source changes, as with `.lsl`, and not once per effect. That is stage 1. A VM per effect (stage 3) was off the plan; for the GPU a trial has brought the question back (section 4).

**In short:** worth doing for upkeep, in small steps. Stage 1 makes nothing faster. The one speed gain found is on the GPU, and it needs no
new VM: **46 % of the GPU instructions in the samples can go** with two ordinary passes (section 3.2). Start there.

## 1. What is double today

There are three VMs, not two: particles on the CPU, particles and Render Graphs on the GPU, and the pixel program of procedural textures and
materials. The third already has one source: its CPU form is generated from the `.lsl` (`PixelShaderCpp.cmake`).

### Operations

| | Count |
| --- | --- |
| CPU table operations, one for each combination of types | 115, in 24 groups |
| CPU maths nodes called as custom nodes | 56 from `Formulas.lsl` (`LbVmFormulaNodes.generated.h`, #629) and 3 in `LbBuiltinMathNodes.cpp`, more in `ScalarNodes`, noise and quaternions |
| GPU instructions in packets | 62 |
| ... of these, pure (only read their operands) | 49 |
| ... of these, particle state, textures, Fields, Point Sets, events | 13 |
| Operators that the GPU converter replaces before the packet | 20 |
| Pixel operations | 24 with the number and meaning of a GPU instruction, 33 of its own, 7 fused |

The 24 were written twice inside the shaders as well: `PixelInterpreter.lsl` and `GpuSupport.lsl` (for what is left, see "Where stage 1 stands").

The 49 pure GPU instructions against the CPU, read from the source:

| | Count | Which |
| --- | --- | --- |
| Same formula; only the rule for errors differs | 31 | Add, Sub, Mul, Div, Min, Max, Clamp, Abs, Floor, Ceil, Frac, Mod, Sign, Sqrt, Smoothstep, Saturate, Dot, Cross, Compose, Component, Random, Greater, Less, the 7 fast functions, Curve table |
| Another formula, or the same one in another form; equal bits are not promised | 15 | Sin, Cos, Exp, Log, Pow, Ease, Lerp, Round, Normalize, Length, the 4 noises, Decompose Transform |
| No CPU operation of that form | 3 | Select (the CPU compares two numbers), Remap, Distance |

For the Curve table a test proves equal bits, and the fast functions had such a test until they became one text. For the other 23, stage 1 must prove it.

**Differences in types and results**

- *Types.* CPU: Float 1 to 4, Int32, three matrices. GPU: Float 1 to 4, Int, UInt, Bool; a matrix is its rows. The 35 matrix and
  quaternion operations of the CPU have no GPU instruction, except Decompose Transform.
- *Errors.* Since #581 (2026-12-26) one rule for both, decision B at the end. Before, the CPU stopped the evaluation, and the GPU wrote 0 or went on. What still stops an
  effect is listed in [what-stops-an-effect.md](what-stops-an-effect.md).
- *Finite results.* `// result: finite` promises that finite inputs always give a finite result; then the shared batch loop does
  not look at its results. It still looks at its inputs (unless the batch plan knows that they are finite) and at the
  `allowed` rule. The block runner looks at every result anyway, and repairs the wrong particles in place
  (#581). `FormulaTests.cpp`, `CpuBatch-far-edges` and `SpriteFarEdges` test this.
- *Accurate functions.* Core computes in double and rounds once. `LiberaMath.lsl` has float only; the difference is 6e-8 to 8.5e-6.
- *Formulas.* Lerp: `x*(1-t) + y*t` against `a + (b-a)*t`. Round at .5: away from zero against to even. Normalize: division by a root against `rsqrt`.
  Length: scaled by the largest component against plain. Noise: the same
  algorithm, but Core has its own form with SSE2 and NEON; tested within 2e-6. It existed three times: `LbFieldNoise.h`, `GpuSupport.lsl`, `WorldField.lsl` (the last two are `GradientNoise.lsl` now).

What this costs is visible in `PackNodeLowering.cs` (#328): to give the GPU's value on the CPU it has to put nodes around Div, Mod, Sqrt, Log, Round and others.

### Passes

| Pass | CPU | GPU | Pixel |
| --- | --- | --- | --- |
| Equal values once | yes | yes | yes |
| Repeated attribute reads once | yes | yes, by the pass above | no attributes |
| Unread values removed | yes, if they cannot fail (since foundation 2: all) | **no** | yes |
| Read a part of a vector without a step for it | no | **no** | not looked at |
| Registers used again | measured, not built | yes | yes, and values computed again |
| Constants folded | measured, not built | no | some |
| Steps fused | not allowed | not allowed | yes |

"Equal values once" is written three times. The unread values show what this does: the CPU got its pass with #270, the GPU never did, and nobody saw it.

### Lines

| | CPU | GPU | Pixel |
| --- | --- | --- | --- |
| The calculations | 3,170, and about 230 of column loops | 1,067 | 902, with its noise and tiles |
| Compiler | 2,828 (`VfxProgram*.cs`), of it 946 for the IR and writing | 1,744, and 872 of lowerings | 1,467 |
| Check of the program at load | 1,990 | 959 | 395, with the entry point |

Calculations, CPU: `LbVmReference`, `LbBuiltinMathNodes`, `ScalarNodes`, deterministic, fast and typed maths, noise, Curve table; without the quaternion
and random nodes. GPU: the four files of `GpuShared` that the interpreter is made of.

**Outside the VMs** the same pairs exist: World Fields, collision, constraints, ribbons, Point Sets. 19 files of Core's source name an `.lsl` file.
This study does not cover them, but stage 1's tool would serve them too.

### Tests that exist because of the pairs

`GpuMathParityTests` (232 lines), `GpuReferenceTests` (156), `MathNoiseTests` (427), `MatrixTests` (108), `GpuFastMathTests` (173), and the maths and
noise checks in the three engines. The engine checks stay in any case: they test the graphics card and its compiler, not our second copy.

## 2. Stage 1: one definition of each operation

**Form of the work, from the trial on:** a definition file, a generator, the generated C++ and `.lsl` checked in, and a check in the CI that fails when a
generated file does not belong to the definition (as `shaders --verify` does for the shaders). Nobody edits a generated file, and nothing is generated when an effect is
converted or played.

### Can today's `.lsl` tool put out C++ with the same bits?

**In part.** `LslToCpp.cmake` and `LbLslCpp.h` already compile `LiberaMath`, `GpuSupport` and the interpreter core into the native library, but as a scalar
reference for tools. For the kernels:

| Subject | Answer |
| --- | --- |
| Float arithmetic | Same bits. Both are IEEE operations in a written order |
| Fused multiply-add | No problem. It is off in the C++ by `LbFloatPolicy.h`, whatever the source of the code is. Generated files include it first |
| SIMD | No generator needed for the loops. The definition gives a function of single numbers, and **one** C++ template runs it over the columns, as `column<op>` and `evaluateColumns` do now. The speed must be measured for each kernel: today's hand-written loops are plain so that the compiler vectorises them |
| Fast functions, Curve table | Same bits, proven by tests |
| `sin`, `cos`, `exp`, `log`, `pow`, `atan2` | **No.** Core uses double, and `.lsl` has no double. Not every graphics card has it |
| Errors | **No.** The rule is mixed into the GPU function (`IsFinite ? x : 0`) |
| Lerp, Round, Normalize, Length, Ease | **No**, until one formula is chosen |
| Noise | Bits: probably, not proven. Speed: probably not. Core's form uses SSE2 and NEON by hand and computes only the outputs that are read (#292); generated code has neither |

### What then

- **A definition has three parts:** the formula, the inputs it allows, and its types. Both wrappers make 0 of a forbidden input (#581); the CPU's also tells the author.
  So both keep their rule, and neither formula contains it.
- **The accurate functions stay two bodies, declared as a pair** in the same definition with their tolerance; the test is generated from that. Two bodies are honest here:
  float on the CPU would change its bits, and double made of two floats is slow and breaks when a shader compiler reorders.
- **Where formulas differ, the CPU's formula wins** (decided, section 6). The GPU then changes in the last bits, and Round changes at exactly .5.
  Where one common formula is better, the CPU's result may change too.
- **A recorded reference lands together with the change** and guards it from then on: for every operation the results over a fixed set of
  inputs with the edge cases (0, -0, exactly .5, denormals, the largest and smallest numbers, forbidden inputs). The CPU and the GPU are
  compared with the same record: the CPU for equal bits, the GPU within the tolerance that the operation states.
- **The tolerance belongs to the definition.** It is 0 bits where a graphics API promises the exact result, and a stated number where a GPU follows
  rules of its own (division, square root, denormals) or where the operation is a pair. Nothing asks a driver for bits that it does not promise.
- **Every operation whose result changes is listed** in its request, for the release notes.
- **Noise stays a pair too**, for its speed. The two copies in the shaders become one.
- The generated C++ is **checked in**, as `LbPixelShader.generated.inl` is: Unreal builds Core without CMake, and an SDK has no `.lsl`.
- The regular expressions of `LslToCpp.cmake` are enough for functions of single numbers. No parser is needed for this stage.
- The proof for each operation: the recorded reference, a comparison with the old kernel over the inputs of the determinism test (which shows what changes), and milliseconds under the measure lock. Then
  the old body is deleted in the same request.

### The trial's form

`Core/Shared/Vm/Formulas.lsl` is the definition file: a function of single numbers in the portable shader language, and above it the node's number, the
allowed inputs and the tolerance. `Tools/Write-VmFormulas.py` writes `LbVmFormulas.generated.h`, the table of the CPU's nodes `LbVmFormulaNodes.generated.h` and `VmFormulas.generated.lsl`. One C++ template
(`LbVmFormulaNode.h`) makes the node and its batch loop from any formula. `FormulaReference.txt` has the recorded results.

### Where stage 1 stands

| Group | Operations | State |
| --- | --- | --- |
| Trial | Abs, Sign, Frac, Ceil, Smoothstep, Saturate | one source |
| One number | Floor, Round, Sqrt, Min, Max, Clamp, Lerp | one source, all widths of their nodes |
| Vectors | Dot, Cross, Length, Normalize, Distance | one source, for 2, 3 and 4 lanes |
| Fast functions | FSin, FCos, FTan, FExp, FLog, FAtan2, FPow | one source: `LiberaMath.lsl`, which `LbFastMath.cpp` compiles as C++ (`FastMathCpp.cmake`); same bits |
| Pixel program | Round, Sign, Sqrt, Lerp, Smoothstep | one source |
| Double on the CPU | Sin, Cos, Exp, Log, Pow, Ease | one source, two precisions; also in the pixel program |
| Whole numbers | Mod | one source, exact; also in the pixel program |
| Noises | Gradient Noise, FBM, Turbulence, Curl | one text for all shaders (`GradientNoise.lsl`); Core keeps its own form for four numbers at a time, a pair within 2e-6 (`liberafx_gpu_reference_tests`) |
| Remap | Remap | one source; the CPU has no such operation, and the converter makes it there of the same text |
| Made by the converter | DegToRad, RadToDeg, Tan, Truncate, InverseLerp, Step, Exp2, Log10, and Floor's step | one source; the GPU has no instruction, and the converter makes them of others by the text (`VmFormulas.generated.cs`) |
| Multiply-add | Mad | one source; an instruction on both sides (GPU: 89) |
| CPU only | ATan, ATan2, NormalizeRad, NormalizeDeg | in the same file, `gpu: none` |
| Random | the mixer, the random word, the seeds of instances and particles | one source: `Random.lsl`, which `RandomCpp.cmake` writes as C++ (`LbRandom.generated.h`); same bits |
| Table operations | Add, Subtract, Multiply, Divide | one source; the CPU's two loops, the GPU VM and the pixel program call it. The GPU keeps its own rules around it (`rule: own`): a sum that is too large stays infinite, and Divide finds a quotient that is a whole number |
| Constraints | contacts, friction, the step of a link | one source (`ConstraintFormulas.lsl`), templates on the CPU (`double`) |

What the second group added to a description: `packet: x, size = 1.0` (the CPU's Floor has a step, the GPU's has not), `shared` (Lerp has one factor for all
lanes), `error` (what the CPU tells the author) and `terms` (a sum of two large numbers can be small, and a card that fuses a multiplication with an addition rounds once less; so
the tolerance is measured against the terms, and the record holds their size after `~`).

What the pairs added: `precision: double`. The text is written once. The CPU's form calculates in double, with Core's own sine, power and so on, and rounds once at the end; the card's form
is the text in float, with the functions of `LiberaMath.lsl`. So no formula is written twice, and only the functions below it are a pair, with their tolerance. The CPU keeps its bits. Ease was the large
case: 31 curves on each side. Its powers are products now, and each kind of function stands in it once, because a shader compiler writes out every call.

Mod needs no pair. A graphics card has only `x - y * trunc(x / y)`, which is wrong by a whole `y` where the division rounds up (0.7 and 0.1 gave 0, and 0.1 is right). The formula divides the whole numbers of the
two floats, so it is exact on both sides.

**Operations that only one side has.** `gpu: formula` is for a node without a GPU instruction. It gets none: the generator writes the function, which has to be one
expression, as a list of instructions, and the converter puts them into the program. Before, these compositions stood a second time in C#. `gpu: none`
says that only the CPU has the node. `no node` is the other way round: Remap is one instruction on the GPU, and on the CPU the converter makes it of nodes, from the same text.

Clamp with swapped limits was an error on the CPU and gave the upper limit on the GPU. The formula gives the upper limit on both, as Smoothstep got its falling curve: no effect
that works today changes, and the GPU needs no test for it.

Measured, batch loops of 256 particles, MSVC, best of 5 runs of 25 rounds, ns for one particle; runs differ by about 3 % on a quiet machine and by up to 50 % while others build:

| | before | after |
| --- | --- | --- |
| Floor | 1.32 | 0.46 |
| Sqrt | 0.90 | 0.39 |
| Min, Max | 0.36 | 0.16 |
| Clamp | 0.79 | 0.25 |
| Lerp | 0.31 | 0.31 |
| Round | 0.35 | 0.47 |

Round is 0.1 ns slower: the old loop used MSVC's own vector form of `std::round`, for which the shader language has no counterpart. The interpreters grow by 34 instructions
(FXC, `cs_5_0`): Simulate 12,183 to 12,217, Render 5,451 to 5,485, Topology 5,580 to 5,614. They are the finite tests of Min, Max and Clamp.

The third group has one formula of a `float4` for the nodes of 2, 3 and 4 lanes: the lanes that a node does not have are 0. Distance has no formula of its own, it is the
Length of a difference on both sides. The GPU's Length and Distance now divide by the largest lane first, as the CPU and the GPU's Normalize always did, so far and tiny vectors keep their length.
The CPU's results keep their bits, except that Normalize of -0 gives -0. Same measurement, 2 / 3 / 4 lanes, on a machine with other builds:

| | before | after |
| --- | --- | --- |
| Length | 4.6 / 4.7 / 5.6 | 3.0 / 3.5 / 3.4 |
| Dot | 4.4 / 5.4 / 6.1 | 0.8 / 1.5 / 1.4 |
| Normalize | 5.1 / 6.9 / 10.1 | 3.7 / 4.7 / 5.0 |
| Cross | 6.4 | 1.8 |

The interpreters lose 72 instructions, because one function serves all widths: Simulate 12,217 to 12,145, Render 5,485 to 5,413, Topology 5,614 to 5,542. An instruction count
is not a time: a Length now has a division more than before, and no GPU was timed.

The pixel program calls `LiberaFormula...` directly and not the GPU's wrappers: it has its own rule for a lane without an answer. Its Abs, Floor, Ceil, Frac, Min, Max, Clamp
and Saturate are each one call of the shader language on four lanes, so there is no formula to share. The bake kernel keeps its 4,094 instructions (FXC). On the CPU a step costs as much as before, but
Round costs 44 ns instead of 39.

### Formulas outside the VM (#174: more kinds of constraints)

**Built (step 1, 2026-12-31):** `Tools/Write-VmFormulas.py` now parses a second kind of entry — plain functions without a node, GPU instruction or error rule, taking `float`, `float3`, `float4`, `bool` or `uint` and returning `float`, `float3` or `float4`. `Core/Shared/Vm/ConstraintFormulas.lsl` holds the shared formulas for the contact with plane, sphere and box, pushing out of a shape, friction, and the XPBD distance link step with compliance and multiplier. The generator writes `Core/Source/Constraints/LbConstraintFormulas.generated.h` (C++ templates over `Real` using templated `Float2`/`Float3`/`Float4` in `Core/Source/Gpu/LbLslCpp.h`, so Core keeps running in `double`) and `Core/Shared/Shaders/GpuShared/ConstraintFormulas.generated.lsl` (imported by `GpuConstraint.shader.json`), leaving the VM's generated files unchanged. Both `LbCpuParticleConstraints.cpp` (with `LbCollideNodes.h` and `LbConstraintShapes.h`) and `GpuConstraint.lsl` call the generated functions, and their old bodies are gone. Where the link step's multiplications differed (`(wi * delta) * d / len` on CPU vs `d * (wi * dlambda / len)` on GPU) and where `collideContact` clamped box half-sizes (`max(size, 0)`), the CPU's form became the shared one so Core keeps its bits. `Tools/Test-VmFormulas.py` covers the new entry kind and its errors, and `Core/tests/Constraints/ConstraintParityTests.cpp` compares the shared formulas in `double` and `float` over edge cases within `1e-5` m.

What stays separate:

- the loops over links and shapes, the gathering of links, the buffers, the multipliers' storage, and breaking a link;
- the CPU's shortcut `farFrom`, which only saves time;
- the Collide nodes on the GPU: `GpuCollideLowering.cs` builds the contact from graph nodes, a third copy that this does not remove.

**Open (steps 2 and 3):**

1. The generator and the formulas of today: built, see above.
2. **Tether** (a greatest distance only; built 2027-01-02, `LiberaConstraintTetherStep`): the link word has two bits for the kind. A point that does not move has no
   entry for its tethers, so a root holds any number of them. It is the link's step with two more rules: it does nothing while the length is at most the rest length, and its sum of
   multipliers never pushes. A few lines, once. What costs more is not a formula: a third kind of link where the GPU's link word has one bit for "bend" today, the
   setting on the node, the package, the help in two languages, a sample, and the tests in three engines.
3. Angle constraints need new formulas over three points, so more lines, and the gathering of a second neighbour on the GPU. Shape matching is an algorithm over a
   group of particles; this way does not make it cheaper, apart from small helpers.


## 3. Stage 2: one IR in the converter

**Built for the GPU (2026-12-30):** `Converter/Ir`, see [effect-ir.md](effect-ir.md), section 2 (2.1 says what each layer answers for), and for the pictures on the same day. The CPU's form follows.

### 3.0 First step: a library of its own (decided 2026-12-27)

The models of a graph, their reading, the IR, the optimiser and the writers become one library that knows no user interface. The editor and the command-line converter call it.
**Built (2026-12-30):** `Converter/Compiler/LiberaFx.Compiler.csproj`. The files stay where they are: all of `Converter/Cpu`, and those of `Editor/` that
`Converter/Compiler/EditorFiles.props` names. `Tools/Test-Solution.py` checks that the library uses .NET alone. The version of its own and the small interface
of the table are not made yet: the editor and the converter still see the internals of the library, and all are released together.

Before, both compiled the same source files again. The library is to be updated without a new version of the tool, so the design has to answer:

| Promise | To be designed |
| --- | --- |
| An older editor calls a newer library | A small interface with a version of its own, and a clear message when the two do not fit |
| The released runtime reads what it writes | The format versions that the caller names; the library writes those or refuses |
| Faster, but the same picture and movement | The comparison of old and new output over all samples, before a library is published |
| It can be undone | The version of the library in each exported file, and the way back to the one before |

Open: how a new library reaches the user, how it is checked before it is loaded, and what it means for node packs (#325), which bring code of their own.

### 3.1 What fits

The GPU side has nearly the right form: `KernelGraph`, a list of typed values without side effects. The CPU's `ProgramIr` also carries records of nodes, ports and
debugging; the pixel compiler had `PixelProgramValues`.

| | In the shared IR? |
| --- | --- |
| Pure values for one particle, point or pixel | Yes. This is the IR |
| Reads of the particle, uniforms, properties, time | Yes, as inputs. Within one evaluation they do not change |
| World Field, Point Set, depth, other particles | Yes, as a call with a name: no pass looks inside, equal calls may be shared |
| Attribute writes, Emit Event | At the end: a list of outputs that name values. Both VMs already work like this |
| Signals, phases, gates, nodes with state | No. They stay CPU steps **between** value regions. A region gets their results as inputs and gives them values |
| Sorting, topology, fluid, constraint solving, `groupshared` | No. Not graphs but algorithms; they stay `.lsl` |
| Root and child Effect Graphs, CPU Render Graphs | They may use the IR's form, but no pass: games change parameters by node |

Each operation carries flags from the one table: works lane by lane, reads outside. (Since #581 no value can fail, so an unread one goes on every target.) No target joins the work of two nodes or gives a node other inputs (#395). So a pass is written once, and three writers (LFXB, LGPK, pixel packet) follow. The **formats do not change**.

### 3.2 What one optimiser finds at once

255 GPU packets of the samples (67 different ones), counted, not timed:

| | Packets | Instructions | Without unread values | ... and reading lanes directly |
| --- | --- | --- | --- | --- |
| Render Graph | 215 | 16,929 | 12,755 | 8,524 |
| Spawn | 20 | 869 | 864 | 791 |
| Update | 20 | 704 | 703 | 646 |
| **All** | 255 | 18,502 | 14,322 (−23 %) | **9,961 (−46 %)** |

- **Unread values:** the converter writes all parts of the standard matrices, also those that no output reads.
- **Reading lanes directly:** 39 % of all instructions are `Component`, which copies one number out of a vector. An operand already names a word and a type, so it can name that
  word itself. The interpreters stay as they are; Core's check must allow a Float that lies inside a vector.
- Each instruction costs reads of the instruction, reads and writes of a buffer, and a choice of operation. Milliseconds are **not known**: there is no GPU timing of the
  VM yet. Nearly all of the gain is in Render Graphs, little in the simulation.
- Constant folding would remove 0.5 % more. Not worth a pass.
- Both follow the rules of #270: no new instructions, no pattern of nodes, the same for every graph. The results keep their bits.

They do not need the shared IR. Written now on the GPU's list of instructions, they move into the IR later.

## 4. Stage 3: a VM for the effect or the project

**Decided 2026-12-23: not planned.** The shared VM is enough, and this comes back only if a measurement shows a very large gain.

**2027-01-01, for the GPU: a trial points to such a gain.** Since then shaders of the third column, straight code, can be written from Pyxis through Vela. On a busy computer they took 3 to 20 times less time than the interpreter for an
Update of 1,000,000 particles ([foundation-2.md](foundation-2.md), the questions of P7). It is measured again in the quiet window, and whether products use them is decided after that. The interpreter stays for the live preview and until
a shader is there. For the CPU nothing changes: see below. The rest of this section is from 2026-12-23.

| | One interpreter (today) | Interpreter with only the operations in use | Straight shader code |
| --- | --- | --- | --- |
| Shaders for the samples | one set | up to one for each combination of features | 56 different programs: 19 Spawn, 20 Update, 17 Render |
| Most in one effect | – | – | 10 |
| First play | one pipeline | one for each set | one for each program |
| Compile | once with the plugin | when the project changes | at every import |
| Change in the editor | at once | at once, if the operation is there; else the full one | the interpreter must stay for this |
| Packages loaded in a running game | work | work only with the full one | Unity and Unreal cannot compile there |
| Consoles, iOS | work | work, compiled with the game | work, compiled with the game |

- **It is not a JIT.** Everything is compiled with the game. But the interpreter never goes away (editor, packages at run time), so straight code means two forms of each
  program and a test that they agree. This is the situation of the written materials.
- The samples use 42 of the 62 instructions. A shorter list of cheap operations gains little by itself. What costs is the heavy features compiled in: World Fields, Point Sets, depth, curl noise. FXC
  needs 31.5 s for `Simulate`, DXC 2.5 s (shader-sdk.md, 6.1).
- **On the CPU** a VM for the project gains nothing: choosing the operation is 1 to 5 % of the time. C++ for each effect, generated ahead of time and compiled with the game, is not built now and not planned.
  It may be considered later, decided by a measurement (user, 2027-01-01): what the platform's compiler gains beyond the choice of the operation is not measured. This is about the CPU only. The VMs stay in any case, and the rules against
  a JIT, against fast paths for patterns of nodes and against one instruction of several nodes hold for every backend.
- Systems with the same program are drawn and simulated together already (#274, #278), and that would go on.

**What a measurement must show.** After section 3.2 is in, on a quiet machine with GPU timestamps, for one small, one middle and one large program of the samples, at 1,000 and 100,000 particles:
(a) today, (b) after 3.2, (c) only the operations in use, (d) straight code. Proposed line:

- (c) is worth it at 20 % less time than (b), because it costs a few shaders.
- (d) is worth it at half the time of (b), **and** at least 0.1 ms in a frame with a normal effect, because it costs a second form of everything.

The nearest relative is the line L for procedural materials: same question, same interpreter style, and its numbers come first. If straight code does not win clearly there, in every pixel, it will
hardly win in a compute shader that runs once for each particle.

## 5. Gain, order, and what is lost if we stop

| Stage | Speed | Upkeep |
| --- | --- | --- |
| 3.2, two GPU passes | GPU: 46 % fewer instructions in the samples; time unknown. CPU: none | the GPU gets what the CPU has |
| 1, operations | None. 91 % of the CPU's value time in the samples is in calls such as World Field (52 %), and a new source does not change them. The risk is a slower kernel | one place for a formula; a new operation is written once; parity tests come from the table. About 600 to 800 lines less (estimate) |
| 2, one IR | None by itself; the next pass helps all three | one of each pass, instead of up to three |
| 3, own VM | GPU: unknown; CPU: none | **worse**: more forms, more shaders |

**Requests, each can land alone:**

1. GPU: remove unread values. Converter only.
2. GPU: read lanes directly. Converter, and Core's check of the packet.
3. GPU timing of the VM, with (a) and (b) above.
4. Stage 1, trial: the form of a definition, the generator, and six operations (Abs, Ceil, Sign, Frac, Saturate, Smoothstep) on both VMs, with bits and milliseconds. **Stop here if a kernel gets slower.**
5. The other pure operations with one formula, group by group; the old bodies go in the same request.
6. The fast functions. `LbFastMath.cpp` loses its body.
7. The pixel program's 24 copies use the shared functions. Only shaders; watch the compile time of FXC.
8. Lerp, Round, Normalize, Length, Ease. The noise of the shaders becomes one file.
9. Stage 2: the IR with the GPU as its first user, then the CPU's particle stages, then the pixel program. The old IR of each goes with its request.

**If we stop after stage 1,** nothing is thrown away: the definitions, the generator and the two passes stay in use. After request 4 alone, six definitions and a small generator would be
the loss. Stopping in the middle of request 9 is the bad place: until the last user has moved there is one IR more than today. So start 9 only with the time to finish it.

## 6. Recommendation and questions

1. **Do requests 1 to 3 now.** They are small, need no decision and are the only speed in this document.
2. **Then the trial of stage 1.** Its value is upkeep: one place for each formula, which is what "never maintain two versions" asks for.
3. **Stage 2 after stage 1**, because the flags of its passes come from the same table.
4. **No stage 3** (section 4; for the GPU open again since the trial of 2027-01-01).

Decided by the user (2026-12-23):

- **A. One formula per operation: yes.** The GPU takes the CPU's formulas. This is a considerable change, so the results need not keep today's bits, on the
  GPU or on the CPU. Once it is in, its results are the reference, and later work must not change them.
- **B. The error rules are the same** (decided again by the user on 2026-12-26, #581; on 2026-12-23 they were to stay different). A wrong
  calculation on the CPU no longer stops the effect. It gives what the GPU gives, and a warning names the node. *Why:* an effect must not vanish
  in a game, and the warning still helps the author. The rules are in the box below.
  | What is wrong | Result, on the CPU and the GPU |
  | --- | --- |
  | A formula gets a number that it does not allow, or one that is not finite, or its result is not finite | 0 in that lane; for a formula of whole vectors, the vector 0 |
  | A division by 0 | 0 in that lane |
  | `+`, `-`, `*`, a division that overflow, and matrices, which are made of them | The infinity stays inside the program, also through moves and Selects. It becomes 0 where a value leaves: an attribute, an output, the input of a node with a state or a Signal |
  | A rotation of only zeros | No rotation (`Core/Shared/Vm/Rotations.lsl`) |
  | A curve read at an endless time; at no number | Its end; its start |
  | A whole number beyond 32 bits | CPU: the nearest one. The GPU's Int nodes are floats and go on, rounded above 16,777,216 |

  An addition has no test of its own on the GPU, because every particle would pay for it in every addition. A stored attribute has one test.
  On the CPU the rules are in `Core/Source/Vm/LbValueRules.h`; it runs only after a loop has found a wrong value, as every loop looked before too.
- **C. Upkeep alone is reason enough for stage 1.** This follows from an older rule of the user: never two versions to maintain.
