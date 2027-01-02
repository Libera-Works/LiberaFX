# A node is its definition (#648, with the rest of #574)

Status: design of 2027-01-01 with the decisions of the user (section 9); steps, count and places in the code brought up to `bfbe5704ef` on 2027-01-02. Built: see section 7. Places are given as `file:line`.
Numbers are marked. **Counted**: from the source, section 10 says how. **Measured**: by somebody, with the place where it is written. **Guessed**: an estimate. The lines of the steps in section 7 are guessed.

**Two points in the text of #648 no longer hold (user, 2027-01-01).** The tool does not have to start without the standard nodes, so there is no such test. And nobody draws a line between basic calculations that stay in the body and others:
the compiler counts on all standard nodes and may place them by name (section 3.3). The proof that a node is its definition is a **user's pack** that does what a standard node does (section 8).

## The aim

**Whoever makes an effect or a node never needs to write Vela.** They wire nodes, or write a Code node or a formula. All of that is Carina, and Pyxis makes it run well on every target. Vela stays the language of LIBERA FX itself, and of
whoever builds an engine of their own.

Above that stands one rule: **one node keeps its own instructions.** No pass and no target makes one instruction of several nodes, also not of nodes that came out of a group or a definition. So "runs well" means the passes of section
4.2 and the shader that is written from Pyxis, and never such joining.

## In short

- **The goal is: one addition in one place.** A node is its definition: pins, texts, roles and content. The tool and the compiler count on the standard nodes, which ship with them and are always loaded. Nobody plans a tool without them.
- **The thesis was: every lowering on the graph is the content of a node, written in C#. It is right for less than a third.** Of 59 lowerings with 8,670 lines, 20 with 2,442 lines are content, 7 of them in part. The other 39 with about 6,230
  lines are work of the compiler: matrices at borders, places of effects, groups, variables (counted, section 2).
- **Content is not what makes an addition touch 7 to 15 files.** It was one or two files each time. The others are lists of names: "these nodes read a Point Set", "these are replaced". So the roles give more than the content.
- **Content is put in place once**, at one point that every target but pictures passes, before random numbers, stages and kernels (section 3.2).
- **No number in a box gets slower to change** (section 3.2).
- **Content takes away most reasons to write a shader function or a DLL** (section 4.1). Shader functions leave the node packs, once two things are proven.
- **The early trial with three nodes is done: the same instructions in another order** (section 7.1). So the place is right, and bytes are no proof for the CPU and for kernels; the instructions are.

## 1. Who knows a node by name

Counted on `bfbe5704ef`, in `Editor` and `Converter`, without tests, samples and generated files: **4,760 places in 362 files** name a node; with the operators of the GPU 5,651 in 395. #648 said 317 files with about 50,000 lines; that was the
length of the files. Each file has one class, by the larger files that were read and by the names in the small ones.

| Why | Files | Places | What takes its place |
| --- | --- | --- | --- |
| **Lists of ids** | 5 | 1,080 | the definition files, which hold id and kind (step 2) |
| **Which operation a node is** | 23 | 925, 370 of them operators | the catalogue (`Operations.json`) names the nodes of an operation once (step 7) |
| **Content of a node, in C#** | 19 | 460 | Carina in the definition (step 6) |
| **A step of the compiler** | 43 | 368 | stays. It may place standard nodes by name |
| **A domain** (Fields, Point Sets, topology, pictures, models, emission) | 59 | 681 | its table stays, as Core plays its rows; what asks for a role asks the definition |
| **The body asks what a node is** | 112 | 838 | the compiler's own cards stay (507); the rest becomes a role (section 1.1) |
| **A screen of the editor, an AI tool** | 64 | 455 | the same roles; the kind of the value's editor; a size |
| **Carina** | 18 | 123 | almost all own cards and signs; stays |
| **What a new card begins with** | 21 | 251 | stays |
| **Operators of the GPU and their handlers** | 31 | 470 | a handler stays; a list of operators in the body becomes a field of the operator (step 7) |

1,288 of the places in the last six rows name one of the compiler's own cards (section 3.3). Without those, and without an operator in the file of its own handler, **3,605 places in 254 files** are left: that is what the limit of step 1 counts.
After step 5a the limit is 2,523 places in 209 files; after 7a 2,432 in 208; after 7b 2,423 in 208; after 4d 2,400 in 208.
No role fits 92 places in 33 files: steps that place maths nodes, the card of a curve (ask "has a curve"), pictures by `"Image" + name` (ask for the operator), the preview's text.

### 1.1 The roles

A role says what a node **is to others**, never how it works. A word is added only when two places ask for it, or one place lists several nodes. **Node by node, with four more words: [node-roles.md](node-roles.md).**

| Role | Said how | Asked today by name in |
| --- | --- | --- |
| names a Point Set, a Field, a topology, an attribute, a variable, an event source | the value of its name gets an editor of its own: `"kind": "pointSet"`, `"field"`, `"topology"`, `"attribute"`, `"variable"`, `"eventSource"` (new; today plain text) | `GraphLayers`, `RootFlow`, `NodeParameterEditorViewModel.cs:140-202` |
| reads a Point Set **without naming it** (Read takes a Location, the Constraint Solver a topology) | follows by itself from the type of the pin (`Location`) and from `"kind": "topology"` | `GraphLayers.cs:60` (`ContainsPointSets`) |
| where its places are meant | `"space": "world"` at a pin or a node; `"emitter"` if it reads the emitter's matrix | `EmitterMatrixHints.cs:41-96`, three lists |
| replaced by its content | follows by itself: it has `content` | `PackageParameterDelta.cs:158`, `HostReadOutputLowering.cs:67`, `GraphPolymorphism.cs:309` |
| gives births, and when they end | `"births": "finite"`, `"onSignal"`, `"endless"` | `EmissionEnds`, `RunsOnProblems`, `GpuRootLifetime`, `TextCapacityHints` |
| passes a **Signal** on | `"passes"` at the output | `EmissionEnds` |
| has no output and is right | `"sink": true` | `GraphNodeDefinition`, a list of about 25 names |
| only for the converter | `"internal": true` | `GraphNodeDefinition.cs:157` (`IsInternalRuntime`), `NodeCatalogViewModel` |
| makes a picture or a material | follows by itself from the type of its output. Not for a model: the cards of Point Sets have that type too | `ReferencedResource`, `ResourceAssignment`, `ParticleSpriteAuthoring`, `HostReadOutputLowering.cs:61` |

**No role:** the three reroute cards, which 20 files name (counted), and Life Time, On Destroy, Owner Destroy. They are the compiler's own cards, so their names may stand in the code. A role does not choose the operation of a node
either; the catalogue does (section 5). The first to go are the 31 lines that compare a `Kind` with three or more names in a row (counted). Each new node may have to be added to them, and nothing says so when it is forgotten.

## 2. The lowerings

59 files `*Lowering.cs`, 8,670 lines (counted, without `CameraLoweringBuilder.cs`, a helper of 89 lines).

### 2.1 Content of a node

"Today" means Carina as it is read in a `.lfxgroup`. A number in the last column is a line of section 2.3.

