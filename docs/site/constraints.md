---
title: Constraint Solver
---

[Home](index.md) · [Constraint](constraint.md) · [Topology Graph](particle-topology.md) · [Particles](cpu-particles.md)

# Constraint Solver

> **For:** effect artists who make ropes, cloth and chains. What is in the samples, how to build one, every setting, and how much can be joined. To see what you can make, start with [Constraint](constraint.md).

The **Constraint Solver** pulls joined points back to the distance they had when their link first appeared. It reads from a ◆ topology which points are joined, and it serves particles and Point Sets.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Try the samples

![Constraints: CpuConstraintRope (first particle pinned) and CpuConstraintCloth (14x10 top row pinned with Bend and Wind)](images/diagrams/constraints-rope-cloth.png)

Open `Assets/Samples/CpuConstraintRope.lfxproj`, `CpuConstraintCloth.lfxproj`, `CpuConstraintClothOnBall.lfxproj` or `DirectRubberBand.lfxproj` (or ask AI Chat or an MCP client to add them):

- **CpuConstraintRope**: 24 particles born in a horizontal line. The particle's Topology Graph joins them with **Chain** into ◆ Rope links; the first particle is pinned and the rest swing down like a rope. A Ribbon renderer draws ◆ Rope links with strands, and only the last particle shows a sprite: the ball at the end.
- **CpuConstraintCloth**: a 14 × 10 sheet hung from its pinned top row. ◆ Cloth links joins each particle to its right and lower neighbours (two Custom Topologies merged), ◆ Cloth bend to the ones two away; a gusting wind blows it.
- **CpuConstraintClothOnBall**: a loose 28 × 28 sheet falls on a ball and a floor. Two **[Constraint Shape](#constraint-shapes)** cards above the Constraint Solver hold every point outside both, so the cloth lies on the ball and folds.
- **DirectRubberBand**: no particles at all. A Disk's rim is a Point Set, **Constrain Points** makes the Constraint own its points, Point Order joins them into the closed ring ◆ Band, and a Direct Ribbon draws it. The ring hangs from two pinned points like a rubber band.
- **DirectSharedChains**: no particles either. One effect hangs the chain of every chandelier in the level and a Field sways them ([shared points](#shared-chains)). It shows nothing until the game gives the points.

## Particles

### 1. Lay the particles out in Spawn

Spawn them all at once with **Burst** set to the particle count (and Rate 0), so the whole shape is there from the first step. **Particle Stage Input → ID** counts from 1 for the first particle; subtract 1 to get the spawn index `k`.

- **Rope:** put particle `k` at `k × spacing` along a line.
- **Cloth:** with rows of `width` particles, the column is `k mod width` (**Modulo**) and the row is `(k − column) / width`. Put the particle at `(column × spacing, −row × spacing, 0)`.

### 2. Link them with a topology {#link}

In the particle's stage **Connect**, press **+ Add ▸ Topology**, open its **Topology Graph** with **Edit Graph** and join the particles into a ◆: **Chain** for a rope, **Custom Topology** (Link To) for a grid, **Spatial** for whatever is near, and so on. Every rule that joins two points gives links: Chain, Point Order, Spatial, Propagation, Shortest Path, Sequential and Custom. **Trail** and **Radial** join no particle pairs and are refused. A **Merge** of several rules gives all their links.

A new particle's links rest at the distance it has from its partners when it is born, so the shape you lay out is the shape that the Constraint keeps. When two older particles are joined later, for example by **Spatial**, the link keeps the distance at which the Constraint first finds them.

### 3. Pin particles with InvMass {#pin}

Open the advanced pins of **Particle Stage Output** in Spawn and wire **InvMass** (inverse mass). 1 is the default: the particle moves freely. 0 pins it: the solver never moves it. Values in between make a particle heavier. A negative or non-finite value also pins the particle.

- Pin the first particle of a rope: `InvMass = min(k, 1)` (**Min** with B = 1).
- Pin the top row of a cloth: `InvMass = min(row, 1)`.

A pinned particle still runs its own Update, so you can animate it. To keep it still, scale your forces by InvMass in Update: read **Particle Stage Input → InvMass**, turn it into a vector with **Scalar To Vector3**, and multiply gravity (and wind) by it before **Integrate Motion → Acceleration**.

The advanced pin **RestScale** beside it scales the rest length of a particle's links: a link uses the mean of its two ends. 1 is the default, 0.5 on every particle halves the links, and a negative value counts as 0. Write it in Update to tighten or loosen a rope over time.

### 4. Put a Constraint below the Topology {#solver}

In the particle's Flow, the stage **Connect** comes after **Update**. Press **+ Add ▸ Constraint** there, below the **Topology** card. The new card already has a **Constraint Solver**, which takes the nearest ◆ above it. **Edit Graph** on the card opens it; there you can choose another ◆ under **Stretch links**.

[![The stage Connect of a CPU particle: a Topology card, a Constraint card that uses its links, and a second Topology card](images/editor/cpu-particles-connect-en.png)](images/editor/cpu-particles-connect-en.png)

In the graph of the card, [Constraint Shapes](#constraint-shapes) stand above and one Constraint Solver at the bottom. There is nothing to wire from Update, and no math goes in there but the matrices of [shapes that move](#moving-shapes); write `InvMass` and `RestScale` in Spawn or Update. A Constraint without a Constraint Solver does nothing.

A Constraint always runs, once a step, after every particle has finished Update. It corrects the positions, and sets each linked particle's velocity from how far it moved in the step. A particle without live links keeps the position and velocity its Update gave it.

| Setting | Meaning |
| --- | --- |
| **Stretch links** | The ◆ whose links keep their length, from a Topology above this Constraint. |
| **Bend links** | Optional second ◆, solved with Bend Compliance (for example links two apart), so the shape resists folding. |
| **Tether links** | Optional ◆ whose points only may not go too far apart. See [Tethers](#tethers). |
| **Iterations** (1–32) | How many times each substep corrects the links. More iterations bring the links closer to the stiffness Compliance asks for. |
| **Substeps** (1–8) | Splits the step into smaller ones, so fast motion and long ropes hold better. The solver runs Substeps × Iterations passes. |
| **Compliance** | Stiffness: 0 keeps the links at their length, larger values let them stretch like elastic, the same amount at any Iterations, Substeps or frame rate. |
| **Bend Compliance** | The same for Bend links (default 0.001). |
| **Tether Length** | How far a tether lets its points go apart: 1 (default) is the distance at which the topology joined them, 1.1 is 10 % more. Give more than 1 when the rope is not laid out straight. |
| **Damping** (0–1) | Slows the motion every step. A little (0.01) calms jitter. |
| **Break Stretch** | 0 never breaks. Above 1, a link breaks when it stretches past that ratio of its rest length (1.5 = 50 % longer). A broken link stays broken while both particles live. A Ribbon of the same ◆ [tears there](#torn-ribbon), and [Event Points](point-sets.md#broken-links) can read where links broke. |
| **Collide radius** | How far the points keep from every [Constraint Shape](#constraint-shapes), in metres: half the thickness of a rope. Default 0. |
| **Collide friction** (0–1) | The share of its sliding a point that rests on a shape loses each step, the same at any Iterations and Substeps. 0 slides freely, 1 holds. |

**Particle Stage Input → Tension** gives, in the next Update, how far the particle's links were stretched (the largest `|length / rest − 1|`, 0 at rest), for example to colour a stretched rope.

### Tethers: a long rope that does not stretch {#tethers}

Each link corrects only its two ends, so the pull of a long rope needs many iterations to reach the end. A **tether** joins a point directly with the one it hangs from. It does nothing while the two are near enough, and pulls the point back when it goes too far.

1. In the same Topology card, add a **Custom Topology** with **Link To** = 0 (a Float with 0) and a **Topology Output** with a name of its own. It joins every particle of one rope with the first. For a cloth that hangs from its top row, use `Link To = Index mod width`.
2. Choose this ◆ for **Tether links**.

A rope of 32 particles with 4 iterations reached 159 % of its length; with tethers it was 100 %.

* A pinned point (`InvMass` 0) can hold any number of tethers. A point that can move counts each one as a link ([Limits](#limits)).
* A tether never breaks, and it is not part of **Tension**.
* When two points are joined by a Stretch link and a tether, the Stretch link counts.
* When a link of the rope breaks, the tethers still hold the loose part near the first point. Do not use them together with Break Stretch.

### The order in Connect {#connect}

**A Topology joins particles, a Constraint corrects them, and a renderer draws the line on the corrected particles.** Connect runs its cards from top to bottom. Add as many as you like with **+ Add**, drag a card to move it, or right-click it for **Move Up**, **Move Down** and **Remove**.

* **A Constraint uses the Topologies above it.** Without one, or with one that stands below, its card says so in red and offers a button: **Add a Topology above** or **Move the Topology up**.
* **A Ribbon needs no Topology of its own below the Constraint.** It draws every ◆ of Connect at the final places.
* **A Topology joins particles where the last Constraint above it left them.** With no Constraint above, that is where they stood at the start of the step, and new particles where they were born. This matters only for rules that look at distance, such as Spatial.
* A ◆ of the World Topology or the Local Topology cannot be used, as it has no place in this order.

[![A Constraint card without a Topology above it: the reason in red, and the button Add a Topology above](images/editor/cpu-particles-connect-problem-en.png)](images/editor/cpu-particles-connect-problem-en.png)

### Several Constraints {#several}

Use a second Constraint for something that holds the result of the first one: `Topology (rope) → Constraint → Topology (net between the ropes) → Constraint`.

* Links that must agree, such as the Stretch and Bend links of one cloth, belong into **one** Constraint. Where two Constraints disagree, the lower one wins.
* **A shape holds only inside its own Constraint.** A lower Constraint can pull a particle through the floor of the one above. Put the same Constraint Shape into both.
* A link that breaks is broken for its own Constraint. A Topology below may join the two particles again.
* Each further Constraint costs as much as the first one with the same settings.

## Point Sets: Constrain Points {#point-sets-constrain-points}

Put **Constrain Points** between a Point Set's source and its **Point Set Output** in the Attribute Graph. The Constraint then owns the points: every frame it moves them by **Gravity** and the Force of a **Field**, corrects them along the links of its ◆ topologies, and publishes the constrained points under the Point Set's name. The Topology, Direct Draw, particles and every other reader see the constrained points.

- **Stretch links** / **Bend links** / **Tether links** pick ◆ topologies whose **Source** is this Point Set, for example Topology Source (the set) → **Point Order** (closed) → Topology Output.
- Point Attributes columns it reads and writes, when the Point Attributes card declares them as Float: **InvMass** (0 pins the point to where the source puts it, default 1), **RestScale** (scales the rest length of the point's links, default 1; a negative value counts as 0) and **Tension** (written by the Constraint).
- **Field** picks a ◇ Field of the effect (a wind, for example). Its Force is read where each point is at the start of the frame, multiplied by **Field Strength** (default 1) and added to Gravity. Pinned points do not move. A fluid of the effect works too, by its name: its flow then pushes the points like a wind. The Constraint runs on the CPU, so it reads the fluid 2 to 3 frames late.
- The other settings are the Constraint Solver's, and [Constraint Shapes](#constraint-shapes) go into the same chain.
- There is no order to choose here: the Constraint uses the links that the topology made in the frame before.
- Works on Procedural Models, Engine Meshes, External Points, shared points and frozen points. Splines, Skeletal Meshes and Topology Points cannot be constrained yet; particles use the Constraint Solver.

### One effect for every chain in the level {#shared-chains}

Constrain Points also works on [shared points](point-sets.md), so one effect can hang and sway the chains of every chandelier in the level. Open `Assets/Samples/DirectSharedChains.lfxproj`.

- Each Libera Point Source is **one chain**, in the order of its points. A source whose point ids have different numbers in the upper 32 bits gives several chains.
- Register **InvMass** as a Float attribute of the shared name and give 0 for the hook: that point then follows its object.
- A source that is disabled or destroyed takes its chain with it in the same frame. Its points stay where they hung and read **Alive** 0 for 120 frames, so something else can fade out there.
- A point keeps its position and speed for as long as it exists, even when other sources come and go. When the source changes the order of its points, the links follow the new order.
- When the effect moves, the chains stay where they are in the world.
- Only **Point Order** splits at the sources: **Spatial** joins near points of different sources too. Without a Constraint, Point Order joins the shared points of all sources in one line.

## Collide inside the solver: Constraint Shape {#constraint-shapes}

A floor or a ball in Update acts before the links are solved, so a link can pull a point back into it. A **Constraint Shape** holds the linked points inside every iteration, so the links and the shape agree. One card is one shape; place up to 8 for one Constraint.

![CpuConstraintClothOnBall: the loose cloth above the ball, falling over it, and at rest on ball and floor](images/diagrams/constraint-cloth-on-ball.png)

| Where | How |
| --- | --- |
| CPU and GPU particles | Open the particle's **Constraint** card and put **Constraint Shape** above the **Constraint Solver**. Drag from a card's bottom dot to the card below. |
| Point Set | Put **Constraint Shape** into the chain of the Point Set, before or after **Constrain Points**. |

| Setting | Meaning |
| --- | --- |
| **Shape** | **Plane**, **Sphere** or **Box**. |
| **Normal**, **Offset** | Plane: points stay on the side the normal points to, **Offset** metres along it. |
| **Center**, **Radius** | Sphere, in the points' space. |
| **Center**, **Half size** | Box, aligned with the axes of the points' space. |
| **Inside** | Sphere and Box: points stay in the shape instead of out of it. |
| **Matrix** (pin) | Optional: places the shape. See [A shape that moves](#moving-shapes). CPU particles and Point Sets. |

* **Collide radius** and **Collide friction** are on the Constraint and count for all its shapes.
* The shapes push in the order of their cards. Where two disagree, the last one wins.
* Pinned points (`InvMass` 0) never move, and a point without a live link is not held. Use a [Collide node](cpu-particles.md) in Update for those.
* There is no bounce: the shapes only correct positions.
* The other settings are constants of the effect. Only the Matrix moves a shape.

### A shape that moves {#moving-shapes}

Put **Owner Matrix**, **Transform**, **Compose Matrix** or **Matrix Multiply** next to the shape, in the same graph, and wire it to the **Matrix** pin of the shape. With **Owner Matrix** the shape follows the owner of the effect, for example the body under a cloak.

* The position and the rotation of the matrix move and turn the shape. The scale changes its size; a Sphere takes the largest of the three.
* The shape pushes with its own speed: a point that it hits goes on with it. With **Collide friction** above 0 it also carries along what lies on it.
* A shape has no speed in the first step. When the owner jumps, the shape goes the whole way in one step.
* The matrix is in the space of the points. The points of a Point Set of this effect are in the effect's own space, so there use Owner Matrix only for shared points, which are in the world.
* The shapes of GPU particles do not move yet: a wired **Matrix** there is an error that names the node.

## A ribbon that tears {#torn-ribbon}

With **Break Stretch** above 1, a Ribbon that draws the ◆ topology of **Stretch** or **Bend** ends its strip at each broken link and starts a new one behind it, in the same frame. There is nothing to set. **Topology Points** of the same ◆ end their lines there too.

* A closed line (a ring) opens at its first broken link. The renderer's **Loop** does not close a torn line.
* A point with a broken link on both sides draws nothing: a strip needs two points.
* **Tile (World)** UVs go on over the gap, so the texture does not jump on the rest of the line.
* A Ribbon over another ◆ of the same particles does not tear, even where it joins the same two points.
* This works for CPU particles and for **Constrain Points**. A Ribbon of GPU particles does not tear yet.

## Limits

- One Constraint Solver per Constraint card; one Constrain Points card per Point Set. A CPU particle with a Constraint must be directly in the effect, not in a Spawnable Group. An effect with one can be placed with an Effect node.
- A CPU particle can have any number of Constraints, a GPU particle at most 8.
- One Constraint has at most 8 Constraint Shapes. Each is tested for every linked point in every iteration.
- Each point has at most 16 links in one Constraint; links past that (and past 262144 in all) are ignored.
- Cost grows with points × links × iterations × substeps. A few hundred points at 16 iterations are cheap. When a rope with Compliance 0 stretches, raise Iterations or Substeps.

## GPU particles

GPU particles have the same stage Connect with the same cards and settings. A GPU particle has at most 8 links in one Constraint. [Event Points](point-sets.md#broken-links) hold its broken links too. See [GPU particles](gpu-particles.md#gpu-constraints).

## Next steps

- [Topology](particle-topology.md) for the rules that link points.
- [Particles](cpu-particles.md) for the Spawn and Update stages.
- [Particles on the GPU](gpu-particles.md#gpu-constraints) for GPU Constraint limits.
- [Goals](particle-goals.md) to spring particles back to a target.
- [Look up a node](node-reference.md).
