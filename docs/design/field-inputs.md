# The numbers of a Field are inputs (design, 2027-01-01)

**Goal.** Every number on a Field card is an input like those of other cards: a number in the box, a wire, a value of the Effect Graph, a Game Input, a formula. It may change during play, by one rule in Unreal, Unity and Godot. Prerelease: the format version stays 1, and samples and fixtures are made again.

**In one sentence.** The nodes that give a number are written in the Field graph; the converter moves them into the graph of the effect, as it does for the Matrix of a Constraint Shape (#461); Core reads their results once at each capture and writes them over the numbers of the Field. Everything after that (CPU particles, the words for the GPU, physics, Linger, other effects) already reads those numbers.

Built (2027-01-01): Core, converter, editor, the sample **FieldNoiseSphere**, and the shared engine questions `field_numbers.py` and the delayed burst in `field_push.py`. The same Game Input on a node and on a Field stands once in the Effect Graph and reaches the Field by name.

## 1. The numbers

| Card | Live | Fixed, with a message that says why |
| --- | --- | --- |
| Primitive | Radius, Strength, Offset, Half size, Shell, Growth, Delay, Direction, Duration, Linger | |
| Procedural | Strength, Offset, Frequency, Octaves, Speed, Seed, End, Radius, Falloff | |
| Carry | Seconds | |
| Derived | Radius, Strength, Flow, Swirl | |
| Line Velocity | Radius, Strength | |
| SDF | Radius, Strength, Offset, Hover, Direction | the bake settings |
| SDF Shape | Smooth, Center, Rotation, Size | all of them when the SDF is baked: the shapes are in the baked grid |
| Simulation | Offset, Strength, Decay, Diffusion | Half size and Cell (they set the memory of the grid); the bake settings. When it is baked, Decay and Diffusion do nothing, as their boxes |
| Particle Field | Strength, Full density | Half size and Cell (memory); Offset (with a source on the GPU the place of the grid is a constant of its program; one rule for both sources) |
| Collect Libera Particles | Radius, Offset, Forget after | Max sources (memory) |
| Collect External Shapes | Radius, Strength | Max sources |
| Collect Fields | | Max sources |
| Collect Fluids, and Field of a Fluid card | Strength | Max fluids |
| Composite | Blend (used while no Weight is wired) | |
| Scene Depth | | Thickness: see question 2 |

Choices, switches, names and tags stay fixed: they decide which code and which words exist.

**What a change during play means**

- **All but the ones below:** it counts at once, for the whole Field. There is no memory of the earlier number.
- **Delay** counts until the Field begins. It begins at the first step whose age has reached the Delay of that moment; the beginning is the Delay itself, but not earlier than the step before. Afterwards a change of Delay does nothing. An effect does not end as idle while a Field that it publishes still waits for its Delay, whether the number is in the box or comes from a pin.
- **Duration:** the present number counts. A Field that is over stays over.
- **Burst with physics:** one push, with the numbers of the step in which it begins.
- **Growth** adds up: metres grown so far + Growth × step. The reach is Radius + metres grown, so Radius can be wired as well.
- **Speed (Procedural)** and **Seconds (Carry)** move a pattern on. A change goes on from where the pattern is; it does not jump.
- **Simulation, Offset:** the grid moves and takes its wind along, as when the effect moves.
- **Out of range:** the nearest allowed number counts, told once to the author (the value notes of #581). Radius 0 or less: the Field gives nothing in that step.
- **Time goes back or the effect starts again:** beginning, metres grown and patterns start again, as the one push of a Burst does today.

Growth, Speed and Seconds keep the formulas of today while the number does not change; only a change sets a new starting point. So a number in the box gives the same bits as today. The state is one for all: `world_field::Play` holds begun, over, pushed, metres grown and metres moved, and the one push of a Burst is in it.

## 2. How the value travels

**In the document.** Nodes that give values are allowed in the World Field and Local Field graph: math, time, curves, Game Inputs; nodes with Signals are not. A value of the Effect Graph crosses by name, with the Named Reroute that exists: declared in the graph of the effect, used in the Field graph. In a Local Field graph the names are those of its own Spawnable Group (or of the effect, when it stands there). Formulas in the boxes need nothing more: they work on any parameter with an input pin.

**In the converter.** A new pass beside `ConstraintMatrixLowering`, at the same place in the order, before any pass looks for Game Inputs, Owner Matrix or names:

1. It moves every node that feeds a number into the graph that owns the Field graph. From there they are ordinary nodes to all later passes. A name declared in the Field graph itself wins over the same name outside.
2. It ends each wired number in a node with an id made from the id of the Field card and of the parameter.
3. It records on the card which of its numbers are wired.

**In the package.** A row keeps its numbers as today, and behind them gets a list: which number, and the id of the node that gives it. For an unwired Field the list is empty (one byte).

**In Core.** At the capture of Fields, the owner of a Field reads the list with `valueComponents`, as renderer matrices, emitters and Constraint Shapes do, and writes the numbers into its `Definition`. There is no second path for live numbers.

The six rows of #561 are not used here: they carry values to one GPU program, while a Field is read by many on both sides, and its words are already sent each frame.

## 3. Time, readers and sharing

- **Which step.** The capture comes before the steps of the frame, so a Field has the numbers of the last finished step. That is the moment of its age and of the points it collects too. A Game Input that changes acts on Fields one step later than on a node in the Effect Graph. Fixed steps within a frame share one capture, as today.
- **The first step.** No node has a value before the first evaluation. `Player::begin` already does a step of length 0 before the effect enters its world, so its first shared capture finds values. Within that step of length 0 the capture stands behind the first evaluation and before the particles move (`SpawnableHost::captureAlone`). An effect that enters a world with no step done (the raw interface) gets its wired Fields from its second frame, and a Burst keeps its push until then. The number in the box is never used silently in place of a wire.
- **Groups.** The world of each Spawnable Group instance has its own copy of the table, and a Local Field can be read deeper inside. The live numbers and the state (begun, metres grown, pattern) therefore belong to the instance that owns the Field; readers below take them through the chain that gives them the owner's age today. A reader born later sees the same Field. An owner with live numbers needs a CPU world even without CPU particles (`NeedsWorld`).
- **Many effects.** Each effect has its own numbers. Others read the snapshot of the capture, so the order of the effects does not matter. The result depends on the steps and the inputs alone.
- **CPU and GPU particles.** The CPU reads the bound Field, the GPU the packed words; both are made from the same numbers. One case needs care: the shader multiplies Speed by time itself. With a wired Speed, Core sends the distance moved in the place of the time, and 1 for Speed.
- **Physics.** Radius, strength and direction of a push come from the same snapshot, so a live number reaches the engines without new code there. This lands after `fix/647-behaviour`, which changes the same function (`Frame::addAttractor`) and when a Burst sends its push.
- **Reach.** The snapshot holds the present reach. Search for near Fields, the words for the GPU, physics and Linger all use it. Fields give no bounds to drawing.
- **Warm-up and pause.** A warm-up captures before each of its steps, so numbers run with it. In a pause the values stand, as the age does.
- **Cost.** One read for each wired number, owner and frame. Nothing for a Field without wires, beyond an empty list.

## 4. What changes

| Place | Files (lines today) | Work |
| --- | --- | --- |
| Node files | `Editor/Assets/Nodes/WorldField*.json`, `Fluid2D.json`, `Fluid3D.json` | a pin for each live number |
| Places | `NodePlaces.cs`, `NodeAvailability`, the page made from it | value nodes without Signals in both Field graphs; Named Reroute in the World Field graph |
| Converter | new pass (about the size of `ConstraintMatrixLowering.cs`, 84); `WorldFieldTable*.cs` (1309) | move and bind; write the list; refuse a wire on a fixed number, with the reason |
| Core | `LbCpuParticlePackage.cpp` (993), `LbCpuParticles.cpp` (1234), `LbWorldField.h/.cpp` (1957), `LbSpawnableHostApi.cpp` (788) | read the list; numbers and state for each owner; Delay, Growth, Speed, Seconds as in section 1 |
| Editor | `LayerFlowView*.cs` (1378), Inspector boxes | see below |
| Hints and bakes | `FieldLingerHints.cs`, the previews of reach, the three bakers | a hint does not judge a wired number; a bake refuses one it would freeze |
| MCP, Carina | descriptions; the round trip of Field cards | wires and formulas on Field cards as on others |
| Plugins | none expected | |

**The flow of cards.** Today a wire dropped on a card takes the first pin that fits. With several number pins that would be a guess. So: a card shows a small pin for each *wired* number, at its left edge, with its name; the input at the top stays for Fields. A wire dropped on a card takes the only pin that fits, or asks with a list of names. The Inspector has the box, its formula and its pin as for every other card. Value nodes appear as small cards, as Owner Matrix and Transform do in this view now.

**What goes.** The rule that a Field graph holds only Fields. `burstSent` and `lastCaptureTime` beside the Fields: the push is in the one state of a Field.

## 5. Commits

Each lands alone, with the suites it touches.

1. This document.
2. **Core and package:** list, state for each owner, rules of section 1, first step. Tests in C++ for each rule, and that a wired constant gives the same bits as the same number in the box.
3. **Converter:** pass, pins in the node files, places, messages. Tests: each live number of each card; a Game Input, a name and a formula; a Local Field in a group, read by a group inside it; a placed effect.
4. **Editor:** pins on the cards, choice of pin, hints and bakes, MCP, Carina round trip, pages in English and Japanese, decisions skill.
5. **Samples and fixtures** made again, and one sample whose Field is driven by a Game Input.

2 and 3 change the package together: 2 alone writes an empty list (one byte) from the converter, so the tree works after each commit.

**For the engines:** two shared questions in the three of them.

1. A wired Radius and Strength, changed during play, read by CPU particles and by GPU particles, and the push of a Burst with a wired Delay.
2. A Game Input that drives Strength each frame acts exactly one step later than on a node, the same in all three.

## 6. Questions

All five are decided as recommended (2027-01-01), with two additions: the Thickness of Scene Depth becomes live through #561 in the same batch (`foundation-2.md`, P10), and a wire dropped on a card shows the name on its new pin at once, also when only one number fits.

1. **First step** of an effect that enters a world with no step done: wired Fields begin one frame later. *Recommended:* yes. The players of the three engines are not meant to be in this case; commit 2 checks it.
2. **Scene Depth, Thickness:** this Field has no row; its number is a constant in the shader of each reader. *Recommended:* fixed with a message now, and later with the values of GPU stages (#561). To make it live at once would be a second way for one number.
3. **Particle Field, Offset:** fixed for both sources, though a CPU source could follow it. *Recommended:* yes, one rule.
4. **Names for values of the Effect Graph:** Named Reroute instead of a new node. *Recommended:* yes.
5. **Pins on the cards:** only the wired ones, and a list when a wire is dropped. *Recommended:* yes; ten pins on each Primitive Field would hide the flow.
