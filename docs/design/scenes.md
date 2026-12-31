# Scenes: sub graphs that follow each other in time (#360)

**Status:** design, 2026-12-31. Nothing of the card is built; built after the first release (user, 2026-12-25). The issue calls it *Phases*; section 7 says why the card should be called **Scenes**.
Marked: **decided** (the user, in the issue), **recommended** (this page), **tried** (run for this page).

## 1. What exists, and what is missing

| Wish of the issue | State |
| --- | --- |
| A sub graph used like a function: called often, with other inputs, one place to change it | **Done.** Graph Groups: in every place, GPU kernels too, with defaults, versions and a library ([graph-group-inputs.md](graph-group-inputs.md)) |
| Its variables belong to each call | Done on the CPU. In a GPU kernel a group cannot have variables yet |
| Choose one of several values | Done: **Select** ([value-logic.md](value-logic.md)). It calculates every input |
| Phases with a clock | Only Start, Loop and End of a whole effect or instance: fixed in number and name |
| Remember what happened | Done: **Variable** ([variables.md](variables.md)), except in Spawn |
| **As many scenes as wanted, one after the other, each a graph of its own** | **Missing.** Today it is built by hand |

What "by hand" costs is seen in the Update of `CpuDroneShowBreak`: 127 lines for 420 drones. Five times the same three cards (when does it begin, blend the goal, blend the colour), five start times that have to be added up by the author, and every name of a figure in four places.
The groups did not help there: what is missing is the clock and the choice, not the call.

So **only one card is left to build**, and no part of an engine or of Core.

## 2. What the user sees

A card with a list. Each row is a scene; a double click opens its graph, as with a group.

| Scene | Ends | Seconds | Blend in |
| --- | --- | --- | --- |
| Globe | Time | 6.5 | 1.6 |
| Heart | Time | 6.5 | 1.6 |
| Helix | Signal or time | 6.5 | 1.6 |
| Landing | Signal | – | 1.6 |

- **All scenes have the same inputs and outputs** (decided). They belong to the card: an output added there appears in every scene, with the default value until it is wired.
- **In a scene** stands the card **Scene Time**: Seconds since it began, Progress (0 to 1), and its number. Without a length Progress is 0 (decided).
- **Ends** (decided): Time, Signal, or the earlier of both. **After the last**: stay there, or begin again.
- **Clock**: an input. Without a wire it is the age in a particle and the time of the effect elsewhere. A clock of the author's own gives every particle its own delay.
- **Change** (Signal) and **To** (decided): without a wire on To, a setting says where to: Next, First or a scene by name. With a wire it is a number, read when the Signal arrives, from 0, rounded and limited as in Select.
- **Outputs**: those of the scenes, and Current, Seconds, Progress, Entered. **Entered** fires when a scene begins, the first one too.
- In a GPU kernel Change is a condition that counts when it goes from False to True (decided), and Entered is a Bool that is True for one step.

### Example

The show again. One group *Figure in the sky* takes a Point Set, a colour and the place in the line; each scene is that group with other settings. The Update then has:

```text
ownTime = timeOfTheEffect - ownDelay
show    = scenes(Clock: ownTime, Place: placeAlongTheLine)
goal    = transformPoint(matrix: emitterInput, point: show.Goal)
```

The start times are gone: a scene made two seconds longer moves all later ones. The other rules of that sample (visitor, falling, blinking) stay as they are. Estimated: 127 lines become about 70, in the stage and the scenes together.

## 3. How it works

**The converter writes the card out into ordinary nodes**: one Graph Group per scene, the clock, and a chain of Selects for each output. Nothing new in Core, the package or an engine. Every node keeps its owner, `…/show/Heart/…`; what the card itself adds belongs to the card.

### The clock remembers only the last Signal

The plan of 2026-12-25 kept the present scene and its start in variables and changed them when the time was up as well. This page has a simpler rule:

> What is kept is **which scene the last Signal chose, and when**. The present scene and its seconds are always calculated from that.

With the lengths added up (constants, known to the converter), the position is *start of the chosen scene + clock − time of the Signal*. It stops at the first scene from there on that waits for a Signal, or at the last one, or begins again. This gives, without a rule of its own for any of them:

- **time alone needs no memory** (decided): the chosen scene is the first, the time 0;
- a scene begins at the exact time, also in the middle of a step, and a long step may pass several short scenes;
- there is one Set for each variable, which a GPU kernel demands: it refuses two;
- the result does not depend on the frame rate, apart from the time of the Signal itself.

**Tried** (a small program beside this page): 20,000 random lists of 1 to 6 scenes, with and without beginning again, 25 steps each with Signals between them, against a simulation that goes from scene to scene. 500,000 steps, none different.

| Memory for each particle | Bytes |
| --- | --- |
| Time only | 0 |
| With Change | 8 |
| … and a blend: the scene that was left, and its seconds then | 16 |
| Entered is wired | + 4 |
| On the GPU, Change: the condition of the step before | + 4 |

(The issue said 12 with a blend; the seconds of the scene that is left were missing there. Without them its picture would jump when the blend begins.)

### Rules

