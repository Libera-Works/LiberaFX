---
title: Goals
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [GPU particles](gpu-particles.md)

# Goals

Each particle can remember where it should go (its **Target**, and a **Target Color**) and where it was born (its **Home**). Two motions use them: **Spring** pulls a particle toward its goal like a rubber band, and **Arrive** moves it so it lands on the goal exactly at a set time. Use them for swarms that scatter and come back, sparks that gather into a shape, or particles that fly to a point on time.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Give each particle a target

In a CPU particle's **Spawn** graph, open the advanced pins of **Particle Stage Output** and wire any position into **Target**: a fixed point, the **Owner Matrix** position, a **Game I/O** value, a random point, or a point read from a [Point Set](point-sets.md). Wire a colour into **Target Color** to blend toward it later.

**Home** needs no wiring. When something reads it (a Spring set to Home, an Arrive without Start, or **Particle Stage Input → Home**), each particle remembers the Position it was given in Spawn. Wire **Home** yourself to store another point. A Spawn that writes no Position cannot record Home; the compiler says so.

**Source Color** needs no wiring either. When something reads it (Arrive's **Color** output, or **Particle Stage Input → Source Color**), each particle remembers the Color it had when Spawn finished: the colour Spawn wrote, or white when Spawn wrote none. Wire **Source Color** yourself to store another colour.

In **Update**, **Particle Stage Input → Target / Target Color / Home / Source Color** gives the stored values back for your own calculations.

## Spring back home

Add **Spring** to Update and wire its **Acceleration** into **Integrate Motion → Acceleration** (add gravity, World Field or Local Field forces to it with **Add** first). With nothing on **Target**, it pulls toward the stored goal chosen by **Goal** (Home by default, or Target). Wire **Target** to pull toward any other point.

| Setting | Meaning |
| --- | --- |
| **Stiffness** | How hard it pulls. Higher returns faster. |
| **Damping Ratio** | 1 arrives without bouncing; below 1 overshoots and wobbles; above 1 creeps in slowly. |

Spring stays stable at high stiffness and low frame rates. When it is the only force, its **Velocity** output is the particle's next velocity: wire it straight to Particle Stage Output's Velocity.

Add a World Field force to the Spring to let a character scatter or gather particles that settle back home when it leaves: see [Actor Field](fields.md#actor-field-characters-that-push-effects) and the `FieldActorSwarm` sample.

<a id="moving-home"></a>

## Move Home with the flow

Home does not have to stay where the particle was born. Update may write **Particle Stage Output → Home** like any other attribute; the next frame's Spring, Arrive and **Particle Stage Input → Home** read the new value. Spawn still records the Spawn position as the first Home unless it writes Home itself.

Use it to keep a flow after a disturbance. In Update, move Home with the same motion the particle follows when nothing pushes it (for example a **Curl Noise** drift: **Particle Stage Input → Home** + drift × Step Delta → **Particle Stage Output → Home**), and add a **Spring** toward Home to the particle's forces. Move Home only by that drift, never by Fields or other forces. When a World Field or an [Actor Field](fields.md#actor-field-characters-that-push-effects) scatters the swarm, each particle settles back onto the path it would have followed, not back to where it was born. A particle nothing pushed stays on its Home, so pushed and calm particles with the same seed end on the same track.

On GPU particles, write `@Home` in the Update kernel, for example `@Home += curlnoise(@Home, 7u, 2i, 0.5) * 0.6 * dt;` next to `spring(@Position, @Velocity, @Home, 6, 1)`.

Sample: `CpuDriftHome` (a swarm drifting for ever on curl noise; a World Field Blast scatters it at 2 s and it rejoins the flow).

## Arrive on time

![Particle Goals curves: Spring damping ratios (0.3 wobble, 1.0 smooth, 2.2 slow) and Arrive easing to Target at Arrival Time](images/diagrams/particle-goals-curves.png)

Add **Arrive** to Update and wire its **Position** into **Particle Stage Output → Position**. The particle travels from **Start** (Home when unconnected) to **Target** (the stored Target when unconnected) and is exactly on it at **Arrival Time**; after that it stays there.

- **Time** chooses the clock when the Time pin is unconnected: **Age** counts seconds since spawn; **Normalized Age** counts from 0 at birth to 1 at the end of life, so Arrival Time 1 means "at death".
- **Easing** shapes the trip (the same easings as the Ease node). Back and Elastic swing past the goal on the way and still end on it.
- **Color** blends **Source Color** into **Target Color** by the same progress: wire it into Particle Stage Output's Color. Each channel, alpha included, is mixed in linear space, and the progress is held between 0 and 1 for colour, so Back and Elastic swing the position but never push the colour past either end. The advanced inputs **Start Color** and **Target Color** replace the stored colours.
- **Progress** goes from 0 to 1 with the same easing, for anything else you want to drive with the trip.

Arrive sets the position directly, so forces (gravity, Fields, Spring) have no effect while its Position is written. To hand the particle back to forces after it lands, stop writing Arrive's Position (for example with a branch on Progress) and let a Spring hold it.

## GPU particles

GPU particles store goals as custom attributes. In the stage settings, **+ Add Custom Attribute**: `Target` (Float3), `TargetColor` (Float4), `Home` (Float3) and `SourceColor` (Float4). Write Target and TargetColor in the Spawn kernel; a declared `Home` records the Spawn position by itself, and a declared `SourceColor` records the Spawn colour.

The **Spring**, **Arrive**, **Arrive Progress** and **Arrive Color** operations work like the CPU nodes. When you place one, the editor wires the particle's Position, Velocity, Age, Home, Target, SourceColor and TargetColor for you. Spring gives an acceleration: multiply it by `DeltaTime` and add it to Velocity with your other forces. Arrive Color (`arriveColor(@SourceColor, @TargetColor, @Age, time, easing)` in the kernel text) gives the blended colour: write it to `@Color`.

## Morph between shapes {#morph-between-shapes}

A [Point Set](point-sets.md) gives every particle both a birth point and a goal. This recipe lets the 325 points of a sphere (`MorphFrom`) flow onto a torus of 833 points (`MorphTo`), one particle per point.

1. **Emission**: Wire **Point Set Count** of `MorphFrom` into **Initial Burst**, so one particle is born per sphere point.
2. **Spawn**: **Particle ID** goes into the **Index** of two **Point Set Sample** nodes (Pick **Vertex**). The first reads `MorphFrom` for the Position. The second reads `MorphTo` with **Index mode** **Fit to another set** and **Fit to** `MorphFrom`, so particle i takes torus point ⌊i × 833 ÷ 325⌋; its Position goes into **Target**.
3. **Update**: **Arrive** (Arrival Time 2.5 s, In-Out Cubic) carries each particle from Home to Target; **Progress** blends blue into orange.

Change either shape in the Attribute Graph to morph between other forms. A **Point Set Weight** on either set narrows the count and the picks to the selected part (one section of a mesh, say). With engine meshes, the count is 0 until the engine has sent the mesh.

On GPU particles, the kernels do the same by hand: one burst of 4,096, `@Lifetime` 0 for a `particleId` past `pointSetCount("MorphFrom:points")`, and `pointSetSample("MorphTo:vertex", floor(particleId * to / from))` for `@Target`.

## Morph between two logos {#morph-between-logos}

Particles can carry colour from one picture to another. Open the `CpuLogoMorph` sample: particles born on a blue ring fly onto an orange and magenta checked disc and take its colours on the way.

1. **Attribute Graph**: each logo is a flat plane → **Point Attributes** → **Point Set Weight** → **Point Set Output** (`LogoA`, `LogoB`). Inside each Point Attributes card a **Point Texture** reads a **Procedural Texture** (the logo) at every point's UV and wires its Color into **Color** (see [Read a texture](point-sets.md#read-a-texture)). The Point Set Weight keeps the points whose alpha is at least 0.5, so only the logo's shape emits and receives.
2. **Spawn**: a **Point Set Sample** on `LogoA` gives the Position and, through **Read Point Attributes → Color**, the particle's Color. A second Point Set Sample on `LogoB` (Stream 1, so it picks independently) gives **Target** and **Target Color**.
3. **Update**: **Arrive** (2.5 s, In-Out Cubic) wires **Position** into Position and **Color** into Color. Source Color is the colour Spawn gave, so each particle turns from its place on logo A into its place on logo B.

Edit either Procedural Texture to morph between your own logos, or pick an engine texture in a Point Texture's **Engine texture** to read an image from the engine. GPU particles do the same with `@Color` and `@TargetColor` from `pointSetRead("Color", …)` in Spawn, then `arrive` and `arriveColor` in Update.

## From shape to shape without end: a drone show {#drone-show}

![Lights that stand on the ground, then form a globe, a heart, a double helix and a butterfly, and land again](images/drone-show.png)

A Goal may change while a particle lives. Open the `CpuDroneShowBreak` sample: 420 lights are born once and [stay until the effect ends](cpu-particles.md#stay). They take off, form a globe, a heart, a double helix and a butterfly that beats its wings, land, and start again.

1. **Attribute Graph**: every shape is a **Procedural Spline** → **Point Set Output**.
2. **Spawn**: each particle stands on its own place of the landing pad. **Life** is a very large number, so nobody dies.
3. **Update**: Particle ID gives each light its place along the line (**Sample Curve**) of every shape. A row of **Lerp** nodes, one per shape, moves the light's goal to the next shape when a **Smoothstep** of the show's time opens. A **Spring** flies the light there; without the visitor below, its acceleration alone moves the light. **Own delay** lets them leave one after another.

The last Lerp leads back to the pad, so the show repeats without a jump. To change a shape, move its knots. To add one, add a Point Set and one more row in Update.

### Lights that make way, and break {#drone-show-break}

![A bright light flies through the heart; the lights it hit blink white and fall, and the heart has a gap](images/drone-show-break.png)

A visitor, a bright light, flies through the show of the same sample.

- **Make way**: the World Field `Visitor` collects that light, and `Player` collects each [Field Source](fields.md) tagged `Libera.Player` in your game. Update adds their push to the Spring, so the lights move aside and come back.
- **Break**: a light nearer than 1.4 m is hit. The custom attribute **Broken for** remembers the seconds since then. From that step on the light has no Spring, only gravity and a **Collide Plane** for the ground, and it blinks white until it goes out.
- **Stay broken**: the place of a broken light stays empty in every later shape, until the show starts over and repairs it.

In a game, delete the Visitor and put a Field Source on the player or on a projectile.

## Not covered here

- To attract particles to a point without storing a goal, use a World Field **Attractor** ([World Fields](fields.md)).

## Next steps

- [CPU particles](cpu-particles.md) and [GPU particles](gpu-particles.md).
- [Look up a node](node-reference.md).