| Lowering | What the content is | For | Lines | In Carina today? |
| --- | --- | --- | --- | --- |
| EvenDirections | direction Number of Count | CPU, GPU, Render Graph | 71 | lacks 1 |
| Remap | one range to another, any width | same | 79 | lacks 2 |
| TwoPointTransform | matrix between two points; Compose Vector2 and 3 | same | 150 | lacks 1 |
| CameraFollow | Camera Anchor | effect | 102 | lacks 1 |
| RenderGraphOrientation, RenderGraphCameraWrap | Facing, Orient Axes, Roll Axes; a box that travels with the view | Render Graph | 284 + 89 | lacks 1, 3 |
| OwnerDiscontinuity, TimeOutput | how the owner jumped; several clocks of one card | effect | 71 + 62 | yes, if a content may use the reserved names of Game I/O |
| GpuScalability | a number for each quality | GPU | 75 | yes. The CPU has an operation |
| GpuGoal, and `CpuParticleCompilation.Goal` (305) | Spring, Arrive | **twice** | 146 | lacks 1, 3; see "Home" below |
| GpuCollide; for the CPU `CollideField` (82) | Collide | **twice** | 147 | yes for the GPU and for Fields. For the CPU see 2.4 |
| QuaternionConstant | a constant, normalized | all | 50 | yes |
| GpuMatrix | Transform Point and Direction | kernels written as text | 69 | yes; it goes with those kernels |
| *13 files that text can hold* | | | *1,395* | |
| CurveNode | Sample Curve: content. **Follow Curve writes position and life on a Signal**: C# | particle | 200 | the first lacks 1, 3 |
| Select | one of N inputs | CPU | 86 | lacks 4 |
| ValueLogic, GpuLogic | And, Or, Xor, Not (and Select on the GPU) | **twice** | 65 + 76 | Not: yes. The others lack 4 |
| PackNode | formula of a pack as nodes, for the CPU. The GPU has its own, `NodePackFormula.cs` (191) | CPU | 212 | **both go**: the content is Carina then |
| EventBurst | Burst per Event: content. Event of Particle looks for the other card: C# | emission, Spawn | 119 | the first lacks 1 |
| EmitShape | the formulas: content. Making and dropping Point Sets: C# | particle | 289 | the formulas lack 1, 3 |
| *7 files that text can hold in part* | | | *1,047* | |

`CpuParticleCompilation.Goal` and `.CollideField` are no lowerings by name and not in the sum. Neither are 154 lines of quaternions in `GpuRenderGraph.Rotations.cs`.
The standard modules are no content in C# any more: all 55 stand in `Editor/Assets/Modules` as `.lfxgroup` files.

**Home needs no memory of its own.** The first version gave Spring a variable written at its birth. That was wrong: Home is **one** place of the particle, shared by all Springs and Arrives, and it holds what Spawn writes to Position at
its end. All of this exists already for both targets: `home`, `target` and `sourceColor` are pins of the particle's input and output, and `RecordGoalHome` (`CpuParticleCompilation.Goal.cs:139`) adds the writing when somebody reads Home;
the GPU's stages call the same function (`GpuStageLowering.cs:34`). So the content only reads it:

```text
Goal   : setting
self   = particle.read()
Target : input Vector3 = Goal == .home ? self.home : self.target
```

Only `GoalReadsHome` (`:84`) changes: it looks for a read of `home`, not for the card Spring, so the content has to be in place before it. Then Spring and Arrive are written once. What `GpuGoal` does for kernels written as text stays
until those go.

### 2.2 Structure of the compiler: stays

| What | Lowerings | Lines |
| --- | --- | --- |
| Matrices: types, and rows where a border needs them | GraphMatrix, GraphTypedMatrix, CpuEmitterMatrix, OwnerMatrix, InstanceMatrix, SpawnInputMatrix, ConstraintMatrix | 1,523 |
| Where an effect stands, and what goes in and out | EffectPlace, WorldOrigin, InnerGameIo, GlobalGameIo, LocalField, SystemSeed | 1,462 |
| Order, levels, timeline | DrawLevels, DrawOrder, SignalTimeline, BirthSpread | 551 |
| Groups, reroutes, variables, attributes, fixed choices, seeds | GroupBoundary, Reroute, Variable, ParticleAttribute, FixedChoice, ParticleRandom | 936 |
| Which target runs a card, and what the host reads | RunsOn, GpuStage, Gpu, ParticleEmission, HostReadOutput, HostPointSet, GpuEventSpawn, GpuDiscontinuity, Procedural | 1,147 |
| **Moved here after the review**: a guard of the compiler; how Update writes the Age; chains of Delays; the Position of a Spawn kernel; the wire into an emitter | Branch, ParticleStay, GpuStay, EmissionTiming, GpuEmitterShape, EmitterContext | 469 |

Each works on many nodes at once, on wires, or on a border. None is what one node does. The radius from the size in Collide (`CollideRadius.cs`, 68) belongs here too: it looks for the Size that the whole stage writes.

### 2.3 What Carina lacks, exactly

| | Missing | Example | Proposal | Size |
| --- | --- | --- | --- | --- |
| 1 | A **setting** of the node, and a choice by it at the conversion | the Shape of Even Directions | `Shape : setting`, then `Shape == .circle ? a : b`. One side is kept. A setting is a text, or an enum with whole numbers (Length Axis, Pivot): `.choice` then is the name of its value, and another number is refused. It can be handed on: `matrixCompose(type: .matrix3x4, …)`, `pointSetSample(pointSet: Set)` | M |
| 2 | An input **as wide as its wire** | Remap of a vector | `Value : input Any`; the type is the wire's, as for Add | M |
| 3 | A **default that reads something**, also by a setting | Facing, Sample Curve, the Target of Spring | `View : input Matrix = renderView.matrix`. Today a default is only a number | S |
| 4 | **Any number of inputs or turns** | And of N inputs; Repeats of a Burst | not in Carina. And, Or, Xor and Select get `"chain"` in the catalogue: the operation once for each input after the first. Repeats stays C# | – |
| 5 | The value of **another card** | Event of Particle needs the number of Burst per Event | not in Carina. C# as now | – |
| 6 | To **refuse** a wrong setting | Events each in 1..1024 | the range stands at the parameter in the definition, and the loader checks it | S |
| 7 | A line with **the name of an input** (found by the trial) | `count` of Even Directions; `length` and `direction` of Two Points, which are outputs too | the line has another name, and the definition says which role its id has, so the id stays | S |

**It lacks nothing** for several outputs, Signals and Delay, state between steps (Previous Value), noise, and reading the particle, Fields and Point Sets: groups have these today. A content should not write attributes, though a stage
can: nodes that move a particle give values, and the author wires them. A hidden write is hard to find.

### 2.4 Where the CPU would get more instructions

Collide Plane, Sphere and Box are 1 instruction on the CPU and would be 25 to 40 as content; Ease, Smoothstep, noise, Random, quaternions, Scalability and the emitter's shapes would be 5 to over 100 (guessed). They **stay operations of the
catalogue**, and only the GPU's form of Collide, single instructions already, becomes content. So a definition may say: an operation on one target, content on the other. This is the one place where a node is written twice, and a test compares
the two, as for Collide today. Spring, Arrive, Facing, Camera Wrap, Remap, curves and Compose Vector2 and 3 are single instructions already, so nothing changes for them.

