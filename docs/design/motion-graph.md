# Motion graph: the preview's movement made in a graph (#187)

Status: stages 1 and 2 are written, 2026-12-23; §6 says what is tested. The decisions are in §8. Statements marked **[code]** were read in this
repository at `4babe265c`.

This page is about the **preview** only: how the owner of the effect moves while the author watches. Movement inside an
effect (letters, logos, UI) is [motion-graphics.md](motion-graphics.md).

## In short

- **Preview motion** gets one more choice: **Graph**. The author presses *Edit Graph* and wires where each copy of the effect stands.
- It is a small value graph like Point Attributes. It runs once for each copy, and it depends on nothing but the time, the loop
  and the number of the copy. So scrubbing always shows the same place.
- **No new evaluator, no new wire format, no change in an engine.** The Render Graph evaluator of Core runs it, and the matrices go out
  as today's `preview_motion` message.
- **Three of the present choices become graphs** (Circle, Sphere, Random scatter), so their formulas are not kept twice.
- It is saved in the project and never exported.

## 1. What is there today

`preview_motion` carries 1 to 64 owner matrices, and the three engines place one instance for each **[code]**. The editor makes the
matrices in `PreviewMotionEvaluator.cs`, in C#:

| Choice | Made by | With this design |
| --- | --- | --- |
| Stationary | – | stays |
| Circle, Sphere | a formula in C# | become ready-made graphs (stage 2) |
| Random scatter | a formula and a random generator of its own in C# | becomes a ready-made graph (stage 2) |
| Drag by hand | the mouse | stays: a hand is not a formula |
| Path | points that are typed or clicked on the pad | stays: its points are data, and the pad is its editor |

What nobody can do today: a shot that flies and falls, several copies that each move, copies in a ring or a row, a jump to
another place, a shake, a turn around the own axis.

## 2. The graph

**Input: one new node, Preview Copy.**

| Output | Type | Meaning |
| --- | --- | --- |
| Index | Float | number of this copy, from 0 |
| Count | Float | how many copies play |
| Loop | Float | how often the timeline has started again, from 0 |
| Seed | Float | a number that differs for each copy and each loop |

**Time** needs no pin: the node **Time** gives the seconds of the timeline, and an F-Curve without a wire follows it, as everywhere.

**Random** nodes without a wired Seed read the Seed of Preview Copy. So each copy gets its own place, and a new one in each loop, as Random
scatter does today. To keep the places, wire Index into Seed.

**Output: Matrix.** The place, turn and size of the copy's owner in metres, Y up. Without a wire the copy stands at the origin.

**How many copies** is the number in the Preview motion panel (1 to 64; the same number as for Random scatter), not an output: another number starts every copy again **[code]**, so it
must not change by itself while the preview plays.

**All the other nodes are the pure value nodes that a Point Attributes graph has:** math, vectors, matrices, F-Curves, random numbers, noise, Select, Ease,
Graph Groups. Nodes that remember something (Delay, Previous Value, Loop Clock) and Signals are not offered: the place of a copy must be the
same when the author scrubs back. The rule is a new place, `previewMotion`, in the node files ([node-availability.md](node-availability.md)), so menu, search,
MCP and the compiler all keep to it.

Examples:

- *A shot:* Time → Multiply (speed) → X; Time² × −4.9 → Y; Transform → Matrix.
- *Eight copies in a ring that turns:* Index ÷ Count × 360 + Time × 45 → angle; Sine and Cosine → X and Z.
- *A jump every second:* Floor(Time) → Seed of Random Vector3.

**Not in the graph:** values of the effect or of its particles (the motion would then depend on what the effect did before), and the place of the
mouse (Drag by hand is there for that).

## 3. Who computes it

**The Render Graph evaluator of Core.** Point Attributes and Custom Topology already work this way **[code]**: their graph is compiled by
`RenderGraphCompilation`, and a few inputs are slots that the caller fills. The C ABI has all that is needed:

| Call | Used for |
| --- | --- |
| `libera_render_graph_create` | once after each edit |
| `libera_render_graph_set_time` | the time of the timeline |
| `libera_render_graph_evaluate` | all copies in one call; the slots hold Index, Count, Loop and Seed |

- It has no state, so any time can be asked in any order.
- It gives the bits of the game: the same math, the same random numbers, the same curves.
- An output of a Render Graph is a number or a vector of 2 to 4; a Matrix is refused (`RenderGraphContract.Width`). So the compiler puts a Matrix Axes node before the output, as other
  lowerings do, and declares four outputs of three numbers: X axis, Y axis, Z axis and place. Their space is None, so nothing is converted for an engine. The caller puts the 16 numbers
  together (`PreviewMotionCompilation`, `PreviewMotionPlayer`).

Two other ways were looked at and are not taken:

