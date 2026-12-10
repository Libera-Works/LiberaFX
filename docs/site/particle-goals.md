---
title: Particle Goals
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [GPU particles](gpu-particles.md)

# Particle Goals: send particles to a target

Each particle can remember where it should go (its **Target**, and a **Target Color**) and where it was born (its **Home**). Two motions use them: **Spring** pulls a particle toward its goal like a rubber band, and **Arrive** moves it so it lands on the goal exactly at a set time. Use them for swarms that scatter and come back, sparks that gather into a shape, or particles that fly to a point on time.

![Particle Goals curves: Spring damping ratios (0.3 wobble, 1.0 smooth, 2.2 slow) and Arrive easing to Target at Arrival Time](images/diagrams/particle-goals-curves.png)

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Give each particle a target

In a CPU particle's **Spawn** graph, open the advanced pins of **Particle Stage Output** and wire any position into **Target**: a fixed point, the **Owner Matrix** position, a **Game I/O** value, a random point, or a point read from a [Point Set](point-sets.md). Wire a colour into **Target Color** to blend toward it later.

**Home** needs no wiring. When something reads it (a Spring set to Home, an Arrive without Start, or **Particle Stage Input → Home**), each particle remembers the Position it was given in Spawn. Wire **Home** yourself to store another point. A Spawn that writes no Position cannot record Home; the compiler says so.

In **Update**, **Particle Stage Input → Target / Target Color / Home** gives the stored values back for your own calculations.

The goal values use custom channels (Target 3, Target Color 4, Home 3), only for the ones the particle uses. The particle format is unchanged.

## Spring back home

Add **Spring** to Update and wire its **Acceleration** into **Integrate Motion → Acceleration** (add gravity, World Field or Local Field forces to it with **Add** first). With nothing on **Target**, it pulls toward the stored goal chosen by **Goal** (Home by default, or Target). Wire **Target** to pull toward any other point.

| Setting | Meaning |
| --- | --- |
| **Stiffness** | How hard it pulls. Higher returns faster. |
| **Damping Ratio** | 1 arrives without bouncing; below 1 overshoots and wobbles; above 1 creeps in slowly. |

Spring stays stable at high stiffness and low frame rates. When it is the only force, its **Velocity** output is the particle's next velocity: wire it straight to Particle Stage Output's Velocity.

## Arrive on time

Add **Arrive** to Update and wire its **Position** into **Particle Stage Output → Position**. The particle travels from **Start** (Home when unconnected) to **Target** (the stored Target when unconnected) and is exactly on it at **Arrival Time**; after that it stays there.

- **Time** chooses the clock when the Time pin is unconnected: **Age** counts seconds since spawn; **Normalized Age** counts from 0 at birth to 1 at the end of life, so Arrival Time 1 means "at death".
- **Easing** shapes the trip (the same easings as the Ease node). Back and Elastic swing past the goal on the way and still end on it.
- **Progress** goes from 0 to 1 with the same easing. Blend the colour with it: turn Color and Target Color into vectors with **Color To Vector4**, mix them with **Lerp Vector4** (T = Progress), and wire **Vector4 To Color** of the result into Particle Stage Output's Color.

Arrive sets the position directly, so forces (gravity, Fields, Spring) have no effect while its Position is written. To hand the particle back to forces after it lands, stop writing Arrive's Position (for example with a branch on Progress) and let a Spring hold it.

## GPU particles

GPU particles store goals as custom attributes. In the stage settings, **+ Add Custom Attribute**: `Target` (Float3), `TargetColor` (Float4) and `Home` (Float3). Write Target and TargetColor in the Spawn kernel; a declared `Home` records the Spawn position by itself.

The **Spring**, **Arrive** and **Arrive Progress** operations work like the CPU nodes. When you place one, the editor wires the particle's Position, Velocity, Age, Home and Target for you. Spring gives an acceleration: multiply it by `DeltaTime` and add it to Velocity with your other forces. In the typed DSL:

```text
let a = spring(@Position, @Velocity, @Home, 30, 1);
@Velocity += a * dt;
@Position += @Velocity * dt;
@Color = lerp(@Color, @TargetColor, arriveProgress(@Age, 2, 9));
```

These operations become ordinary math when compiled, so engines run them with no extra support.

## Not covered here

- To attract particles to a point without storing a goal, use a World Field **Attractor** ([World Fields](fields.md)).
- Using the points of a Point Set as goals and morphing between shapes come later.

## Next steps

- [CPU particles](cpu-particles.md) and [GPU particles](gpu-particles.md).
- [Look up a node](node-reference.md).