## 3. The target

### 3.1 The one way

```text
definition ──┐
             ├─ content in place ─→ Carina's graph ─→ Pyxis ─┬─→ LFXB   CPU VM
the graph ───┘   (one step, for       (structure:            ├─→ LGPK   GPU VM
                  every target)        borders, types)       ├─→ Vela   shader
                                                             └─→ PFX1   picture
```

A node is one of three things, and its definition says which: **an operation** (in the catalogue, with a number for each target that has it), **content** (text of Carina), or **a card of the compiler** (section 3.3).

What is none of these is C#, with a **handler** by the contract of a pack's DLL ([node-pack-contract.md](node-pack-contract.md), section 9), made wider from kernels to graphs: Repeats, Event of Particle, the writing of Follow Curve, the
inside of a solid in Emit from Shape. A test counts the handlers.

### 3.2 The step "content in place"

`NodeContent.Expand(graph)`, one file, guessed 250 lines. For each node whose definition has content:

1. It takes the lines as they were read before for this definition and its settings, and copies them; the text is read once for each. Nothing is read at the start of the tool.
2. It chooses by the settings and drops the side that is not taken, and lines that no wired output needs. This matters in the Effect Graph, where no pass drops them: of Two Points often only Length is wired.
3. Each line gets its id from the node's id and its name, as lowerings make ids today (`LiberaFx.<Kind>.v1:<node>:<role>`), with the old role names. Where a lowering gives its result the id of the card (Remap, Select, logic), the
   definition names that line, so the id stays.
4. Wires go **directly** to the lines that read them, without the constant node that a Graph Group puts at a border.
5. Nothing is calculated here. Fixed numbers are folded later by **one function**, `IrPasses.FoldConstants`, with Core for the exact bits. It asks the target for each instruction and takes "no" for an answer. In CPU particles and on the GPU it works among the lines of one card (4.2). In the Effect Graph nothing folds, as its numbers stay live: a content with fixed numbers costs its further instructions there.
6. The card is written down as the owner of its lines, in a table beside the graph: the line keeps its own id, and a mistake, `--ir-owners` and the debugger find the card through the table. Today this is lost for nodes made before a
   kernel ([effect-ir.md](effect-ir.md), section 2.4).

**Limits.** A content may use nodes with content. A circle is refused at the first use, with the card and the line, and by `ContentReading.Check`, which a test runs over every definition. One card gives at most 256 lines, all levels together, as `NodePackFormula.MaximumNodes` today. `places` of a content is checked
against the lines in it by the same check, and for an effect as if the lines stood there by hand.

**The one place.** In `SpawnableGroupPackage.cs`, between `:261` and `:262`, for all graphs of the document at once: effect, groups, stages, emission, kernels, Render Graphs. The exposed items of groups get their values just before it
(`GroupExposedItems.Materialize`), as an exposed number may sit in a card with content.

| | CPU | GPU | Effect Graph | Render Graph | Why on this side |
| --- | --- | --- | --- | --- | --- |
| *before:* Migrate, Complete, unknown nodes, `NodeAvailability` | yes | yes | yes | yes | they speak about the author's cards, and their messages name them |
| *before:* EventBurst, ConstraintMatrix | yes | yes | yes | – | Event of Particle reads the settings of Burst per Event |
| **content in place** | yes | yes | yes | yes | |
| *after:* kernel groups (`:262`) | – | yes | – | – | they translate at once, with a chain of their own (`GpuKernelGroups.cs:193-205`) |
| *after:* fixed choices (`:264`) | yes | yes | yes | yes | a Select on a number in a content is then chosen as elsewhere |
| *after:* variables, Runs on, attributes, Game I/O, `SystemSeed` (`:276`), Owner Matrix, draw order | yes | yes | yes | yes | a line that names an attribute is a card like others; `SystemSeed` marks the Random nodes of an Emission; the others ask what depends on the owner |
| *after:* Point Sets, Emit from Shape (`:305`, `:308`) | yes | yes | yes | yes | they collect who reads a Point Set |
| *after:* `ParticleRandom` (`CpuParticleCompilation.cs:129`, `GpuStageLowering`, `RenderGraphCompilation.cs:304`) | yes | yes | – | yes | **the seed**, see below |
| *after:* Home, Collide's radius | yes | yes | – | – | Home is recorded if a content reads it |
| *after:* `LowerWithOutputs`: widths and types | yes | yes | yes | yes | it gives Add its width, also in a content |

Callers that do not come through a package (card pictures, `RunsOnLowering.cs:51`, `GpuProgramDelivery.cs:502`, `PackageParameterDelta.cs:32`, `VfxProgram.Compile`) call the same function first. On a graph without content it does
nothing. Pictures join later. A width is not known at this place, so a content with `Any` keeps its plain Add, and `LowerWithOutputs` widens it as it does for the author's. Only for the check of its types the step asks the wires of the card.

**Random inside a content gets its seed as a node outside gets it**, because the step that wires the particle's Seed comes later, in every target. The sample number comes from the id of the line, so each card has another one, the same
at each conversion. Test: the same Random once as a card and once in a content, on CPU and GPU, differs between particles and between two cards, and repeats.

**Order, as the trial found it.** The instructions come in another order on both targets, as other steps add their nodes before or after. Expanding in the order of today's classes did not change that. **Fixed choices (`:264`) also give a line
the project's precision** (`MathPrecision.Lower`), fast by default, while the nodes of today's classes come after it and are exact. So `sin` and `cos` in a standard content say `precision: 'exact'`.

**The live preview keeps its numbers.** A number that changes is sent as (container, node, input) without a conversion, if `PackageParameterDelta` finds the node.

| Cards | Today | With content |
| --- | --- | --- |
| Any card inside a particle, an Emission of it or a Render Graph; Offset of Camera Anchor (no pin) | converts anew: `FindNode` (`:255`) stops at a container that is no group | the same |
| Operations in the Effect Graph (Add, Ease, noise …) | live | the same, they are no content |
| Even Directions, Remap, Burst per Event, Select, variables, formulas of packs | converts anew, `IsReplaced` (`:158`) | the same. A number that no fold used up is **live** |
| Two Points, Compose Vector2 and 3 | right, one round trip later: the package lacks the id of the card, the engine refuses the change and asks for the program (`PreviewHost.cs:622`) | the same, or **live** if no fold used the number up |

So none gets worse. A number that is not folded stays a **parameter of the lines that read it**. The lines of the card are known, so the change goes to (line, input), once for each line that reads the number. A setting converts anew, as it
chooses lines. The passes for particles are told the parameters of the preview, as they are told `PinnedNodes` today.

### 3.3 The standard nodes and the compiler

The compiler counts on the standard nodes, as a program counts on its standard library. Its own steps place Add, Multiply, Compose Vector and others by name, and may go on doing so. No work is done to run without them. A damaged
installation is told today: a definition that cannot be read stands in `GraphNodeDefinition.LoadWarnings` with the name of its file. That stays.

