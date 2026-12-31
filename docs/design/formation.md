# Formation: one after the other, arranged, and decided by time (#138)

> **Draft.** Nothing here is built. The user chooses between the ways below; until then only the section
> "Decided" binds. It is built after #562, #574 and #611, so that its drawing is written once.

## The question it answers

A **Point Set** says where the places are. A **Formation** says **what stands on each place, and how it looks at this moment**.

| In a Formation | Not in a Formation |
| --- | --- |
| A given number of members, each with a home place | Birth, death, lifetime |
| A look computed from time and from the member's number: position, rotation, scale, colour | Forces, collisions, connections |
| Any moment at once, without playing up to it | Anything that must know the frame before |

The working name is Formation.

## Decided

* What is different is treated as different: Formation is a domain of its own, not a setting of a neighbour that saves work.
* An **effector is an ordinary node or card**. It blends "as it was" and "changed" by a weight.
* A **Field answers where and how strongly**. It does not learn to rotate or to scale.
* The weight may come from a Field, the member's number, noise, sound, a Signal or a Code node. Weights can be layered.
* Members become particles through explicit data: position, rotation, scale, colour, velocity.

## What does it give beyond "particles that stay, a Point Set and a Field"?

This is the test the design has to pass. If the answer were "nothing", better particle nodes would be the right work.

| | Particles that stay | Formation |
| --- | --- | --- |
| Go to any moment, also backwards | Plays up to it | Direct: the look is a function of time |
| Velocity at the moment of release | A second formula, kept in step by hand | Follows from the motion |
| Orientation, number, word and line of a member | Carried through Attributes by hand | Part of the member |
| Lifetime, Emission, "never die" | Must be set, and can be set wrongly | Do not exist |
| Many members | One state per particle, kept every frame | No kept state. **Any gain in speed is not measured yet** |

The answer is "something" for logos, tiles and grids, above all because of seeking and of the hand-over.
It is **not** "everything": morphing between clouds of points is nearly enough as it is with particles, and liquid metal needs no Formation.

## Four ways to make one

The same three tasks are drawn in each way:

1. The letters of a logo come in one after the other.
2. A grid whose members rise and grow near a moving Field.
3. The logo breaks into particles, from the last letter to the first.

### A. A Formation Graph of its own (recommended)

A root graph per scope, like the Attribute Graph, with cards that run from top to bottom:
**Members** (which Point Set, and whether one member is a point, a letter, a word or a line), any number of **effector** cards, an optional **Release** card, and **Formation Output** with a name (`◉ Logo`).

* An effector card holds a list of weights with a way to layer them (Add, Multiply, Min, Max) and the change they drive. A small strip in the card shows who moves when. It is a picture, not a control.
* The Effect Graph draws a Formation by its name with a **Formation Draw** card. That card also has the **Released** output, which goes to a Particle.
* The border is the border of the graph: everything inside is decided by time alone, because nothing else can be placed there. Emission receives the released members through one node, **Released Members**.

*Cost: medium.* One more root graph (navigation, Outliner, checks, manual, the rule for where nodes may be placed), four cards, Formation Draw, the hand-over.
*Weak at:* branching, since the cards only run downwards; a calculation that branches lives behind "Edit Graph" of an effector. The place of making and the place of use are two screens.

### B. A Formation card in the Effect Graph, beside Particle

Opened, it shows four stages like a Particle: 1. Members, 2. Look, 3. Release, 4. Renderer. **Look** is a value graph per member, with a Member Input, a Member Output and an effector node (Blend Transform).

The border runs between stage 2 and stage 3, and the hand-over is a wire to the Particle next to it.

*Cost: medium.* No new root graph, but the card, its stages and three nodes.
*Weak at:* using one Formation in two places. Simple things need five or six nodes.

### C. A kind of Attribute card

Point Attributes that are computed again every frame. Particles that stay read them by their ID.

*Cost: small.* Point Attributes must run every frame and must be able to read a Field; World Field is a node of the particle stages today.
*Weak at:* everything after the look. Particles are needed to draw it, so there is no direct jump to a moment. Release and velocity are built by hand, and the border hides inside the particle's Update. It also goes against "what is different is treated as different".

### D. An editing view of its own

A stage shows the arrangement itself, with handles for the falloff, the order and the starting look. Below it is a strip with one row per member: pulling the slope changes Delay, pulling the end of a bar changes Duration. After the release a row is hatched, which shows the border better than any other way. The cards of way A stand at the left, and Stage / Both / Graph switches between the two.

