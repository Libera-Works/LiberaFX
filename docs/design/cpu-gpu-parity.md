# CPU and GPU particles are the same (#562)

Status: the lists and their test are built (2026-12-26). Sections 3 and 4 are a design (accepted, see "Choices"); nothing of them is built. Numbers of lines in them are estimates.

**The principle (user, 2026-12-26):** the only difference between CPU and GPU particles is that Signals are free on the CPU. Every basic
feature works on both; that is why the code is generated from shared files. Changing a particle card from one to the other should be easy.

## 1. What differs

Section 5 has the lists. `--particle-parity` makes them from the definitions and fails when something is on one side only and has no
line in `Tests/Fixtures/ParticleParity/particle-parity.json`, and also when a line is no longer needed. After a change: `--particle-parity write`.
`--list` shows what it found. "Stage" are the nodes of Spawn and Update; on the GPU a module or a Graph Group in a kernel takes them, and
the kernel itself has its own operators ("kernel").

**How much an effect notices.** Of the 354 CPU particles in the projects of this repository, one sends Signals or values out. The nodes
that the others use and a GPU stage does not take: Integrate Motion (258 particles), Emit from Shape (141), Point Set reads (54), Spawn Index (42), World Field
(37), Curl Noise (31), inputs (19), Set Material and Collide Plane (15 each), Spring (12). With the kernel's operators and the nine items below, 353 of the 354 have every node they need.
This counts nodes; no effect was changed over and compared.

### What the definitions do not show

Read in the code, not tried in an engine.