Cards that the **compiler itself** works on stay known by name: groups, Code node, Spawnable Group and its pins, Effect node, Comment, Reroute, Variable; Particle with its stages, Direct Draw, the layers; Game I/O, Signals, On Start,
Life Time, phases, Delay, Sequence, Branch; plain values. All others should be known by their definition only.

### 3.4 One node followed: Even Directions

Today: a class of 71 lines, a line in the list of ids, a call in `GraphPolymorphism.cs:309`, a name in `HostReadOutputLowering.cs:71` and one in `PackageParameterDelta.cs:163`. Afterwards this stands in `EvenDirections.json`, beside
pins and texts:

```text
Number : input Scalar
Count  : input Scalar
Shape  : setting

count  = max(Count, 1)
place  = fraction((Number + 0.5) / count)
height = Shape == .circle ? 0 : Shape == .half ? 1 - place : 1 - place * 2
radius = sqrt(1 - height * height)
turn   = Shape == .circle ? Number / count : Number * 0.381966011250105
angle  = fraction(turn) * 6.283185307179586
x      = Shape == .circle ? cos(angle) : cos(angle) * radius
z      = Shape == .circle ? sin(angle) : sin(angle) * radius

output value = vector3(x, height, z)
```

(In the real text each calculation has its own line, with the name of its role of today: `middle`, `part`, `twice`, `square`, `rest`, `within`.)

The nodes that come out are those that the class makes today. So Pyxis, LFXB and LGPK are the same, and each instruction has the owner "Even Directions".

### 3.5 A user's pack

Today a pack has `graph`: **one** expression in the language of the kernel text, at most 5 inputs, no second line, no particle, no Field (`docs/site/node-packs.md:48`). This becomes `content`: the Carina of the standard nodes, with the
same places, settings and outputs, put in place by the same step.

- `graph`, `typePolicy` of formulas and `"cpu": "graph"` go, with `NodePackFormula.Expand`, `PackNodeLowering` and special cases in `PackNodes`. `upgrade` converts a pack that somebody wrote.
- `handler` stays, with its permission. `lsl` goes, in the order of section 4.1.
- The definitions stay in `Editor/Assets/Nodes`. They get the file of a pack (`liberafx-node-pack.json`) there, if it costs nothing. Nothing moves for the sake of moving.
- **The proof that both ways are one** is a user's pack that does what a standard node does: the harder trial of section 8. Two things stay LIBERA FX's own: the operations of the catalogue, which Core and the shaders hold, and the kinds
  of renderers that Core draws.

## 4. Nobody needs Vela for a node

### 4.1 Why somebody writes Vela, a shader function or a DLL today

| Reason today | Way today | With content |
| --- | --- | --- |
| A second line, a value used twice, more than 5 inputs, several outputs | DLL or shader function | **falls away** |
| The node reads the particle, the time, a Field or a Point Set; a setting and a choice by it | DLL; settings are not possible at all | **falls away** |
| The node shall work in every engine, and on the CPU | a shader function works in Godot and Unity only, and needs a C++ twin for the CPU | **falls away**. Random and a noise seed from an input, refused on the CPU today, are nodes that it has |
| A loop with a fixed number of turns | DLL | **falls away** for `sum`, `average`, `min`, `max`. They are decided, not built ([code-node.md](code-node.md), 2.2). A turn that reads the turn before it is not in them |
| Speed: one call in place of several instructions of the interpreter | shader function | **falls away** once the shader of an effect is written from Pyxis (P8; no product uses it yet) |
| A memory of its own; any number of inputs | not possible in a pack | the place of birth is `home` of `particle.read()`, a phase is a Random by the particle's seed; other memory is an attribute, which the author sees. Any number of inputs: stays a DLL |
| **A loop that ends when something is reached in play; a turn that reads the turn before; an `if` that saves time** | shader function only | **stays open.** A fixed number of turns with a Select at the end gives the value, not the time saved. Neither VM has a jump |
| Whole-number maths of bits, a texture read by a particle, another engine feature | not possible in a shader function either: it gets numbers and gives a number | a new **operation of the catalogue**, made by LIBERA FX |
| The game's own code on the CPU; a surface of one engine; a new kind of renderer or simulation | C++; the engine's material; Vela | stays. This last one is what Vela is for |

The pack that we ship as the example of a shader function shows the point. `Samples/NodePack.Studio/nodes/fx/shaders/wobble.lsl` is two sines and a division. It needs no shader function, and as content it would run in Unreal and on the
CPU too.

**What a shader function costs its author** is written in `docs/site/node-packs.md:166-175`: writing the project's shaders again after each change, 3 to 11 minutes of compiling in Unity on two of its graphics APIs (measured there), and
a C++ twin for the CPU. So **`lsl` leaves the packs**, in this order: a product plays written shaders (P8); `sum` is built, and what its written-out turns cost in the GPU VM is known (16 to 64 times the instructions, against a limit of
512 words); then it goes, with the project's own interpreter, its check, the download of a compiler, and the code in the plugins. Until then it stays as it is. The pages for people who come from other tools
(`docs/site/moving-from-*.md`) must say it too: one answers "a block with own shader code" with "write `.lsl`". The answer is the Code node.

### 4.2 What an author may expect, and who does it today

"In play" means: Core does it while the effect runs, not a pass over Pyxis.

| Expected by right | CPU particles | Effect Graph, child, CPU Render Graph | GPU | Picture |
| --- | --- | --- | --- | --- |
| **An equal value is calculated once** | yes, `VfxProgram.IrPasses.cs:116` | **no** | yes, `RegisterBytecode.cs:103` | yes, `PixelIrPasses.cs:52` |
| **What nobody reads is dropped** | yes, `:117` | **no** | yes, `GpuIr.cs:68` | yes, `PixelIrPasses.cs:53` |
| **A calculation of constants is done before play** | in the content of one card: yes, `VfxProgram.IrPasses.cs`. Else **no**: Core sorts such steps out, and calculates them in play, once until a parameter changes (`LbCpuParticleBatchKernels.cpp:600-618`) | **no**, also not in a content | in the content of one card: yes, `GpuIr.FoldContents`. Else **no** | yes, `PixelIrPasses.cs:50` |
| **x + 0 and x * 1 cost nothing** | **no** | **no** | **no** | yes, `:51` |
| **Lanes**: taking one out costs nothing | yes, `:113` | yes, `:113` | yes, `GpuPacketEncoder.cs:49` | yes: an operand names its lane |
| **Lanes**: one that nobody reads is not calculated | **no** | **no** | **no** in the interpreter; in a written shader the compiler drops it | **no** |
| **The same for all particles: once for each step** | in play, same place. **Not** in a Spawn with births along the way (`:592`) | there is nothing to share | **no**: each particle calculates it | **no**: each pixel calculates it |
| **A branch whose condition is a fixed number** | one side is kept, `FixedChoiceLowering.cs:14` | same | same | there is no such node: Select has no place in pictures |
| **A branch whose condition is the same for all, known in play** | **no**: a Select calculates both sides | **no** | **no** | **no** |

**What step 5c does (decided by the coordinator, 2027-01-02): a fold inside the content of one card, and nothing else.** Each pass is written once over Pyxis, and a target says how a constant is calculated. But there is no one order for all:
pictures fold first and then look for equal values; CPU particles and the GPU look for equal values first and then fold, so the fold makes no pair equal that was not.

