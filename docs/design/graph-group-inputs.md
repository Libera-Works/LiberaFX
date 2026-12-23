# Graph Groups usable everywhere (#360)

One Graph Group should do in every place where an author can put nodes, with defaults that make it useful without a wire,
so that a function such as a wave is a group and not one more node. Parts C and F are built; the others are decided in
outline or wait for an answer.

| Part | What | State |
| --- | --- | --- |
| C | A pin of a group has a default: a number or a card inside | built |
| F | A choice that the numbers in the graph decide costs nothing | built |
| B | A group knows the places it can be used in | waits for question 1 |
| A | A Graph Group card in a GPU kernel | after B; waits for question 5 |
| Wave | The bundled, locked group Wave | after A; waits for question 4 |
| E | The standard modules written as kernel text become groups | last; waits for question 6 |

## C: the default of a pin

**Group Input** has an input pin, **Default**. What a pin of the group gives, the first that there is:

1. the wire outside, on the group's pin;
2. the value set on this use (the exposed setting of the Group Input's number);
3. the wire inside, on Default;
4. the number on the Group Input.

So a number typed on one use counts more than the card inside, and resetting it brings the card back. The group shows
`Speed = Time` for a pin that takes its value from a card. The pins of an Emission graph follow the same order. A Signal has no
default. Default takes a card of the group's own graph, so it is worked out in the place where the group is used: Time is the time there.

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
- An Enum Select whose chosen branch reads **Branch Time** stays: only the running choice knows when the branch began.
- In the Effect Graph a settled choice is one copy, because the editor shows the value of every card there. In a GPU Render Graph it is nothing.
- In the live preview another choice compiles again; a number on the chosen side is sent as before.
- The 315 packages of the samples (43 samples have groups) are the same bytes as before.

## B: the places of a group

The places are worked out from the nodes inside, and the author can only narrow them (**question 1, open**). Spawn and Update are separate places
(decided). The Node List then shows a group only where it works, and a wrong place names the node inside that does not fit.

## A: a group in a GPU kernel

A card in the kernel that is expanded first, with the table that already translates nodes for the GPU Render Graph, so there is
one definition. Still missing in the table: Time, Particle Stage Input, Emitter State Input, Random Float, Random Unit Sphere and
F-Curve; wires of a kernel must also name an output pin. Only the nodes that a used output needs are expanded, with stable ids made from the card.
Each use of a group has its own variable memory (D). A kernel with a group cannot be edited as text at first (**question 5, open**).

## Wave

A bundled, locked Graph Group that an author can open and copy. Its input Time has the default Time; for a wave over a
particle's life the author wires Particle Age. Shape is a setting on the card, not a pin (**question 4, open**), so F leaves only the chosen formula.

## E: standard modules

The modules written as kernel text are replaced by groups last, one by one, each with the same values and no more instructions (**question 6, open**).

## Questions

| | Question | Recommendation |
| --- | --- | --- |
| 1 | Are the places worked out, and can the author only narrow them? | yes |
| 4 | Is Wave's Shape a setting on the card, not a pin? | yes |
| 5 | Is it all right that a kernel with a group is not editable as text at first? | yes |
| 6 | Are the kernel text modules replaced by groups, last and one by one? | yes |

`Tests/GroupInputDefaultTests.cs` (`--group-inputs`) checks C and F, with values from the runtime.
