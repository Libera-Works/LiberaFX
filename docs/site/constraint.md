---
title: Constraint
---

[Home](index.md) · [Constraint Solver](constraints.md) · [Topology](topology.md)

# Constraint

> **For:** effect artists. What you can make with a Constraint, when to use it, and what you see when you change its settings.

A **Constraint** keeps points hand in hand. Think of a line of children on a school trip: when one is pulled, the next one follows, and the next, and nobody gets farther away than an arm's length. Particles do the same. Joined in a line they are a rope; joined across and down they are cloth.

![Three moments: a blue cloth falls onto a ball, lies over it and folds](images/diagrams/constraint-cloth-on-ball.png)

This cloth is 784 particles. It looks like cloth because neighbours stay at the same distance (sample `CpuConstraintClothOnBall`).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Which one do I need? {#which}

| I want… | Use |
| --- | --- |
| a rope, a chain or a tail that swings | [Keep the length](#keep-length) |
| a flag, a cape or a net in the wind | [Keep the length](#keep-length) and [Resist bending](#bend) |
| a rope that hangs from a nail, cloth that hangs from a pole | [Pin](#pin) |
| something that stretches like a rubber band | [Stretch](#stretch) |
| a chain that snaps, a cobweb that tears | [Break](#break) |
| cloth on a ball, a rope that lands on the floor | [Hold with shapes](#shape) |
| a chain or a ring that hangs, without particles | [Constrain Points](#constrain-points) |

## Make one and use it {#use}

1. **Emit the particles in order.** In the particles' **Spawn**, lay them out in a line for a rope, or in rows for cloth. **This is the form that the Constraint will keep.**
2. **Join them.** In the particles' stage **Connect**, press **+ Add ▸ Topology**. Open the card, choose which particles are joined, and give the result a name, for example `Rope`. A rope is joined with [Chain](topology.md#chain).
3. **Keep the length.** Press **+ Add ▸ Constraint**, below the Topology. It takes `Rope` by itself.
4. **Add gravity and wind.** Forces go into the particles' **Update**, as always. A Constraint adds no force; it holds on to the particles that the forces would drive apart.
5. **Show it.** Draw a rope with a [Ribbon](ribbon-renderer.md) and choose the same `Rope` there. It draws the line on the corrected particles.

**Tip:** the quickest way in is to open the sample `CpuConstraintRope` and change its numbers.

## Hold together {#hold}

### Keep the length: Constraint Solver {#keep-length}

Keeps pulling joined particles back to the distance they had at first.

**Use it for:** ropes, chains, tails, tentacles, cloth.

| Setting | Small | Large |
| --- | --- | --- |
| **Iterations**, **Substeps** | The rope sags under its own weight and jitters; light | The length holds firmly; heavier |
| **Damping** | It swings on and on | It moves slowly, as if under water, and soon rests |

**Tip:** start with a small Damping, about 0.01. At 0.2 even the fall becomes sluggish. When a long rope gets longer than it should, raise Substeps from 2 to 4, or give it [tethers](constraints.md#tethers).

More: [Settings of the Constraint Solver](constraints.md#solver)

### Resist bending: Bend links {#bend}

Join each particle to the one two places away as well, and it no longer folds so easily. Make a second ◆ for these pairs in the same Topology card and choose it for **Bend links**.

**Use it for:** heavy cloth, a leather belt, a stiff cable.

| Setting | Small | Large |
| --- | --- | --- |
| **Bend Compliance** | Bends in wide, round curves, like thick cloth | Folds flat, like thin cloth |

**Tip:** the sample `CpuConstraintCloth` shows how to join particles two places away: ◆ Cloth bend.

More: [Link them with a topology](constraints.md#link)

### Pin: InvMass {#pin}

Holds a particle in its place. In the particles' **Spawn**, wire a value into **InvMass**, an advanced pin of **Particle Stage Output**.

**Use it for:** the nail that a rope hangs from, a flagpole, both ends of a rope bridge.

| InvMass | What you see |
| --- | --- |
| **0** | It stays, however hard the others pull |
| **between 0 and 1** | A heavy particle. It pulls the others along, like the weight at the end of a rope |
| **1** (at first) | It moves freely |

**Tip:** gravity reaches a pinned particle too. To keep it still, multiply gravity by InvMass in **Update**.

More: [Pin particles](constraints.md#pin)

## Stretch and break {#stretch-and-break}

### Stretch: Compliance {#stretch}

Turns the string into rubber.

**Use it for:** rubber bands, sticky threads, things that wobble.

| Setting | Small | Large |
| --- | --- | --- |
| **Compliance** | At 0 nothing stretches: a rope or a chain | Rubber that gets long under its own weight |
| **RestScale** (the pin next to InvMass) | The links try to shrink and pull tight | The links get longer and hang slack |

**Tip:** try very small values of Compliance first, such as 0.0001. At 0.01 the rope of the sample gets more than twice as long. Lower RestScale little by little in Update, and the rope shortens as if it were wound up.

More: [Settings of the Constraint Solver](constraints.md#solver)

### Break: Break Stretch {#break}

Cuts a link that is stretched too far. It stays cut, and the ribbon that draws the line ends there too.

**Use it for:** a chain that snaps, a cobweb that tears, the ropes of a falling bridge.

| Setting | Small | Large |
| --- | --- | --- |
| **Break Stretch** | At 1.1 a link breaks when it is a tenth longer (0: it never breaks) | At 2 it holds until it is twice as long |

**Tip:** a rope that cannot stretch hardly ever breaks. Give it a little **Compliance**. To throw sparks where it breaks, use [Broken links](point-sets.md#broken-links).

More: [A ribbon that tears](constraints.md#torn-ribbon)

## Hold with shapes: Constraint Shape {#shape}

A floor, a ball or a box that joined particles cannot enter. Put one card for each shape above the Constraint Solver. Turn on **Inside**, and a ball or a box keeps them in instead.

**Use it for:** cloth that falls over a ball, a chain that lands on the floor, a string in a box.

| Setting (Constraint Solver) | Small | Large |
| --- | --- | --- |
| **Collide radius** | It lies close on the surface | It floats above the surface. For a thick rope take half its thickness |
| **Collide friction** | Slippery: the cloth on the ball slides down and gathers below | It stays where it touched, as if glued |

**Tip:** you do not see the shape itself. Put a model of the same size at the same place. With a matrix on its **Matrix** pin the shape [moves](constraints.md#moving-shapes), for CPU particles and Point Sets. When **Runs on** is **GPU**, a wired Matrix is an error that names the node. Nothing bounces off a shape; for that, use the [Collide nodes](cpu-particles.md#collide-with-planes-spheres-and-boxes).

**Tip:** a second Constraint does not know the shapes of the first one and can pull particles through its floor. Put the same shape into [both](constraints.md#several).

More: [Constraint Shape](constraints.md#constraint-shapes)

## Hang points without particles: Constrain Points {#constrain-points}

Turns a [Point Set](point-sets.md), from a shape or from the game, into a chain or a ring as it is. Gravity and wind are set on this card too. It goes into the Attribute Graph.

**Use it for:** a rubber band that hangs down, or one effect that sways the chains of every chandelier in the level.

| Setting | Small | Large |
| --- | --- | --- |
| **Gravity** | Near 0 it seems to float | It hangs down heavily |
| **Field Strength** (with a wind chosen for **Field**) | It stirs a little | It blows far to the side |

**Tip:** the sample `DirectRubberBand` is a ring that hangs this way. Length, stretch and breaking have the same settings as in the Constraint Solver.

More: [Constrain Points](constraints.md#point-sets-constrain-points) · [Every chain in the level](constraints.md#shared-chains)

## Together with the other domains {#together}

| Domain | Example |
| --- | --- |
| [Particle](particle.md) | Particles born in a line become a rope. Colour them red where the pull is strong (**Tension** of Particle Stage Input). |
| [Attribute](attribute.md) | The points on the rim of a disk become a hanging ring. Sparks fly from the place where a link broke. |
| [Field](field.md) | A wind sways chains and blows a flag. |
| [Topology](topology.md) | Decides which points are joined. The Constraint works along these links. |
| [Renderer](draw.md) | Draw the same links with a [Ribbon](ribbon-renderer.md), and the row of points looks like a rope. |

## Next steps

- Open the sample `CpuConstraintRope`, set **Compliance** of the Constraint Solver to 0.001, and play it. The rope turns into rubber.
- [Constraint Solver](constraints.md), for the samples, every setting and how much can be joined.
- [Constraints on the GPU](gpu-particles.md#gpu-constraints), for ropes and cloth made of GPU particles.