- **What becomes a number:** an instruction of a card with a content, when all that it reads are numbers of the same card. A card without a content keeps its instruction, also when all its own numbers are fixed. A card that reads another card keeps its
  instruction too. So every instruction still leads back to one card, and no package of today changes a byte: no card has a content yet. Where equal values of several cards are calculated once, it has to hold for each of them (`IrPasses.IsOfOneCard`).
- **Where:** CPU particles and the GPU. **Not in the Effect Graph**, with its child graphs: there the numbers of a card stay live while the effect plays, in the preview and for a game, by the id of the node. What it costs: the further
  instructions of a content stay there. **A kernel of the GPU always comes from a new conversion**, in Spawn, Update and Render Graphs: a changed number goes live only into the program of the effect or of a Spawnable Group. The editor looks
  for the node in these two only (`PackageParameterDelta.FindNode`; else it converts again), and Core knows no other program to write to (`SpawnableHost::setNodeParameters`, `LbSpawnableHostInputs.cpp`). So no number that was folded can be old.
  A Render Graph of the CPU is in the package twice: as a kernel, which is folded, and as a program of the CPU, which has no such pass. Its numbers come from a new conversion too. **Not in pictures**: a content for pictures is not in this version, and the passes of pictures are as they were.
- **Core calculates** (#291). An instruction stays where Core says an error, and where a number in it is not finite or is denormal. On the GPU only the operations of which every driver gives the same bits become a number: no division, root, sine or
  Multiply Add, and nothing with -0.
- **Calls of CPU particles** (Max, Fraction, Normalize, Length, Cross, Lerp, Step, Sin, Square Root …) have an effect for every pass. As lines of a content, those whose inputs alone decide their value are calculations all the same: of fixed numbers they become a number, and they go when
  nobody reads them. An equal one is still calculated again, and a card of the author keeps its calls, read or not. The catalogue answers for each call, with the reason: under `ahead`, `aheadUnlessZero` or `notAhead` of `CallParameter` in `Operations.json`, or by its
  `uses`. A new call without an answer stops the generator. Not: state, a random number, anything from outside, and what is in no list (a node of a project). Core calculates with the node's own function (`libera_builtin_node_evaluate`), one with a single result only.
  Compose Vector 2 and 3 still stay, fixed or unread: a later step makes a Compose Vector 4 out of them, which has no mark of the card.
- **The warnings of those calls.** No value stops an effect (#581): a wrong one is 0, and the author is told. Core's function for tools gives the 0 and does not say that it is one in place of a wrong value. So a fixed call that can tell something (`aheadUnlessZero`) stays
  when its result has a 0, and tells it in play. The functions of rotations can tell something that no result shows: they are not calculated ahead and never go. A line that *nobody reads* goes with its warning, as an unread Divide of CPU particles does; the preview
  tells it with debug drawing on, where no pass runs, and not with it off. The catalogue has the list: an input that is not allowed (Floor, Sqrt, Smoothstep, Inverse Lerp, Modulo, Log, Log 10), or a result that is too large (Lerp, Multiply Add, Dot, Cross, Length, Exp, Exp 2, Pow, Tan, Rad to Deg).
  *Later:* a function of Core that also says that it replaced a value. Then a right 0 becomes a number too: about 20 of 395 instructions in one program of `TwoPointsEverywhere`.
- **Without Core's library the conversion stops** with a clear message and writes no file, as soon as a content has something to calculate. It never goes on with other bytes. The released editor and converter have the library beside them.
- **What stays an instruction though it is fixed:** lines that a later step makes out of a line (today `twoPointTransform` inside a content), until that node is a content itself; on the GPU one that reads a single lane of a number.

The table below is what a wider step could still bring. It is not decided.

| Pass | What is missing | Worth it? |
| --- | --- | --- |
| Fold over cards, pass on: GPU | an exact calculation. Core has the formulas of the operations that both have; the others stay as they are. Every GPU packet may change once | small: 127 of 15,784 instructions, 0.8 % (104 of them exact), in 29 of 283 programs (counted). Contents raise it, as they bring more numbers |
| Fold over cards, pass on: CPU | nothing new; Core calculates | 2,640 of 21,707 instructions, 12 %. But 2,193 are a Move of a number, and Core does them only when a parameter changes (measured, #270) |
| All of them: Effect Graph | games set its parameters by node id, so no node may vanish. First say which parameters a game may set; then the passes leave those alone | **the largest:** 3,731 of 18,933 instructions, 20 %, if no game set any; 395 are equal to another one (counted). Until then nothing is shared or folded there |
| **Once for each step: GPU** | **not in this batch; only the count.** Many uniforms differ from particle to particle: the time step under births along the way, the emitter's rows in Spawn, the spawn index, the particle's id. Several emitters share one batch, each with its own values. A Random on a fixed seed would have to be the same on the CPU to the last bit. So it changes the packet, Core and all three engines | **decided: not built.** 74 of 2,834 instructions in Spawn and Update, 2.6 % (counted). In Render Graphs 1,399 of 12,950 are the same for a whole draw, 11 %: for the later step there |
| Unread lanes | an operation in a narrower form of itself. The node keeps its instruction | for the two VMs only. 691 of 6,237 calculations with lanes on the GPU, 11 %, all in Render Graphs (counted). After the others |
| Branch known in play | a region with a condition: a jump over it in both VMs, an `if` in the written shader. It belongs to the node that chooses | large only for heavy sides, such as noise. Changes both VMs. Not in this batch |

- **Counted** over all samples, each different program once, after the passes of today: `Tests --pyxis-count [table.csv]`. Pictures fold 590 more of 12,402 if `Calculate` learns them. Only pictures leave out an add of 0 or a product with 1; it is rare: 114 in all. Six nodes that read outside (Phase Time, Branch Time, Curve …) have no flag for it in the catalogue.
- **The rule of owners holds** for each: an instruction goes, moves to "once", or gets narrower, always for its own node. None makes one instruction out of two different ones; an equal value of two nodes is calculated once, on every target but the Effect Graph, and names both. `IrAccount` needs one new state, "narrower", and one wrong pass that it must refuse.

**Where Vela written by hand stays faster:** it can use one instruction for the work of several nodes, which Pyxis never does (an author can place Multiply Add, which is one node). It can end a loop early, and skip a side that one
particle does not need. It can choose its own data: smaller numbers, memory that a group of threads shares. And it has no interpreter. That last difference, I expect the largest (guessed), goes away only where the written shader plays,
and its speed is **not measured yet** (`foundation-2.md`, the table of P7). Whatever else the compiler of a driver does with the written text is its own affair.

### 4.3 What a node costs, as its author sees it

Pictures show a cost today (`PictureCostViewModel.cs:10`); for particles there is `inspect --pyxis`. After the passes each instruction knows its node, so the same is possible for every card, told and never judged, with no border and no
colour of its own. When costs are switched on, a card says **12 instructions for each particle · 18 % of Update**; a node with content, a group and a Code node say the sum, and opened the same for each line; a node with 0 says why
(nobody reads it, a fixed number, the same as *Wave*); the Particle card has the sum of Spawn and Update; `inspect --cost` prints it. The share goes by weight, not by number: the catalogue gets one measured `"weight"` for each operation
and target, and until then no share is shown. It is counted from the program that the preview converts anyway (guessed 250 lines).

## 5. What is not one way yet

Two things are needed so that a node is its definition. **The same content twice, for CPU and GPU** (Goal, Collide with Fields, And, Or, Xor, Not, Select): step 6b. On the GPU, Spring becomes an operation of the kernel text, which is
then taken apart again. **Which operation a node is, in three places** (`cpu` in the catalogue with the custom nodes, `renderNodes` in `operators.json`, the cases of `PixelProgramCompiler.Make`): step 7, one line `"nodes"` in the catalogue for all targets.

Later: content in pictures (piece 7 of [code-node.md](code-node.md), section 2.3), and Render Graphs as Vela. Left: operators of packs as Vela (they go with `lsl`); `GpuMatrix` for kernels written as text; the empty head of a picture's
program; four channels for every value of a picture; 29 image nodes that are plain maths (joining them changes the files of users); the lowerings before Pyxis once for each target, which know the compiler's own cards only. Written
shaders that a game plays are needed for the aim, and planned in `foundation-2.md`.

## 6. The two outside reviews

### 6.1 The first, of 2026-12-31: what is open

Looked up in the code of 32bea95a85. **Done:** 1, 6, 8, 9 and 10; its three suspicions were not seen to be wrong. **Open**, with the step where each goes:

- **Repaired** (on the batch since `9981b5edec`): 11, 12, 13, 14, 15, 17, and the Named Reroute below.
- **Step 5**: 16, there is no one grammar of Carina: one page, whose examples a test reads. Of 13, a typed value still says `float` (`EffectLine.cs:60`). **6b**: 2, double lowerings. **5c**: 4, passes differ (section 4.2).
- **Later or left**: 3, the heads of programs (`IrProgram.cs:52`). 7, Core refuses a pack's operation in a Render Graph (`LbGpuPayloadPacket.cpp:506`); the converter does so first, and it goes with `lsl`. 18, `GpuCompiler.Compile`
  writes JSON and reads it again.

**Finding 5, measured.** The first version of this page said that packages do not depend on `layout`. That was wrong, and so was the cause that the second version gave. All samples were converted with parts of `layout` taken away (105
samples that convert without a project, three engines each):

| Taken away | Not converted any more | Other bytes |
| --- | --- | --- |
| all of `layout` | 52 samples | 4 of the other 53 |
| `title` | 52 | 3 |
| `title`, but not inside linked modules | **0** | 3 (`FieldActorSwarm`, `FieldPlasmaBall`, `FieldVortexPuff`) |
| the same, and not at particles, fluids, textures, materials, models and Spawnable Groups | **0** | **0** |
| `reroute` and `uses` | 0 | 2 (`CpuScanDome`, `SparkPortal`) |

- **The 52 have one cause.** An effect keeps a copy of a linked module, and the converter compares it with the module that it ships (`GroupCompilationResolver.cs:113-120`). The comparison takes the title of **every** card, also of those
  inside that nobody sees. Repair (8d): it leaves the look out, the titles of inner cards and places. Names of pins and assets are then in the code.
- **The 3** have two assets with one name: `Smoke` in `title`, `Smoke2` in the code. An engine sees this name. It moves to the code: `Smoke2 = particles(name: 'Smoke', …)` (8d, with a step of `upgrade`).
- **The 2 were a fault in the picture and not only in ids, and are repaired:** `OwnerDrawRows.cs` took every use of a Named Reroute for a value that follows the owner, so a draw whose *size* came through one was not drawn at the owner's present
  place between two fixed steps.
- **A test takes `layout` from every sample and module, and the packages must be the same bytes.** It is red until these are repaired. A content has no `layout` and no `data` from the start.
- `expression` and `reroute` stay in `layout`: no sample loses anything by it, and moving them would change files for nothing.
- **Six fluids have `gpuState` in `data`** (`FluidFire`, `FluidSmoke`, `FluidShallowWater`, `FlameInWind`, `FieldFluidCarry`, `GpuFluidVelocity`): their settings, as JSON that the text does not show. They move to the card (8d).

### 6.2 The second, of this page

| It said | Taken? |
| --- | --- |
| Nodes that the compiler places must stay in the body | **Falls away.** The standard nodes are always there (3.3) |
| The place of the step was given twice, and came after the seeds | **Yes.** One place, before them (3.2) |
| Mark every node with content as replaced in the live preview | **No.** The change can go to the line; none gets worse (3.2) |
| Nine files of 2.1 are structure | **Six** yes (2.2), and Follow Curve and Collide's radius stay C#. Three stay content in part, and the rest of each is C#. **EventBurst**: Burst per Event is a count times a setting, and looks at no other card. **CurveNode**: Sample Curve only reads a curve and gives values; the writing is in Follow Curve alone. **EmitShape**: where a place on a bare sphere, box or circle lies is a formula of random numbers; only the making and dropping of Point Sets changes the graph |
| Leave Spring and Arrive in C# | **No.** It is right that a variable of their own is wrong. But Home is a place of the particle already (2.1) |
| "At load" is wrong; "once" on the GPU is not sound as written | **Yes**, both (4.2) |
| Shader functions: not before written shaders play and `sum` is measured | **Yes** (4.1) |
| No folding while putting in place; circles, a limit, the owner of a line; an early check; a larger step 1 | **Yes** (3.2, 7) |
| More roles; `cards`, pictures and Render Graphs as Vela can wait; a harder trial | **Yes** (1.1, 7, 8). `cards` is dropped; the names in the code stay: measured |

## 7. Steps

Each lands alone and is green by itself. This is the one place for the order of the work.

- **Proof B:** `Tools/Compare-ConverterPackages.py <before> <after>`: every package of all samples and past assets has the same bytes.
- **Proof I**, for content only (7.1): the same instructions for each card of the author (operation, operands, owner) in any order, the same values, and B for every effect without the node.
  The tool is `Tools/Compare-ConverterInstructions.py <before> <after> [<effect> …]`. Each card is the same, or different as an allowance says, or red. An allowance (`--allow "remap: ahead: <reason>"`) is given for one run, for one node and with a reason; nothing is allowed by itself. The rules `new` and `gone` are taken on trust, the others are checked. Two limits: a wrong owner is not seen in the Spawn and Update of GPU particles, whose nodes are numbered by order; a wrong result that is a fixed number is red at the card that reads it.
- Every step also runs `--ir-owners` and the tests of what it touches, and lowers the limit (step 1).
- The samples do not prove all: none of them used Even Directions, Remap, Burst per Event or Repeats. Fixtures for these stand in `Tests/Fixtures/Nodes` and `Tests/Fixtures/Pyxis`. Before another node moves, a fixture with each of its settings, with and without wires, in
  each of its places, is made with the old code.

| | Step | Needs | Proof | Files | Lines changed |
| --- | --- | --- | --- | --- | --- |
| **0** | **The early trial** (7.1), the repairs of the review, the count of passes, the fixtures, every standard module as a file. **Done** | | | | |
| **1** | **The limit**: `Tools/Test-NodeNames.py` is red for a new name of a node in the body. **Done** | – | red on planted names | 6 | 400 |
| **2a** | **The list of ids goes.** Definitions are found in their folder; each says its place in the lists itself (`"order"`; 2110 comes before 2120, and a new node takes a number between). Only lists that a user sees follow it: calls, words and types do not (tried). **Done** | 1 | B | 7 | 650 |
| 2b | 11 nodes had their bare id as their kind (Color, Compare, Engine Texture …). They have their name now. **Done** | 2a | B | 6 | 60 |
| **3** | **The loader knows all words** of [node-roles.md](node-roles.md) and refuses an unknown one. First users: `internal`, `sink`, `listed`. **Done** | 2a | B; the sets equal the old lists | 2, 140 definitions | 250 |
| 4a | Role: names a thing. **Done** | 3 | B | 47 | 350 |
| 4b | Roles: renderer, from, collects. **Done** | 3 | B | 33 | 220 |
| 4c | Size of a card, and the screens without a role. **Done** | 3 | `--card-sizes`, B | 34 | 200 |
| 4d | births, passes, space. Last, as they decide hints and when an effect ends. **Done** | 4a | B, a test for each word | 29 | 250 |
| 5a | **Content in a definition**: settings and enums, the choice, defaults that read, `Any`, limits, the owner table, the live preview, the grammar on one page. No node uses it yet. **Done** | 3 | B | 8 | 1,250 |
| 5b | The tool that compares the instructions of each card in any order, with allowances. **Done** | – | finds a planted change | 2 | 700 |
| 5c | **Fold inside the content of one card**, in CPU particles and on the GPU (4.2). Smaller than planned: a fold over several cards would leave instructions that lead back to no one card, and the numbers of the Effect Graph are live | 5a | B: no package of today changes a byte; contents with fixed numbers show the fold | 6 | 480 |
| 6a | **Content moves**, one node in each landing. The three of the trial first: Two Points, Even Directions, Remap. Then Camera Anchor, Facing, Camera Wrap, Sample Curve, clocks, Burst per Event | 5a, 5b, 5c | I | 19 with 6b | 1,170 |
| 6b | **Written once for both targets**: Spring, Arrive, Collide with Fields, logic, Scalability | 6a begun | I | | 900 |
| **7a** | **The catalogue names the nodes of an operation** ([foundation-2.md](foundation-2.md), section 3.2): the tables of the CPU are gone. **Done** | 2a | B | 8 | 400 |
| **7b** | The same for the GPU: `renderNodes` of the built-in operators is gone. In packs the word stays until 8a. **Done** | 7a | B | 9 | 650 |
| **7c** | The same for the nodes of a picture that are exactly one step of their pins (13). `pixelOperator` and `geometryOperator` stay: they name the row of a recipe, not an operation, and already stand in one place, the node's file; the catalogue has no operations of models. A node with values, a condition or a second step stays in `PixelProgramCompiler.Make`. A new node still adds its name to `PixelNames`, whose order is the number of the row. **Done** | 7b | B | 8 | 150 |
| 7d | Lists of operators in the body (`GpuLifetimeBound`, `NodePackCpu`, `GpuDsl`) become fields of an operator | 7b | B | 13 | 400 |
| **8a, first part** | **Node files in the folder of a pack** (`nodes/*.json`), with `content` and the words, as a standard node has them. Written; its suites are green | 5a | `--pack-node-files`, tests of packs, B | 12 | 110 |
| 8a, the rest | **First: a changed node file is seen in the open editor without a restart (7.2)**, because who writes a node wants to see the change at once. Then: the second language of formulas goes, and `upgrade` converts; an input `Any` only from Vector2 on | the first part | tests of packs, B | 18 | 950, of it 250 for the first point |
| 8b | `Editor/Assets/Nodes` gets the file of a pack, if it costs nothing | 8a, 7b | B | 4 | 200 |
| 8c | A handler for a graph: Repeats, Event of Particle, the writing of Follow Curve, the inside of a solid | 8a | B | 8 | 500 |
| 8d | Names that others see go from `layout` to the code; the fluids' settings go to the card; the test without `layout` (6.1) | – | B, `upgrade` | 5 | 300 |
| **9** | **The trial at the end** (section 8). Four of five written, 1 file each; their suites are green | the others | `--trial-nodes`, `--ir-owners` | 1 for each | 300 |

**In this version (decided by the coordinator, 2027-01-02):** 1 to 5c, 7a to 7c, of 6a the nodes that the trial has proven, and 9. A pack's own row of a Field, a Point Set or a topology is **not** in this version: a pack may combine the ones that Core plays. The others
keep their place in the order. *Later:* content in pictures (piece 7 of the Code node), Render Graphs as Vela and the heads, "once for each step".

**At the same time.** In a row, by one hand: 1, 2a, 3. Then side by side: 4a, 4b, 4c, 5a, 7a. Then 6a by node, 7b, 7c, 8a. 5b and 5c at any time. **5c and a move of content must not land together**: 5c is proven by packages that stay the same, and a move changes them.

**Files that many steps touch:** `GraphNodeDefinition.cs` (2a, 2b, 3, 5a; after 3 no role needs it), `GraphNodeViewModel.cs` and `NodeParameterEditorViewModel.cs` (4a to 4d), `RootFlow.cs` and `CpuParticleSchema.cs` (4a, 4b, 4d), `PackageParameterDelta.cs` (4b to 4d, 5a, 6),
`SpawnableGroupPackage.cs` (5a, 6), `Operations.json` and `operators.json` (7, 8b), the definitions (3, 4, 6: each word on a line of its own, written by a small tool from the old list).

### 7.1 What the early trial found
Branch `trial/node-content`. Of the samples only `ReferenceBeam` has one of the three nodes; five fixtures (now in `Tests/Fixtures/Nodes`) have the rest, in the Effect Graph, particles and Render Graphs of both targets.
- **Same ids, same instructions, same size, another order**, with two habits of today copied: a number of two fixed numbers is calculated at once, and Divide by a fixed number is Multiply. All other samples have the same bytes. The owner rule holds.
- **Without those habits**, as 3.2 says, a program has 8 to 13 instructions more until a pass folds them. So **fold (5c) comes before a content with fixed numbers moves**. In the Effect Graph nothing folds, so a content keeps those instructions there (4.2).
- **Time:** about 0.8 s once, for the first content that is read, and about 2 % more for effects full of content; nothing that shows for effects without. All samples took 40 to 61 s, which differs too much between equal runs to show 5 %. **What the first content costs** (5a, `--node-content time`, a machine with little other work): 0.1 s, and about 85 % of it is the compiler of .NET, which makes some 1,100 methods of the reader when they first run. The tables of calls, types and widths take 20 ms together. Each content after it takes 0.5 to 2 ms, and nothing when it was read before. A tool that has read the text of an effect has most of these methods already, so nothing is read at the start of the tool, and nothing has to be.
- **The proof of a move (decided):** the same instructions for each card of the author (operation, operands, owner) in any order, and the tests of values; equal bytes everywhere else. The order must be the same at each conversion and on each system, from ids or places and never from a hash table. The comparison is a tool of the tests that stays.

**Risks.** The order of the instructions changes, as the trial shows. Ids inside a content are seen from outside, by tests and the debugger, so renaming a line changes packages, and the sample number of a Random in it. A role can be wrong
quietly, so each has a safe default (without `births` it counts as endless), and a missing `sink` fails at loading, as today.

### 7.2 A changed node file without a restart
Not in this version, and not written. Counted by reading: about 250 lines in 12 files (230 to 290), without tests and pages. Today a registered definition never changes, so that an open graph and its history stay valid.

- **One new list for all changed files together.** A definition replaces another one only when both come from the same file and have the same `typeId`. Another file with the same id or name stays a mistake, also in another open project. A new name keeps the open cards, but a closed effect
  still has the old name. With a new `typeId` and the old name the definition before stays, and the message asks for a restart. With both new it is a new node, and the old one leaves the node search.
- **A file with a mistake** keeps the definition before. So the content is checked with the new list before the list is used. The message has the file, and the line for a mistake in the JSON or in the content. Other mistakes, such as an unknown word, have no line today.
- **A file that another program still writes** is read again a moment later. Nothing is taken away until then.
- **A conversion uses one list from its start to its end.** Today each search takes the newest list, so a change in the middle would mix two definitions in one package.
- **Open graphs** are restored as for undo. Cards of a changed definition are made new, with their ids and values; all others stay. Wires go when their pin is gone or the type does not fit, with a note. It is no edit of its own.
- **Undo** passes each state through the same repair when the state comes back. The history itself is not changed, so a wire that went because of a typing mistake in the file can come back when the file is right again.

## 8. The trial at the end

Things that did not exist are added. Counted as in #648: without tests, translations and pages. **Four are written, as fixtures of the tests (`Tests/Fixtures/TrialNodes`, `Tests/Fixtures/TrialPack`, `Tests/TrialNodeTests*.cs`): the tool has no node
more. `--trial-nodes` plays them: Soft Limit, Sway and Ring give the same on the CPU and with the operations of the GPU, for particles that are born at one moment. No engine has played them.**

| | Added | Files | Which | Today (#648) |
| --- | --- | --- | --- | --- |
| 1 | A calculation of any width: **Soft Limit**, a value that never reaches its limit | **1** | its definition | 7 (Even Directions) |
| 2 | **A move with a memory of its birth and a random phase: Sway**, around the place of birth, in a **user's** pack, for CPU and GPU | **1** | its definition, in the pack's folder: `home` of the particle and a Random | not possible in a pack |
| 3 | A timing of Burst, "each repeat has fewer particles" | **3, not built** | the definition, `BurstTiming.cs`, `EmissionTimingLowering.cs` | 13 |
| 4 | **One node for particles and for Render Graphs: Ring**, the nearest point of a ring around a middle | **1** | its definition | not possible |
| 5 | What a renderer's Render Graph calculates: **Lean**, the axes lean with the wind, **as a card in that graph** | **1** | its definition | not counted |

**2 is the proof that a user's pack can do what a standard node does.** The tests look at this: the values of the formula on the CPU, and the same values from the same stages as GPU kernels; particles and cards differ in their random numbers; a number
in the box changes live where section 3.2 says so; a division by zero names the card; `--ir-owners`. A Render Graph of the GPU is converted; its values are those of the same card in a kernel, by Core's operations, and no graphics card runs in the tests.

**What the trial changed in the plan:**

- **1 was "distance to a line".** Length and Dot have no form for a plain number, so that calculation has no width 1, and an input `Any` takes every width. "`Any` from Vector2 on" stays a wish, with the rest of step 8a.
- **3 is not 2 files but 3 today, and waits.** The definition has the new number. `BurstTiming.cs` has to know it, because a Burst refuses a value that it does not know (`GraphLogicalSchema.cs:90`). `EmissionTimingLowering.cs` has to play it. And there it is no
  small change: repeats are Delays that double a train of Signals (`:50-78`), and a Signal carries no number of its repeat, so no repeat can know that it is the third. Step 8c, a handler for a graph, takes the C# out of the middle, and the number of
  the repeat is needed in any case.
- **4 has no picture yet.** That needs content in pictures, which comes later. Then the file gets one place more.
- **5 is a card, and no setting on the renderer itself.** That stays open: a definition with a render graph takes no content (`GraphNodeDefinition.Content.cs:53`), an output of a renderer starts with a fixed value or an attribute of the particle, and with no calculation (`RenderGraphContract.cs:118`,
  `RenderGraphCompilation.cs:294-309`), and the graph that a new renderer starts with is written in C# (`RenderGraphSchema.cs:140-151`).
- **One fault of the tool was found, by reading:** a wrong value in a line of a content was told without its card, unless the line had the card's id. `EffectFailure.Locate` asks for the card now. That is no file of a node: it is once for all of them.

What the engine has to *do*, such as a blend mode, stays dearer: the definition, the contract, Core, and the plugins ([foundation-2.md](foundation-2.md)). **None may need Vela, and none of the four does.** Still to do: Wobble, the example of a shader function, as content, for all three engines and the CPU.

## 9. Decided by the user on 2027-01-01

1. May a user change the text of a standard node in its file? **No.** The tool says that the file was changed; a copy goes into an own pack. Otherwise one effect looks different on two computers.
2. May a user open a standard node and read its lines? **Yes, to read only**, with "copy into my project".
3. Does Carina take the place of the small language of pack formulas? **Yes.**
4. Do shader functions (`lsl`) leave the node packs before the first release? **Yes**, in the order of section 4.1.
5. Do Collide, noise, Ease and Random stay one fast step of the CPU? **Yes.**
6. Once for each step on the GPU? **Counted, and not built.** What else waits? **Content in pictures, and Render Graphs as written shaders.**
7. Does the tool have to run without the standard nodes? **No**, they are its standard library (section 3.3).

## 10. How it was counted

So that somebody else can check it. Section 1 at `bfbe5704ef`, the others at 32bea95a85:

- **Names (section 1).** `python Tools/Test-NodeNames.py --places <file>` writes every place with its form and its name. The names are every `"kind"` in `Editor/Assets/Nodes/*.json`. A place is a whole text that is such a name, `GraphNodeKind.<name>` or another constant
  that holds one, a test for the beginning of names, the id of a node, or an operator. It does not see questions behind a function (`XSchema.IsY(kind)`, about 1,096 calls), names of pins and values, and numbers of operations. The classes were given by hand.
- **Lowerings (section 2).** `wc -l` of every `*Lowering.cs`; content or structure by reading.
- **`layout` and `data`.** The keys of both in every graph of `Editor/Assets/Samples/*.lfxproj` and `Editor/Assets/Modules/*.lfxgroup`. The conversions without them: `LiberaFxConverter batch` over copies of the samples, compared by
  SHA-256. "Inside linked modules" are the 442 graphs under a card that has a `GroupAsset` in `data`.
- **Instructions (section 4.2).** `Tests --pyxis-count`, which reads every program after its passes.
- **Measured by others.** #270 (shares of the CPU's steps), `docs/site/node-packs.md` (times to compile), `foundation-2.md` (P7).