| What | GPU today | Where | Needs | Item |
| --- | --- | --- | --- | --- |
| Full buffer | New particles take the oldest slots; the CPU drops the new ones | limit `gpu-particle-capacity` in `Limits.json` | S, shader | choice 14 |
| Warm-up | GPU particles start at the beginning | `LbSpawnableHostAdvance.cpp:198` | L, all engines | 7 |
| Ribbon | Width and Tint take no wire | `RibbonRendererCompiler.cs:532` | M, shader | 6 |
| Ribbon | Points have no velocity, rotation or attributes of the author | `GpuRenderGraph.cs:616` | M, shader | 6 |
| Ribbon | Links to a material only for Custom0 to Custom2 | `ParticleMaterialBindings.cs:54` | S, after #225 | 6 |
| Render Particle ID | An error, though the kernels know it | `GpuRenderGraph.cs:479` | S, shader | 5 |
| First Update | **Done** 2026-12-26: a new particle has a step of 0 there on both; the GPU had a whole one. In the Spawn stage the GPU still has the whole step as Delta Time, the CPU 0 | `GpuParticle.lsl` | S, shader | done |
| Birth by a Delay that ends on a step | The GPU particle is born one step earlier. The CPU is right, the GPU follows (decided 2026-12-26) | the emission of a GPU particle | S | before #562 is closed |
| Life of a whole number of steps | **Done** 2026-12-26: a particle ends in the step that ends within 1/20 of the present step of its Lifetime, on both. Before, of the lives of 1 to 600 steps at 60 steps a second, 317 on the CPU and 210 on the GPU lasted one step too long, and they differed in 307 (calculated). The rounding of the GPU's age stays below 1/20 step for lives up to 60 s at 24, 30 and 60 steps a second and up to 30 s at 120; a longer life can still end one step apart. A birth has a step of 0 and never ends early. Delay, Life Time, loops and the end of an effect need no such rule: they count whole ticks (`LbTicks.h`), on the CPU for both | `GpuParticle.lsl`, `LbCpuParticlesInternal.h` (`System::over`) | S, shader | done |
| Division of whole numbers | **Done** 2026-12-26: on the graphics cards here (one built in, one not) 82,891 of 262,144 quotients that are whole numbers came out just below, so Floor and Frac after them were wrong. Now all are whole. Modulo does not divide (it works on the bits), so it did not need this | `GpuSupport.lsl` | S, shader | done |
| Lifetime that no kernel writes | **Done** 2026-12-26: 2 s on both; the GPU had 1 s. All 73 programs with a Spawn kernel in this repository, past assets included, write a Lifetime. A project does not say which build saved it last, so where a Lifetime is missing the conversion cannot tell whether 1 or 2 seconds were meant: it writes nothing, and its report asks the author to look | `GpuLifetimeBound.DefaultLifetime` | S, shader | done |
| Particle ID | **Done** 2026-12-26: the number of the birth from 1 on both. Spawn stores it (4 bytes a particle, a whole number) only when a later kernel reads it. Only the Float of the pin is rounded past 16,777,216, as on the CPU. The slot is a pin of its own, **Slot**; in files it still has the name `particleId`, which the conversion of old projects changes | `GpuBirthNumber.cs` | S, shader | done |
| Read Particle By ID | The operators Read By ID and Exists By ID compiled, but no shader has code for them. Since 2026-12-26 the compiler refuses them with a reason. They need the particles as they were before the step | `Operations.json`, `withoutInstruction` | M, shader, all engines | 4b |
| Emit from Shape | A setting of the Spawn step, without Normal and Location | `Model.cs`, `GpuSpawnShapeSettings` | M | 9 |
| Vertex Animation on a model | An error | `GpuProgramDelivery.cs:870` | planned in `docs/design/vat-model.md`, section 3 (work of #351) | #351 |
| Matrix pin of a Constraint Shape | An error | `CpuParticleCompilation.Constraints.cs:168` | M | later |
| Topology | Neighbour rules and Custom Topology up to 8192 particles; 2 million trail points | `TopologyLayer.cs:520` | L, shader | later |
| Particles as a Point Set | No Weight, Point Attributes, Sort or Merge Distance | `GpuPointSetSources.cs:136` | L | later |
| Count of all events | The CPU cannot read it for GPU events | `PointSetCountBinding.cs:37` | M | later |
| Event Points as a spawn | Not together with Surface Edges | `GpuProgramDelivery.cs:640` | M | later |
| Line Velocity Field | Cannot read lines of GPU particles | `PointSetTable.cs:643` | M | later |
| Spray, Scene Depth Field | Here the CPU is the side without it | `PointSetTable.cs:684`, `WorldFieldTable.cs:108` | M, 2 to 3 frames late | later |
| "Stay" in a Spawnable Group | GPU particles go with the instance | [particle-stay.md](particle-stay.md) | M | later |
| Renderers of a project | Not for GPU particles | `GpuRenderGraph.cs:66` | L | later |

The same on both: rate, burst, Spawn per Unit Distance and the Emission graph, births spread over the step, Quality and LOD, Finish State, seeds, sort modes,
soft particles, When life ends, time scale and fixed steps.

### Known limits of World Fields

The CPU reads a field in 64-bit numbers, the GPU in 32-bit ones. What pushes a particle falls to 0 at the limit of the field, so rounding does not show there. These can differ for a single particle, or for one step, and stay as they are (2026-12-26):

- **Inside** and **Count** of a field, for a particle exactly on the border.
- Which of two equally strong fields wins under Strongest or Weakest, for a particle exactly half way between them.
- **Direction** and **Nearest** of a Blend, which change over at a weight of 0.5: with an animated weight they can do so one step apart.
- Near the centre of an explosion a last bit grows, so single particles can take another way. The whole looks the same.

What an author sets to round numbers is decided once, on the CPU: when a field begins and ends, and whether it pushes in a band ([field-kinds.md](field-kinds.md)).

### Where a CPU particle stops the effect and a GPU particle goes on

A list only (coordinator, 2026-12-26): nothing of it is changed yet. A CPU node that finds a value it does not allow ends the step with an error, and
the effect stops. A GPU particle takes the value in the last column. Read in the code; the first row is settled.

| Node | What stops the CPU | GPU |
| --- | --- | --- |
| Quaternion Axis Angle | (was: an axis of 0) **now no rotation on both**, and the card says so when the axis is set to 0 by hand | no rotation |
| Quaternion Normalize, To Euler, Rotate Vector, Slerp | a quaternion of 0 | no rotation |
| Quaternion Inverse | a quaternion of 0, or one so small that the inverse is too large | no rotation; the second is not finite |
| Int Add, Subtract, Multiply; Float to Int | a result outside of 32 bits | goes on, rounded above 16,777,216 |
| Int Divide | a divisor of 0 | 0, the rule of a division |
| Divide, Mod, Floor with a step, Inverse Lerp, Remap | a divisor, a step or a range of 0 | 0 |
| Smoothstep | both edges the same | 0 |
| Square Root; Log, Log10 | a number below 0; 0 or below | 0 |
| Every node of numbers, the fast ones too | a result that is not finite | 0 |
| Noise | a Seed that is not a whole number from 0 to 4,294,967,295 | a Seed has to be a number there, not a computed value |
| Random Int | a limit that is not a whole number of 32 bits | no such node yet (item 9) |
| Set Life | below 0 | the particle ends |
| Set Age | below 0 | 0 |
| Set Size | below 0 | stays as it is |
| Normalized Age | a life of 0 | the particle ended before |
| Emit from Shape: Sphere, Box, Circle | a radius or an extent below 0 | goes on: the shape is mirrored |
| Find Neighbours | a radius that is not above 0, a limit that is not a whole number | other node (Neighbour rules) |
| Point Set Sample | a stream or a duration that is not allowed | checked when the effect is made |

## 2. The plan

S: under about 150 lines, M: under about 600, L: more. All nine before the RC (agreed 2026-12-26). Vertex Animation is work of #351.

| Item | What | Size | Shader | Package |
| --- | --- | --- | --- | --- |
| 1 | Nodes that only miss a row in the translation; noise in modules; F-Curve in the Render Graph | **done** 2026-12-26 | no | no |
| 2 | Quaternion and matrix nodes, made of the operators that are there | **done** 2026-12-26 | no | no |
| 3 | Inputs from the Effect Graph; Rate, ages and phase on the same way (#561, section 3) | L | yes | yes |
| 4 | Collision, Compare, Integrate Motion, Spring, Arrive, Point Sets, World Field and named attributes in modules | **done** 2026-12-26 | no | no |
| 4b | Variables, Collide Scene Depth and Read Particle By ID in modules | M | yes | no |
| 5 | Render Graph: noise, random numbers, Delta Time, ages, ID (with #479) | M | yes | yes |
| 6 | Ribbon: Width and Tint, attributes and velocity of points | M to L | yes | perhaps |
| 7 | Warm-up | L | no | no |
| 8 | Light Renderer for GPU particles | L | yes | yes |
| 9 | Random Int; Emit from Shape with Normal and Location | M | yes | no |

Emit from Shape is in 141 of the 354 CPU particles, so its part of item 9 comes before items 6 to 8. Integrate Motion is in 258; it came
with item 4. #361 as it is planned takes no line of the group "another name" away; section 4 does.

Whole numbers are Floats on the GPU (item 1): there is no operator that makes an Int of a Float, and a new one would be a shader change. They are exact up to 16,777,216.

Rotations are made of operators too (item 2): sines and arc tangents are those of the GPU, so results agree within 2e-5 and a quarter turn is not
exact to the last bit. A 3x3 or 3x4 matrix is inverted by its nine numbers, a 4x4 by all sixteen, with the limits of the CPU.

**One source for the rotations** (coordinator, 2026-12-26). `Core/Shared/Vm/Rotations.lsl` has the formulas of the quaternion nodes, of the rotation in
Transform and of the inverse of a 4x4 matrix. `Tools/Write-Rotations.py` (about 180 lines) makes the CPU's C++ of it and, for the GPU, the list of operators that the
converter puts into a program; so there is no new operator, and shaders and packages stay as they are. The quaternions stood in three places before, and two of
them had other limits. Now there is one of each:

| Limit | Value | Before |
| --- | --- | --- |
| Slerp blends in a straight line above this dot product | 0.9995 | 0.9995 in the nodes, 1 - 2^-12 in `LbTypedRotation.cpp` |
| To Euler: below this cosine of the pitch, roll is 0 and yaw has the whole turn | 2^-12, as Decompose Transform | 1e-10 in the nodes, 2^-12 in `LbTypedRotation.cpp` |

Compared with the C++ before, 200,000 random inputs for each formula: the nodes give equal numbers but for To Euler near the limit (14), Axis Angle at
an exact quarter turn (0 instead of 1e-16) and the sign of a zero in Transform, From Euler and the inverse of a 4x4 matrix. Five operations of the VM table
(Inverse, To Euler, Axis Angle, Slerp, Rotate Vector) differ in the last bits, at most 1.4e-5 of the value; no converter writes them into an effect. The
recorded digest of the operations (`LbMathDeterminism.cpp`) is new for that reason.

Not in it: Decompose Transform, which is an operator of the GPU, so one text for both would change shaders; and Quaternion To Matrix in a Render Graph,
which `GraphMatrixLowering` makes of vector nodes (#156). `--kernel-groups` compares every node of both kinds with the CPU's value.

## 3. Inputs of a GPU particle (#561)

The Owner Discontinuity already goes this way: the Effect Graph computes values, Core records them for each fixed step
(`watchFixedStepValue`), and the engine writes them into the FieldMappings rows of the instance. Inputs become more rows of the same buffer.

- **Same frame, same step.** A CPU particle samples its inputs once per step; the recorded values are those of the same step.
- **Per instance.** Every slot of a batch has its own FieldMappings rows, so instances with other values stay in one batch
  (`gpu-children.md`). The program knows its number of rows, and a batch has one program. Row 7.x of the Instances rows already gives the
  first row of a slot, so the shader needs no other stride.
- **Spawnable Groups and Effect nodes** compute their graph per instance. Nothing more is needed.
- **In the kernel** an input is a Read Uniform with a number from 128 up: row 35 + n. No new instruction and no change of the instruction's form.
- **In the package** the render configuration gets `gpuInputs`: name, type, row and the ids of the values, beside `gpuDiscontinuity`.
- **Engines.** Unreal, Unity and Godot each fill the rows where they fill the Emitter Delta rows. Core gives the finished rows of a
  step, so that an engine of one's own copies bytes and knows no types.
- **Rate, Effect Age, Instance Age and phase** are inputs that the converter adds when a kernel reads them. No engine knows of them.

About 1,100 lines with tests: Core 150, converter 250, engines 80 each, editor 150, tests 300. It touches the buffers near #225 and #394 but not the particle record.

| | Choice | Recommendation |
| --- | --- | --- |
| 1 | Where the values are | **More FieldMappings rows.** A buffer of their own costs every engine a binding and an upload per system. |
| 2 | Types | **Those of a CPU input, and Vector2, Int, Enum and Matrix on both sides.** Matrix takes 4 rows, all others one. Int and Bool go as bits. |
| 3 | Limit | **64 rows** (1 KiB per instance and step), checked when the effect is converted; the error names the card. It is a guard, not a budget. |
| 4 | Who packs the rows | **Core**, once. Three engines that pack are three chances for a difference. |
| 5 | Inputs in a Render Graph | **Not in this step.** A CPU Render Graph has none either; an attribute carries the value. If it comes, then for both. |
| 6 | Order | **Before section 4.** It is needed in both ways of doing that. |

The test: one effect as CPU and as GPU particle, three instances with different values that change in every step, at 30 and 144 frames a second; positions are compared.

## 4. One Particle card: "Runs on: CPU / GPU"

### Two ways

**A: one graph.** A particle has one Spawn graph, one Update graph and one Render Graph per card. The converter makes VM code or kernels
of them. A switch changes one value.
**B: two saved forms.** One entry in the lists, but the file has a CPU Particle or a GPU Particle as today, and a switch converts.

| | A | B |
| --- | --- | --- |
| A switch loses | Nothing, there and back | What the other form has no word for: names of nodes, layout, text of a kernel, Signals |
| Undo | One value | A replaced card with everything in it |
| New code | About 1,800 lines: lowering of a whole stage 600, reading old kernels 500, card and lists 400, tests 300 | About 2,500: a converter each way, a report of what is lost, tests for both, card and lists |
| Code that can go | About 4,000 of the 6,800 lines of the kernel workspace; its fluid part stays. 25 kernel operators with names of their own | None |
| Package, shader, C ABI | No change | No change |
| Project format | Changes: `gpuState` of a particle goes | No change |
| Gaps like those of section 5 | Cannot come back: there is one list of nodes | The test has to hold them off forever |
| Risk | High in one place: the order of writes (below) | Many small ones, and they stay |

**The facts speak for A.** The way from ordinary nodes to a kernel exists: a Graph Group in a kernel is lowered by `GpuKernelGroups` with the
table of the GPU Render Graph, and 54 standard modules run on both that way. A stage is such a group whose outputs are the attributes. And B is
no cheaper first step: its converter from CPU to GPU is A's lowering, and its converter back is what A needs once for old files.

**So only the face of B comes first** (one entry in the lists), not its converters.

**What is hard in A.** Order. A CPU stage runs writes along a chain of Signals from the Stage Event: Set Attribute, collision, Spring, Follow
Curve, Set Variable. A kernel computes values and writes them at the end. The lowering has to follow the chain and give each later
reader the written value. A chain that starts at the Stage Event and has no other source can be followed when converting. An event from Compare
becomes a condition. Everything else (Signal Input, latches, counters) is a real Signal and does not run on the GPU.

**What the kernel workspace becomes.** For particles a view of the finished kernel, to read: the text and the operators, for measuring and for
finding errors. Fluids keep their workspace. Writing kernels as text would go for particles (choice 9).

**Old projects.** 41 of the 228 projects here have GPU particles or fluids, with 73 programs. A program is read once and becomes nodes: 40 operators
are in use, and each has a node or needs one from items 1 to 5. The Random operator must give the same numbers as before, or an old effect looks different; a test compares both forms of all 73.
Packages that are already exported do not change.

### What an author sees

**While editing (user, 2026-12-26).** The lists and the search inside a Particle card offer only nodes that run where the card runs; the card
above tells it. Signal nodes are not offered on a GPU card, so nobody can build something that does not run. "Kept but not running" exists only after a switch or a paste, for nodes that were there before. They are shown as not running and never deleted.

| Where | What happens on a GPU card |
| --- | --- |
| Node List, Space, right click | Only nodes that run (`NodeAvailability` by place does this today for other places) |
| Wire dropped on empty space | The same list, narrowed to the type. A Signal wire cannot begin there, because nothing offered has a Signal pin |
| Paste, duplicate | Nodes that do not run are kept and shown as not running; the status line names them. Duplicate makes no exception |
| Signal pins of the card | Hidden when nothing is wired. After a switch a wired pin stays, grey, with its wire and the reason |
| Switch | Before it, the names of what will not run, with "Switch" and "Cancel". One undo step |
| Diagnostics | One line for each node that does not run, with its name; a click goes there |
| MCP | Adding such a node is refused, and the answer names the node, the place and the reason. The switch answers with a list `notRunning` |

**A node that does not run stops only its Signal chain**, and the rest of the effect plays: a warning. A node whose *value* is needed and has no
GPU form is an error at that node, as today, because any number put in its place would be a wrong picture.

**Modules and Graph Groups** (recommended by the coordinator 2026-12-26 after a question of the user, not confirmed). A shared group has no parent that says CPU or GPU, so it carries the answer: **Runs on: CPU and GPU / CPU only / GPU only**.

- It is worked out from the nodes inside and never set by hand; `GroupPlaces.Problem` finds the first node that limits it today and has to give all of them. A group in a group takes the narrower of both.
- It stands on the card, in the lists and in the Inspector, and names the nodes that limit it. MCP returns it as `runsOn` with `limitedBy`.
- Inside a shared module every node is offered. The header changes at once when a node narrows it, and names that node.
- A GPU card's lists leave a CPU-only module out. A diagnostic comes only when a module in use becomes narrower, after a switch, or after a paste.
- `--particle-parity` compares the bundled modules already: one that is CPU only needs a line.
- Today the Inspector lets an author narrow the places of a group by hand ("Usable in", #360). Spawn, Update and Render Graph may stay there; CPU and GPU must not, or the header says one thing and the list another.

### Choices

The coordinator took all 16 as recommended on 2026-12-26; whether steps d to f come depends on the trial of d.

| | Choice | Recommendation |
| --- | --- | --- |
| 7 | A or B | **A**, in the steps below. |
| 8 | Signal pins of nodes that run on both (Set Attribute, Attributes Output, Spring, collision) | **No pin on a GPU card; the node runs in every step.** A Bool pin "Condition" on both sides says when. Without this, "no Signal nodes" would also take away every node that writes. |
| 9 | Kernels written as text | **To read only for particles.** Of the operators only Remap, Distance and Scene Depth have no node of the same meaning; they get one. |
| 10 | Which card is new | **CPU.** It runs everywhere and can do everything. |
| 11 | A group that belongs to one card and is not shared | **Offers by its parent**, as today: it has one. "Every node is offered" is for shared modules. |
| 12 | Capacity | **One value that stays in a switch.** A new card has 1024. The card of a CPU particle shows the cost of a large number and refuses nothing. |
| 13 | A renderer without GPU particles | **A setting on the card: "Without GPU particles: nothing (today) / on the CPU, at most N".** A makes it possible, because both codes come from one graph. The package then has both codes. After the RC; the default stays nothing, because a silent change from 100,000 to 1,000 particles is another effect. |
| 14 | A full buffer | **Both drop the new particle.** On the GPU a birth checks whether its slot still lives. Otherwise a switch changes the picture of every effect that fills up. |
| 15 | Random numbers | **The same by contract.** Both draw from the seed of the particle, and a switch keeps seed and ids of nodes. The last bits of Sin, Pow and noise may differ (`one-vm-source.md`), so long chaotic paths drift apart. |
| 16 | Undo | **One step**, for A by itself. |

### Steps, each lands alone

| | Step | Lines | Before the RC |
| --- | --- | --- | --- |
| a | Items 1, 2 and 4: a module can do what a kernel can | 900 | yes |
| b | One entry "Particle" in the lists, with "Runs on" for a new card; "Runs on" of modules | 400 | yes |
| c | #561, section 3 | 1,100 | yes |
| d | Lowering of a whole stage, behind a test: each CPU sample that can runs as GPU and is compared | 900 | yes |
| e | The switch on the card; lists, not-running state, MCP | 500 | yes |
| f | Old programs become nodes; `gpuState` of particles goes; MCP tools for kernels become the ordinary graph tools | 800 | **yes: it changes the project format** |
| g | The kernel workspace becomes a view to read | -3,500 | can follow |
| h | Playing on the CPU without GPU particles (13) | 400 | can follow |

**The risk of the order:** if d is not good enough before the RC, f cannot come, and the project format of the RC has two forms. Then a to c are still
worth having, and the project format would have to change after the RC. So d should start early; its test tells within days whether A holds.

## 5. The lists

<!-- particle-parity:begin -->

| What | Same | Another name | Gap | Signals | Other reason |
| --- | --- | --- | --- | --- | --- |
| Nodes in Spawn and Update | 152 | 10 | 16 | 11 | 12 |
| Operators of a kernel | 55 | 25 | 1 | 0 | 0 |
| Nodes in a Render Graph | 135 | 0 | 13 | 0 | 4 |
| Render Particle of a sprite | 11 | 0 | 1 | 0 | 0 |
| Attributes of a particle | 8 | 14 | 1 | 0 | 0 |
| Values of the emitter and the step | 5 | 14 | 1 | 0 | 1 |
| Types of a custom attribute | 5 | 0 | 3 | 0 | 1 |
| Renderer cards | 5 | 0 | 1 | 0 | 0 |
| Settings, pins and Render Outputs of the cards that both have | 121 | 5 | 1 | 0 | 5 |
| Settings and pins of the particle card | 11 | 10 | 0 | 1 | 4 |
| Standard modules | 70 | 0 | 0 | 0 | 1 |
| **Together** | 578 | 78 | 38 | 12 | 28 |

### Item 3: Inputs from the Effect Graph, ages and phase (#561)

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| stage | `CpuParticleInputFloat` | CPU | Particle Input of every type: a GPU particle has no inputs from the Effect Graph. A Signal stays on the CPU. |
| stage | `CurrentPhase`, `EnumBranchTime`, `PhaseTime` | CPU | The kernels do not know the phase. |
| stage | `EffectAge`, `InstanceAge`, `InstanceNormalizedAge` | CPU | The kernels get the time of the emitter only. |
| emitter | `rate` | CPU | Rate changes while the effect plays. |

### Item 4: What a kernel has, in modules too

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| stage | `CollideSceneDepth` | CPU | The kernel operators Collide (Scene Depth) and Scene Depth. Not in a module. |
| stage | `CpuParticleReadById` | CPU | No shader has code for the kernel operators Read By ID and Exists By ID; the compiler refuses them. |
| stage | `PointSetCurveFollow` | CPU | It moves the particle after a Signal. Sample Curve and Particle Age give the place; a kernel ends a particle with Lifetime 0. |
| stage | `PreviousValue`, `ReadVariable`, `SetVariable`, `Variable` | CPU | The kernel operators Variable, Read Variable and Set Variable. Not in a module. |

### Item 5: Noise, random numbers and times in the Render Graph (#479)

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| render | `CurlNoise`, `Fbm`, `GradientNoise`, `Turbulence` | CPU | The Render Graph on the GPU has no noise. |
| render | `DeltaTime`, `EffectAge`, `InstanceAge`, `InstanceNormalizedAge` | CPU | The Render Graph on the GPU knows Time only. |
| render | `RandomFloat`, `RandomInSphere`, `RandomInt`, `RandomUnitSphere`, `RandomVector3` | CPU | The Render Graph on the GPU has no random numbers. |
| renderParticle | `id` | CPU | The kernels know the ID, the Render Graph on the GPU does not get it. |

### Item 6: Ribbons

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| setting | `Ribbon.exposureCompensation` | GPU | Only a GPU ribbon can be made brighter on its card. |

### Item 8: Light Renderer

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| card | `Light` | CPU | GPU particles have no Light Renderer. |

### Item 9: Random Int and Emit from Shape

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| stage | `EmitFromShape` | CPU | A setting of the Spawn step does the place, but gives no Normal and no Location. |
| stage | `RandomInt` | CPU | The number is another one than Random with Floor: the CPU rejects words to stay fair. |

### After the RC

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| stage | `CpuParticleDeltaPosition` | CPU | No kernel has the movement of the particle in this step. |
| stage | `CpuParticleNeighbors` | CPU | The solver has a grid of neighbours on the GPU, but no kernel can read it. |
| stage | `CpuParticlePathPosition` | CPU | No kernel knows the place of a particle in its birth order. Marked experimental on the CPU. |
| stage | `LoopClock` | CPU | Its values are arithmetic on an age; its three events are Signals. |
| stage | `PointSet` | CPU | A kernel names its Point Set; a wire cannot choose one while the effect plays. |
| kernel | `SceneDepth` | GPU | A CPU stage can collide with the depth of the scene but cannot read it. |
| attribute | `location` | CPU | A GPU attribute has no type Location. A FloatX4 holds the same four numbers. |
| type | `Int`, `Quaternion`, `UInt` | GPU | A CPU attribute is a number, a vector, a color or a Bool. A FloatX4 holds a quaternion. |

### The other side has it under another name or as a setting

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| stage | `CpuParticleAttributesOutput` | CPU | The kernel writes each attribute; the frame of the stage writes several at once. |
| stage | `CpuParticleEmitEvent` | CPU | The kernel operator Emit Event, with a condition where this one has a Signal. |
| stage | `CpuParticleMove` | CPU | The modules Euler Velocity Step and Euler Position Step, which work on both. |
| stage | `CpuParticleSetAttribute` | CPU | The kernel writes an attribute by its name. |
| stage | `CpuParticleSetMaterial` | CPU | The links from an attribute to a material parameter on the renderer. |
| kernel | `Arrive`, `ArriveColor`, `ArriveProgress` | GPU | The node Arrive. |
| kernel | `Choose` | GPU | Select with a Bool. |
| kernel | `CollideShape` | GPU | Collide Plane, Sphere and Box. |
| kernel | `Component` | GPU | The Break nodes. |
| kernel | `Constant` | GPU | The value nodes. |
| kernel | `Distance` | GPU | Subtract and Length. |
| kernel | `EaseSpeeds` | GPU | Ease with Speeds. |
| kernel | `EmitEvent` | GPU | The node Emit Event. |
| kernel | `FCurve` | GPU | The F-Curve nodes. |
| kernel | `GradientNoise3D` | GPU | Gradient Noise. |
| kernel | `GreaterThan`, `LessThan` | GPU | Compare. |
| kernel | `Group`, `GroupOutput` | GPU | Graph Group. |
| kernel | `Random` | GPU | The Random nodes. |
| kernel | `ReadAttribute` | GPU | Particle Stage Input and Read Attribute. |
| kernel | `ReadAttributeById`, `ReadParticleFound` | GPU | Read by ID. |
| kernel | `ReadUniform` | GPU | Emitter State Input, Delta Time, Time. |
| kernel | `Remap` | GPU | Inverse Lerp and Lerp. |
| kernel | `SceneCollide` | GPU | Collide Scene Depth. |
| kernel | `Spring` | GPU | The node Spring. |
| kernel | `WorldField` | GPU | The node World Field. |
| attribute | `alive` | GPU | The node Kill, or Life. |
| attribute | `custom0`, `custom1`, `custom2` | GPU | Attributes with a name. They go when the layout of the particle is free (#225). |
| attribute | `home`, `invMass`, `orientation`, `restScale`, `sourceColor`, `target`, `targetColor`, `tension` | CPU | An attribute that the author adds under this name. Home and Source Color are then filled at birth. |
| attribute | `id`, `stepDelta` | CPU | Read Uniform, Particle ID and Delta Time. |
| emitter | `birthNumber` | GPU | Particle ID: the node, and the pin ID of Particle Stage Input. |
| emitter | `deltaTime` | GPU | Particle Stage Input, Step Delta. |
| emitter | `discontinuity`, `discontinuityDeltaMatrix`, `discontinuityDistance`, `discontinuityKind`, `discontinuityOffset` | GPU | A particle input of a CPU particle takes the values of the node Owner Discontinuity. |
| emitter | `emitterDeltaPosition` | GPU | The position of Delta Matrix. |
| emitter | `emitterPosition` | GPU | The position of Matrix. |
| emitter | `finishProgress`, `isFinishing`, `timeSinceFinish` | GPU | The node Finish State. |
| emitter | `qualityTier` | GPU | The node Quality Tier. |
| emitter | `spawnIndex` | GPU | The node Spawn Index. |
| setting | `Sprite.compositionData`, `Sprite.spriteData`, `Sprite.spriteLibrary`, `Sprite.topologyId` | CPU | In the state of the GPU particle card. |
| setting | `Sprite.drawScale` | CPU | Size Scale in the state of the GPU particle card. |
| particle | `particle pin discontinuityDelta`, `particle pin discontinuityDistance`, `particle pin discontinuityHappened`, `particle pin discontinuityKind`, `particle pin discontinuityOffset` | GPU | A particle input takes the values of Owner Discontinuity. |
| particle | `particle.attributes`, `particle.burst`, `particle.capacity`, `particle.rate`, `particle.seed` | CPU | In the state of the GPU particle card. |

### Different on purpose: Signals

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| stage | `Branch` | CPU | Sends a Signal to True or False. Select with a Bool works on both. |
| stage | `CpuParticleOutputFloat` | CPU | Particle Output of every type: Signals go out of CPU particles only, and an output value goes with its Signal. |
| stage | `CpuParticleStageEvent` | CPU | Signals go into and out of CPU particles only, and an output value goes with its Signal. |
| stage | `ForceCurrent`, `ForceEffect` | CPU | A Signal that ends the effect. |
| stage | `Sequence`, `Signal`, `SignalAnd`, `SignalCaptureVector4`, `SignalOr`, `SignalToNumber` | CPU | A Signal inside a stage. In a kernel a condition does this. |
| particle | `particle.queueCapacity` | CPU | The queue of the Signals. |

### Different for another reason

| Where | What | Only on | Why |
| --- | --- | --- | --- |
| stage | `DebugModel`, `DebugText` | CPU | Pictures for the editor, drawn from values that are on the CPU. An export has none. |
| stage | `EmitterRate` | CPU | It belongs into Emission, and GPU particles have the same Emission graph. |
| stage | `EngineMaterial`, `EngineModel`, `EngineTexture`, `ProceduralMaterial`, `ProceduralModel`, `ProceduralTexture`, `RibbonPointHistory`, `RibbonPointList`, `VertexAnimation` | CPU | A resource for a renderer. Nothing in a stage takes it. |
| render | `CurrentPhase`, `EnumBranchTime`, `PhaseTime` | CPU | Always Start and 0 in a Render Graph on the CPU too. |
| render | `EmitterRate` | CPU | It belongs into Emission. |
| emitter | `particleId` | GPU | The slot in the buffer of the graphics card, from 0 and used again. A CPU particle has none. |
| type | `Matrix` | GPU | Not a type an author can give an attribute. |
| setting | `Decal.flowId`, `Metaball.flowId`, `Model.flowId`, `Sprite.flowId` | GPU | Ties the card to its step in the kernel workspace. |
| setting | `Decal.particleMaterialBindings` | GPU | Nothing reads it: a Decal takes no Procedural Material. It can go. |
| particle | `particle pin emitterPosition` | GPU | An old pin. A wire to it is an error, and the place of the card does the same. |
| particle | `particle.fieldCell` | GPU | The cell size of a particle that writes a Field on the GPU; the CPU needs none. |
| particle | `particle.gpuState` | GPU | The kernels and settings of the GPU particle card. |
| particle | `particle.liberafxCpuSpriteTopology` | CPU | Kept for the picture of the editor. |
| module | `Sphere Glow Texture` | CPU | Not made for a stage. |

<!-- particle-parity:end -->