**No second source of truth.** The view stores nothing of its own:

* Every handle and every bar writes one named input of one card, through the same command as the Inspector, so there is one undo.
* What the view shows is read from the cards again after each change.
* An input that is driven by a wire shows its handle locked. The view never cuts a wire.
* An effector whose inside was changed with "Edit Graph" shows no handles. Its card and its graph remain the way to change it.
* The handles of a Field write the inputs of the Field's own card.

*Cost: large.* All of A, and then the stage, the picking in 3D, the handles, the strip and their tests.
*Weak at:* thousands of members (the strip must show a selection), and anything that has no fixed shape. When the weight comes from a Field, the strip can only show the weight of the selected members as curves; there is nothing to pull.

### Side by side

| | A | B | C | D |
| --- | --- | --- | --- | --- |
| Cost | Medium | Medium | Small | Large, contains A |
| New things placed for task 1 | 3 cards, 1 in the Effect Graph | 1 card, 5 nodes | 1 card, 7 nodes, 5 in the particle | As A |
| Any moment at once (released particles excepted) | Yes | Yes | No | Yes |
| Velocity at release | Computed | Computed | By hand | Computed |
| The border is | The graph's border | Between two stages | Hidden in Update | The graph's border and the strip |
| Used again by name | Yes | Hardly | The points only | Yes |

The numbers of nodes are counted in the drawings, not in a finished editor.

## Recommendation

**Build A, and keep the road to D open.** A makes the border true by construction, a member can be used by name in several places, and its cards are exactly the data that D would need. D is attractive for letters, but most of its cost brings nothing for a grid driven by a Field.

The steps towards D are useful one by one, and work can stop after any of them:

1. The strip as a picture inside the effector card. This is part of A.
2. Handles for the Field and the effector in the existing preview. No new view.
3. The strip opened large, with Delay and Duration to pull.
4. Stage, strip and cards in one view.

Step 2 is the smaller first step: it shows whether handles are used at all before a view is built around them.

## Rules that hold in every way

* **One direction.** Formation → particles, never back. A Formation reads time, properties set by the game, the owner's matrix, assets, Point Sets, Fields and other Formations.
* **Only Fields that time decides.** Primitive, Procedural, Composite and SDF Fields can be weights. Fluid Fields, Particle Fields and what is derived from them keep a state.
* **A Point Set that depends on the frame before** has the same problem as such a Field, and the same answer applies.
* **A hit** reaches all members through a Field: a Primitive Field already has Shell, Growth and Delay, which make a ring that runs outward from a moment on.
* **Release** gives each member a moment. A released member is hidden, and its particles do not return when time runs backwards.
* **One node keeps its own instructions.** A list of layered weights is several nodes for the program too.

## Not solved yet

* Tiles on a ball need a new shape with centres, directions and neighbours. A ball cannot be closed with hexagons alone: twelve pentagons remain.
* For a wave of boxes: which wave the members follow, and where foam begins.
* How many members a frame can carry on each engine. This has to be measured with a first version.

## Questions to the user

1. Which way: A, B, C or D, and if A, is step 2 wanted soon after it?
2. May a Field with a state be a weight, if the Formation then carries a mark "cannot jump to a moment"? Recommended: no, at first.
3. Does a member appear again when time runs back over its release? Recommended: yes, as a setting on the Release card.
4. Is the velocity at release computed from two moments very near each other? Recommended: yes, because it works for every effector and also for Code nodes.
5. Does the game drive a Formation with one number, `Progress`, as in [motion-graphics.md](motion-graphics.md), or with play heads? Recommended: the one number.
6. Which pattern for the overview card?

## The Effect Graph card in the overview (#628)

Common to all patterns: a fixed size, a small picture of the graph made of card rectangles and wires only, one line of the user's comment, and icons with a number for CPU particles, GPU particles and Direct Draw. A zero stays in its place and is dimmed, so nothing moves. There are no tiles and no permanent explanations.

| Pattern | Size | Idea | Weak at |
| --- | --- | --- | --- |
| 1. Picture first (recommended) | 280 × 238 | Title and "Edit Graph" button in one row, a wide picture, the comment, the icons | The tallest of the three |
| 2. Smallest | 280 × 146 | Icons in a column beside a small picture; the whole card opens the graph | A large graph is only a shape |
| 3. Picture to the edge | 280 × 200 | Title and icons in the header, the comment in the footer | Nothing shows that it can be pressed |

Today's card is about 280 × 354. Pattern 1 keeps the button that people look for, and puts it where the neighbours have theirs.