- A Signal counts from the next step on, as every Set Variable does.
- A scene that ends by Time only lets no Signal in, whatever To says. The card says so when Change is wired and no scene can hear it.
- Two Signals in one step: both read the same present scene, so Next goes one further, not two (asked for in the issue). With different goals the later one counts.
- Time and Next in the same step: one change. Next is not counted in a step whose scene began in that step.
- **Blend**: for its seconds both scenes are calculated, the old one going on. Numbers, vectors and colours blend; Bool, Int and Matrix change at once. Two choices of curve: even, or soft at both ends (default).
- A Signal during a blend starts a new blend, from the scene that was being entered (recommended in the issue). A small jump can be seen; the page for users says so.
- A scene that is entered from itself starts again without a blend: one graph cannot have two times at once.
- **Lengths are numbers on the card** or settings of the group around it, so that they are constant while playing. A length that changes in play would move scenes that are long over. A clock that runs slower or faster does what authors want from it.
- **Seek**: the preview plays again from the start, so Signals of the timeline come back. Ones sent by hand do not.

### Cost

Every scene is calculated, on the CPU too, and the choice comes after it. The card shows the sum. This is acceptable for goals and colours, and the wrong tool for ten heavy noises.
Calculating the present scene only (later) is possible where all particles are in the same scene at once, as for the owner's phase, which makes a plan for each branch. It needs a measurement first.

### Where it can stand

| | Time | Change |
| --- | --- | --- |
| Effect Graph, Spawnable Group, Emission | yes | yes |
| CPU Update, GPU Update | yes | yes |
| Spawn, Render Graph | yes | no: nothing can be remembered there |
| In a Graph Group in a GPU kernel | yes | no, until groups may have variables there |

## 4. Saving

```text
show = scenes(Clock: ownTime, Place: placeAlongTheLine, afterTheLast: .Stay)
```

The rows stand under the name of the card in `data`, like the keys of a curve: id, name, how it ends, seconds, blend. The graphs are `graphs/Drones/update/show/Globe` and so on. A goal chosen on the card is saved as the id of the row, so that moving rows breaks nothing (decided).
Files of today have no such card: no step of `file-conversion.md` is needed.

## 5. Order

| | Piece | Size | |
| --- | --- | --- | --- |
| 1 | Card, rows, shared pins, clock by time, Scene Time, on both sides | ~2,000 lines | together with 2 (decided) |
| 2 | Change, To, Entered | ~700 | |
| 3 | Blend | ~400 | |
| 4 | `CpuDroneShowBreak` rebuilt; the same picture before and after | ~200 | ends the first version |
| 5 | Rows as bands in the timeline, with ends to pull | ~600 | later |
| 6 | Only the present scene on the CPU | not estimated | later, measure first |

Lines are estimates of the issue; 3 is larger because of the memory above.

Files: `Editor/Models/Graph/ScenesSchema.cs`, `Converter/Cpu/ScenesLowering.cs` before groups and variables are opened (one text for both sides; `GpuKernelGroups.Expand` calls it), `Converter/Compiler/Language` (call and `data`), `Editor/Views/Graph` (the list on the card), `NodeAvailability`, `cpu-gpu-parity.md`, a page `docs/site/scenes.md`, AI tools through the ones for groups.
The graphs of scenes can later be shown as text with no extra work, as a Code node is a view of a group ([code-node.md](code-node.md)).

**Tests**

- The clock against the simulation, as above, but on converted packages: CPU batch, interpreter and the lowered kernel.
- A list with time only has no variable in the package.
- Frame rates of 10, 30 and 144: the same scene and seconds at the same time.
- Two Signals in a step; time and Signal in a step; To out of range; a moved row; a row that a saved goal names is deleted.
- `--ir-owners` over the sample: each node of a scene keeps its own instructions.
- One engine question: number, seconds and Entered on both sides.

## 6. Start, Loop and End

They stay (recommended). They say what the **owner** is doing: End begins when the game asks for it, and an effect lives until End is over. A list of scenes says what a **value** is doing and ends nothing. An effect often needs both: the show goes on while the effect is in Loop, and its lights go out in End.
So Enter Start, Enter Loop, Enter End, Current Phase and Phase Time are not replaced. One sample and one built-in module use them. To follow the phases with scenes: wire the Signal of the phase to Change.

## 7. Decisions

| | Question | Recommended |
| --- | --- | --- |
| 1 | What can stand in a scene? | values only. Particles are born outside, by Entered |
| 2 | All scenes calculated in the first version? | yes, with the cost on the card |
| 3 | Start, Loop, End as a special case of this? | no, section 6 |
| 4 | The name | **Scenes**. *Phase* is already the word for Start, Loop and End, and two meanings of it would stand in one node list. *Scene* is the word in Scene Depth, too, but nobody would look for that here. Japanese: 場面 |
| 5 | A scene begins at the exact time | yes; it comes free with the clock above |
| 6 | A Signal during a blend | blend anew from the scene being entered |
| 7 | Bands in the timeline | later |
| 8 | Lengths that can be wired | no; a wired Clock instead |

**Only the user can say**, and before building: 1, 3 and 4. The rest can follow the recommendation.

## 8. Not in it

Scenes that give birth, play sounds or send Signals; other inputs or outputs for each scene; scenes in scenes by a feature of its own (a Scenes card in a scene works, as groups do); a graph of states with arrows between them.
