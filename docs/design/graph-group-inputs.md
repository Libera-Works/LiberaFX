# Graph Groups usable everywhere (#360)

One Graph Group should do in every place where an author can put nodes, with defaults that make it useful without a wire,
so that a function such as a wave is a group and not one more node. All parts are built; what the user
has not confirmed yet is marked.

| Part | What | State |
| --- | --- | --- |
| C | A pin of a group has a default: a number or a card inside | built |
| F | A choice that the numbers in the graph decide costs nothing | built |
| B | A group knows the places it can be used in | built; places: recommendation, not confirmed (1) |
| A | A Graph Group card in a GPU kernel | built; text: recommendation, not confirmed (5) |
| Wave | The bundled, locked group Wave | built; Shape: recommendation, not confirmed (4) |
| E | The standard modules written as kernel text become groups | built; decided (6) |

## C: the default of a pin

**Group Input** has an input pin, **Default**. What a pin of the group gives, the first that there is:

1. the wire outside, on the group's pin;
2. the value set on this use (the exposed setting of the Group Input's number);
3. the wire inside, on Default;
4. the number on the Group Input.

So a number typed on one use counts more than the card inside, and resetting it brings the card back. The group shows
`Speed = Time` for a pin that takes its value from a card. The pins of an Emission graph follow the same order. A Signal has no
default. Default takes a card of the group's own graph, so it is worked out in the place where the group is used: Time is the time there.

**Group selected nodes** (#358) makes the pins itself (`Editor/Models/Graph/SelectedCards.cs`, shared with Turn into code): a value read from outside is one
Group Input and a value read outside is one Group Output. In a CPU program each pin is one copy of its value, so cards that are only to be easier to read
go into frames (**Divide by the frames**), which cost nothing, and cards that are used again go into a group.

The number stays under "▸" of the Group Input, so the card has the size it had and no graph needs a new layout.

## F: choices that are fixed

A **Select** or an **Enum Select** whose choice is a number (on its pin, from a card, through reroutes, group pins, a setting of
the group with another value on each use, or another settled choice) keeps only the chosen input. The nodes only the other
inputs read go with it, on the CPU, in both Render Graphs and in Emission. What the game, the clock, a particle or a Spawn Input
decides stays a choice at runtime, also when it has a default number.

- It runs on the document as it was authored, before every other step (`Converter/Cpu/FixedChoiceLowering.cs`, called by
  `SpawnableGroupPackage.Compile` and `VfxProgram.Compile`). Later steps stand live values in as Float cards, which look like numbers.
- The pass removes the unread nodes itself, because later passes keep a node that can fail (a division). Only what a removed wire read
  goes; a card that nothing read before stays.
- Without it the CPU computes all inputs of a plain Select; an Enum Select computes only the chosen branch, but all branches are in
  the program. An Enum Select has no place in a GPU Render Graph yet.
- At runtime a branch of an Enum Select holds back everything that depends on it, also Signals and writes. So an Enum Select is settled only
  when its other branches are plain values that nothing else reads; otherwise, also with a group inside such a branch, it stays a
  choice at runtime. A plain Select holds nothing back and is always settled, so it is the better one for the settings of a group.
- An Enum Select whose chosen branch reads **Branch Time** stays: only the running choice knows when the branch began.
- In the Effect Graph a settled choice is one copy, because the editor shows the value of every card there. In a GPU Render Graph it is nothing.
- In the live preview another choice compiles again; a number on the chosen side is sent as before.
- The 315 packages of the samples (43 samples have groups) are the same bytes as before.

## B: the places of a group

The places are worked out from the nodes inside, and the author can only narrow them (**recommendation, not confirmed**). Spawn and Update are separate places
(decided), for nodes too: Variables and Particle Path Position are offered in Update only.

- `Editor/Models/Graph/GroupPlaces.cs` asks `NodeAvailability` about every node inside, also in groups inside, and keeps the answer per graph.
- The author's choice is `GraphSnapshot.GroupPlaces`, saved with the group and its library asset. While every place where the group works is
  chosen nothing is stored, so a node added or removed later decides again.
- The Node List and the search offer a group only where it works. Placing it elsewhere is refused with the name of the node inside; a paste
  gets the red frame, and a compile the error of `NodeAvailability`. The Inspector (**Usable in**) and MCP (`libera_graph_set_group_places`) show and set the places.

## A: a group in a GPU kernel

A card in the kernel that is expanded first, with the table that already translates nodes for the GPU Render Graph, so there is
one definition (`GpuKernelGroups`, `GpuRenderGraph.Kernels.cs`).

- The group is a **node of the GPU Particle's graph**, as a renderer is. Opening it, links to the library, locks and the settings of each
  use therefore work as everywhere. The card (`Group`, op 86) names that node and the pin of each input. Each output pin is a node of the
  kernel (`GroupOutput`, op 87) that is drawn on the card, so a wire of a kernel still names one node with one type.
- Pins are Float, Vector2 to Vector4, Color and Bool. A Float goes into a vector pin, as for a GPU operation.
- `GpuKernelGroups.Expand` runs before everything else reads a program: the settings of the use, choices that are fixed (F), borders of
  inner groups and defaults (C), then only the nodes that a used output needs. Ids come from the card and are the same every time.
  A package never has the two operators; one that is left is an error.
- `gpuSpawn` and `gpuUpdate` offer the nodes of the GPU Render Graph, without those that read what is drawn, and Particle Age, Particle Stage
  Input, Random Scalar / Vector3 / Unit Sphere / In Sphere, F-Curve and the Enum nodes. Random draws the CPU's numbers.
  Particle Stage Input gives what a GPU particle has too; another pin is an error that says to wire the attribute in from outside.
- A pin that the group no longer has stays on the card while a wire uses it, and is an error there.
- The text of a kernel with a group shows the nodes that run, and cannot be edited at first (**recommendation, not confirmed**).
- Left out: **variables (D)** in such a group, because Set Variable needs a Signal and a kernel has none;
  Emitter State Input, whose values the kernel can wire in.

## Wave

A bundled, locked Graph Group that an author can open and copy: [wave.md](wave.md). Its input Time has the default Time, the time of the effect; for a wave over a
particle's life the author wires Particle Age. Shape is a setting on the card, not a pin (**recommendation, not confirmed**), so F leaves only the chosen formula.

## E: standard modules

The standard modules are groups, so a kernel uses the same ones as a CPU particle; the second library, which held them as kernel text, is gone
([gpu-standard-modules.md](gpu-standard-modules.md)). The user's rule is never to maintain both (2026-12-23). Kernel text itself stays.

- Before the old library went, every module was compared with its group in a kernel: 200 random particles each, with the module's numbers and with others.
  Fifteen of the 16 give the same values (at most 6e-8 apart). Inherit Velocity is up to 6e-6 apart: it moves the particle's place with the emitter's
  Delta Matrix, as the CPU does, where the text took the emitter's place alone.
- What it costs, in instructions of the kernel: most modules take 0 to 5 more than the text did (of 12 to 50), Kill in Box 2 fewer. Inherit Velocity takes 40
  instead of 10, once for each particle, at its birth. A number that is spread to a vector only for arithmetic goes in as the number, because the GPU
  spreads it itself (`GpuKernelGroups.Spread`), and an F-Curve that stays level is a number.
- **Delta Time** in a kernel group is the step's delta time; **Emitter Input** gives its two matrices and the time.

## Questions

| | Question | Answer |
| --- | --- | --- |
| 1 | Are the places worked out, and can the author only narrow them? | yes: recommendation, not confirmed |
| 4 | Is Wave's Shape a setting on the card, not a pin? | yes: recommendation, not confirmed |
| 5 | Is the text of a kernel with a group read-only at first? | yes: recommendation, not confirmed |
| 6 | Are the kernel text modules replaced by groups, last and one by one? | yes (user, 2026-12-23) |

`Tests/GroupInputDefaultTests.cs` (`--group-inputs`) checks C and F, with values from the runtime; `Tests/GroupPlacesTests.cs` (`--group-places`) checks B; `Tests/GpuKernelGroupTests.cs` (`--kernel-groups`) checks A: the same group in a CPU and a GPU particle gives the same values, and every node that is offered compiles.
