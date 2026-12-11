---
title: Constraints
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [GPU particles](gpu-particles.md)

# Constraints: ropes, chains and cloth

A **Constraint Solver** keeps particles together. It links each particle to its neighbours and, every step, pulls linked particles back to the distance they had when they first met. A line of particles becomes a rope or a chain, and a sheet becomes cloth or a flag. Particles can be pinned in place, and links can snap when they stretch too far.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Try the samples

![Constraints: CpuConstraintRope (first particle pinned) and CpuConstraintCloth (14x10 top row pinned with Bend and Wind)](images/diagrams/constraints-rope-cloth.png)

Two samples show the whole setup. Open `Assets/Samples/CpuConstraintRope.lfxproj` or `Assets/Samples/CpuConstraintCloth.lfxproj` (or ask AI Chat or an MCP client to add them):

- **CpuConstraintRope**: 24 particles born in a horizontal line. The first is pinned; the rest swing down like a rope.
- **CpuConstraintCloth**: a 14 × 10 sheet hung from its pinned top row, with Bend links, blown by a gusting wind.

Open the particle's **Spawn** and **Update** graphs to see the three parts below.

## 1. Lay the particles out in Spawn

Links are made from the order the particles are born in, so place them in that order. **Particle Stage Input → ID** counts from 1 for the first particle of the system; subtract 1 to get the spawn index `k` (0, 1, 2 …).

- **Rope:** put particle `k` at `k × spacing` along a line.
- **Cloth:** with rows of `width` particles, the column is `k mod width` (**Modulo**) and the row is `(k − column) / width`. Put the particle at `(column × spacing, −row × spacing, 0)`.

Spawn them all at once with **Burst** set to the particle count (and Rate 0), so the whole shape is there from the first step. The distance between two linked particles in the first step both are alive, measured after that step's Update, becomes their rest length, so the layout is the shape the constraint keeps.

## 2. Pin particles with InvMass

Open the advanced pins of **Particle Stage Output** in Spawn and wire **InvMass** (inverse mass). 1 is the default: the particle moves freely. 0 pins it: the solver never moves it. Values in between make a particle heavier (it moves less). A negative or non-finite value (NaN, infinity) also pins the particle.

- Pin the first particle of a rope: `InvMass = min(k, 1)` (**Min** with B = 1).
- Pin the top row of a cloth: `InvMass = min(row, 1)`.

A pinned particle still runs its own Update, so you can animate it. To keep it still, scale your forces by InvMass in Update: read **Particle Stage Input → InvMass**, turn it into a vector with **Scalar To Vector3**, and multiply gravity (and wind) by it before **Integrate Motion → Acceleration**.

## 3. Add the Constraint Solver to Update

Add **Constraint Solver** to Update and wire **Then** of the last node in the chain (usually **Particle Stage Output**) into its **Solve** pin. It runs after every particle has finished Update, so it sees where forces moved them, corrects the positions, and sets each linked particle's velocity from how far it moved in the step. Only particles with at least one live link in the step are corrected and damped; a particle without links (its partners not born yet, dead, or every link broken) keeps the position and velocity its Update gave it.

| Setting | Meaning |
| --- | --- |
| **Pattern** | **Chain**: each particle links to the one before and after it. **Grid**: each particle links to its left and right neighbours and to the particles one row above and below. |
| **Strand** (Chain) | Particles per strand. Strands never join, so 3 strands of 16 are 48 particles with Strand 16. |
| **Width** (Grid) | Particles per row. |
| **Bend** | Adds weaker links two particles away (and two rows away on Grid), so the shape resists folding. |
| **Iterations** (1–32) | How many times each substep corrects the links. More iterations bring the links closer to the stiffness Compliance asks for, and cost more. With Compliance above 0, the softness stays the same whatever the count. |
| **Substeps** (1–8) | Splits the step into smaller ones: each substep moves the particles part of the way and corrects the links again, so fast motion and long ropes hold better. The solver runs Substeps × Iterations passes. |
| **Compliance** | Sets the stiffness: 0 keeps the links at their length, larger values let them stretch like elastic. A soft link stretches the same amount at any Iterations, Substeps or frame rate. |
| **Bend Compliance** | The same for Bend links (default 0.001, a little soft). |
| **Damping** (0–1) | Slows the motion every step. A little (0.01) calms jitter; large values feel like moving through syrup. |
| **Break Stretch** | 0 never breaks. Above 1, a link breaks for good when it stretches past that ratio of its rest length (1.5 = 50 % longer). |

Each particle has at most eight links. A link to a particle that died is dropped and never reattaches to another particle; a link to a particle not born yet waits for it.

## Limits

- One Constraint Solver per CPU particle system, in Update only. The compiler names the problem when it is placed in Spawn, placed twice, not wired into the chain, or when InvMass is used without a solver.
- Links come only from spawn order (Chain or Grid). Links from a topology, pins to a target, and collisions come later.
- Particles that keep spawning (Rate) link to the ones born just before them in the same strand or row, using the distance at the moment both exist.
- Cost grows with particles × links × iterations × substeps. A few hundred particles at 16 iterations are cheap. When a rope with Compliance 0 stretches, raise Iterations; long ropes need more than short ones.

## GPU particles

GPU particles use a **Constraints** section on the GPU particle program, with the same settings, because the solve is its own pass over all particles rather than an operation inside Update. See [GPU particles](gpu-particles.md).

## Next steps

- [CPU particles](cpu-particles.md) for the Spawn and Update stages.
- [Particle Goals](particle-goals.md) to spring particles back to a target.
- [Look up a node](node-reference.md).