| | Why not |
| --- | --- |
| An evaluator in C# | C# never computes again what the runtime computes (decided 2026-12-17). It would be the third evaluator |
| A small effect with an Output Property, played by the editor's native host | It has a state and a clock that only goes forward, needs one host for each copy, and has to be played again after each scrub |

**When it goes wrong.** When a graph does not compile, the last one that did goes on playing, and the panel shows the message
with a button that goes to the node. A copy whose numbers are not finite stays where it was; the panel says nothing about that. A place outside ±1000 m is moved to the limit, as today. The effect itself never fails because of its preview motion.

## 4. Where it is saved

**In a hidden container node at the root of the document**, as the Attribute Graph and the World Field are: kind `PreviewMotionLayer`, at most one.
Editing, undo, copy and paste, search, layout, and the MCP tools for nodes then work without a line of their own. As a field of the `PreviewMotion` record,
the graph would need its own copy of each of these.

- **Never in a package.** One function takes the container out before anything else looks at the document. The compiler, the preview sender, the
  dependency list, the cost statistics and the Effect node (an effect placed in another one) all start behind it. A test compiles each sample with and without a Motion
  graph and compares the bytes.
- Editing it, or changing the motion's settings, does not send the effect again; only the matrices change (`PreviewHost.Publish`).
- `PreviewMotion` keeps the choice and the number of copies.
- The container stays when the author picks another choice, so going back loses nothing. A graph that was never edited is not saved.

## 5. The editor and MCP

- **Preview motion** panel: the list gets **Graph**, with **Count** and **Edit Graph** beside it. The motion pad shows the copies as dots, as for the other choices.
- **Edit Graph** opens the ordinary graph editor at the container, with the usual path at the top to go back. There is no window of its own.
- A new graph starts with Preview Copy, Time and the output, already moving: a ring that turns. An empty graph teaches nothing.
- **Stage 2: "Edit as graph"** beside Circle, Sphere and Random scatter turns the choice into a graph that the author may change.
- **MCP:** `libera_preview_motion` takes `kind: "graph"` with `scatterCount`, and `asGraph` for *Edit as graph*. The answer has `graphNodeId`, the node to enter. The nodes are made with the tools that every graph has. The answer already lists the current
  matrices, so an agent can check its motion without a picture. No new tool.

## 6. Stages

| | Content | Size | Engines |
| --- | --- | --- | --- |
| 0 | **Godot forgets the lingering wind** when the preview starts over (§7) | about 80 lines, half of them the test | Godot |
| 1 | The place, Preview Copy, the container, the compile step and the calls to Core, *Graph* in the panel, MCP, docs EN and JA, operator skill | about 10 files, 700 lines with tests; two node files | none |
| 2 | Circle, Sphere and Random scatter are ready-made graphs with their settings; their C# formulas and the random generator go; *Edit as graph* | about 300 lines new, 150 gone | none |

**Tests for stage 1:** a ring of eight against numbers written by hand; the same time asked twice, forward and backward; Random without a wired Seed gives new
places in each loop; the package bytes with and without the graph; a broken graph keeps the last places; undo, save and load; each refused node says why. The three engines
need no new test: what they receive does not change.

**Stages 1 and 2 land together.** Stage 1 alone would leave two ways to make a circle.

**Tested:** the .NET suites (`--preview-motion` holds the list above). Nobody has looked at a Motion graph in the previews of the three engines yet; they get the same
matrices as before. Stage 0 has a check in Godot (§7).

## 7. The lingering wind in Godot

The issue says: Godot's preview keeps lingering wind after a restart. **It was still true.** The preview plays in the tree's shared effect world
(`__LiberaFxSharedWorld`), which stays when the preview starts over. Core clears the wind for an effect that plays alone, but not in a shared world **[code]**. Unity throws its
preview world away on a restart, and Unreal resets it.

**The repair** is a commit of its own and lands by itself. Every way to start over goes through `_build_copies` in `liberafx_package_preview.gd`; it now calls `_clear_lingering_wind`, which clears
only the wind. The world itself is not made anew: in Godot it also holds the shared points, the shapes of the Field nodes and the global values of everything else in the tree, and
those would be lost. When the preview plays inside a scene with other effects, their lingering wind is cleared too; it builds up again
while they blow.

`package_preview_smoke` plays 0.1 s of wind with Linger, seeks back, plays it again and wants the same wind.

## 8. Questions and what was decided

These are decisions of the coordinating agent, taken by the recommendation while the user was away (2026-12-23). They are not the user's words; the user may change them.

1. **Is the Motion graph wanted now, or when somebody misses it?** Decided: now. (The recommendation had been after the release candidate.)
2. **May Circle, Sphere and Random scatter become ready-made graphs?** Decided: yes, as recommended. Shown to the user on 2026-12-23, no objection.
