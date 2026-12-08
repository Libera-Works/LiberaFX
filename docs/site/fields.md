---
layout: bilingual
title: World Fields
lang: en
---

# World Fields

A **World Field** lets an effect react to other effects and to the game world: sparks that glow near a stream, a crystal that lights up when energy particles reach it, wind that blows smoke and leaves, a hand that pushes plasma aside. Effects find each other by **tags**, not by wiring.

Fields that an effect makes and reads only by itself, such as fluid velocity, are [Local Fields](local-field.md).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## How it works

1. **Tag** what other effects should find. Select a particle (or the effect) and use the **Tags** button, for example `Libera.Trail`. Tags use dots for parent and child names, such as `Ki.Goku`. A particle system (CPU Particle, GPU Particle, Fluid 3D or Direct Draw) is collected only when its **Write to World Field** is on. It is off by default, so tagging an effect does not publish all of its particles.
2. Open the **World Field** card at the top of the file and choose **Edit Graph**. Add a node that collects tagged things and give the field a **Field name**.
3. In the Effect Graph, read the field by its name with a **World Field** node inside a particle's Spawn or Update.

Every effect reads the world as it was at the start of the frame, so the order in which effects update does not matter.

## Collect and publish

| Node (World Field graph) | Does |
|---|---|
| **Collect Libera Particles** | Collects, each frame, the particles of every effect whose tags match. **Radius** sets how far its influence reaches. **Shape** 1 joins each system's particles into ribbons, like a trail. **Remember what comes in** records each particle that came within Radius of the centre (**Offset**): when and in which order; it forgets a particle that has been outside for **Forget after** seconds. |
| **Publish Field** | Puts a Field into the world, with your tags, that pushes nearby things. See [Publish a Field](#publish-a-field). |
| **Collect Libera Fields** | Collects the Fields other effects publish whose tags match. **Combine** chooses how several Fields mix: **Add** sums their forces (Influence is the strongest one), **Strongest** keeps only the strongest and **Weakest** only the weakest. The result never depends on which effect published first. |
| **Collect External Shapes** | Collects the shapes the game registers with a **Libera Field Source** (spheres, capsules and boxes, with tags and velocity). See [Fields from the game](#fields-from-the-game). |

**Match** chooses whether any of the tags, all of them, or none of them must match. **Exclude this effect** is on by default. An effect played on its own, such as in the preview, sees only itself, so turn it off to test with your own particles.

## Publish a Field

**Publish Field** pushes what reads it: particles that add Force to Velocity, other effects, and (optionally) rigid bodies in the game.

| Setting | Does |
|---|---|
| **Shape** | **Point**, or **Box** of **Box half size**, turned with the effect. |
| **Radius**, **Strength** | The push is **Strength** at the core (the point, or inside the box) and falls to 0 at **Radius** outside it. A negative Strength pushes the other way. |
| **Push** | **Pull in** draws things to the center, **Wind** blows along **Direction**, **Swirl** turns around Direction. |
| **Time** | **Always**; **Burst** lasts **Duration** seconds; **Fade** weakens from Strength to 0 over Duration. Time counts from the effect's start, and an effect that only publishes stays alive while its Field does. |
| **Also push engine physics** | Rigid bodies within reach are pushed too. A burst is one push (a change of velocity); otherwise an acceleration every frame. |
| **Linger** | Seconds the push stays in the air after it passes (0 off). See below. |
| **Offset** | Moves the core from the effect's origin. |

Example: an explosion is a Point with a negative Strength, Time **Burst** and engine physics on; a gust is a Box with Push **Wind** and Time **Fade**.

Settings that do nothing for the current choice are greyed out: Box half size needs Box, Direction needs a Push other than Pull in, and Duration needs a Time other than Always.

**Lingering wind.** With **Linger**, the push also fills the world's shared wind grid while the Field blows. After the Field moves on or ends, the push stays in each cell, fades over Linger seconds and spreads to the neighbouring cells. Collect Libera Fields adds this lingering push of matching tags to **Force**, on CPU and GPU particles, and Libera Field Receivers feel it too. The grid has 1 m cells, so it suits large, soft motion such as the wake of a passing car. A Field that covers more than 32,768 cells does not linger, and a reader sees at most 64 cells (64 m) along each axis.

## Read a field in particles

In a CPU Particle, add **World Field** to Spawn or Update and choose the field. Its outputs:

| Output | Meaning |
|---|---|
| **Influence** | 1 at the nearest source, falling to 0 at Radius. Multiply it into color or size for a glow. |
| **Inside** | 1 within Radius, otherwise 0. |
| **Distance**, **Direction**, **Nearest Point** | Where the nearest source is. |
| **Count** | How many sources are within Radius. |
| **Force** | The combined push of the collected Fields (and the lingering wind). Add it to Velocity to push particles. |
| **Velocity** | With Collect External Shapes: the velocity of the nearest shape, for example to let a hand drag particles along. |
| **Along**, **Tangent** | With a ribbon-shaped field: 0 to 1 along the ribbon, and its direction. |
| **Captured**, **Time Since Captured**, **Capture Order** | With a field that remembers: whether the nearest particle was captured, how long ago, and its place in the order (0 first). |

**World Field (Scalar)** and **World Field (Vector3)** read one output as a single value. GPU particles read the same outputs in their kernels, and Fluid 2D and Fluid 3D can use World forces; see [GPU particles](gpu-particles.md), [Fluid 2D](fluid-2d.md#push-the-fluid-with-world-fields-wind) and [Fluid 3D](fluid-3d.md).

## Collide with the scene (Scene Depth)

**Scene Depth** (World Field graph) is a field made from the depth of what the camera sees, so GPU particles can hit the floor, walls and characters on screen. Give it a **Field name**. **Thickness** is how far behind a surface still counts as inside it; anything deeper is treated as being behind the object, not in it.

In a GPU Particle kernel:

- **Collide** pushes a particle that hit the scene back onto the surface and bounces it. Its inputs are the position, the velocity and settings (radius, bounce, friction). Choose the output **position**, **velocity** or **hit** (1 when it touched), and write position and velocity back with two Collide nodes. In the text view: `collide("Scene:velocity", p, v, float3(0.05, 0.5, 0.1))`.
- **World Field** on the Scene Depth field reads **Distance** (height above the surface along the view), **Inside**, **Direction** (the surface normal) and **Nearest Point** (the surface point).

Limits:

- Only what is on screen collides. Particles outside the view, or behind something closer to the camera, do not.
- The depth is the previous frame's, as each step reads the depth captured after the last frame's base pass.
- Only GPU particles can read Scene Depth.

Each engine captures the depth for you:

| Engine | Depth |
|---|---|
| Unreal Engine | After the base pass (deferred rendering). |
| Unity | The main camera's depth texture, after the camera renders (built-in render pipeline). For another camera, call `LiberaFxSceneDepth.Capture(camera)`. In URP, turn on the Depth Texture (not yet tested). |
| Godot | A `LiberaSceneDepthEffect` is added to the current camera's Compositor (Forward+ and Mobile; not Compatibility). |

## Fields from the game

The game talks to World Fields through two components (Unreal and Unity) or nodes (Godot):

| | Unreal Engine | Unity | Godot |
|---|---|---|---|
| Put a shape into the world | **Libera Field Source** component | **Libera Field Source** (`LiberaFxFieldSource`) | `LiberaFieldSource` node |
| Read the published Fields | **Libera Field Receiver** component | **Libera Field Receiver** (`LiberaFxFieldReceiver`) | `LiberaFieldReceiver` node |

- **Field Source** registers a sphere, capsule or box with its **Tags** every frame, following its transform; Libera works out its velocity. Effects collect it with **Collect External Shapes**: Distance is the signed distance to the nearest surface (negative inside), Inside is 1 inside, Direction is the surface normal, Nearest Point the surface point, Velocity the shape's velocity, and Force pushes out with **Push strength**, falling to 0 at **Reach outside the surface**. Example: a hand tagged `Libera.Hand.Left` pushes plasma particles aside.
- **Field Receiver** reads the Fields published with matching **Tags** (with **Match** and **Combine**) where it stands, as the last Libera frame published them. With a rigid body (Unreal: the owner's simulating root; Unity: a `Rigidbody`; Godot: a `RigidBody3D` parent) it pushes the body by Force × **Force Scale**; set Force Scale to 0 to only read. **Last Sample** holds the last reading, and **Query At** reads any position (Influence, Inside, Distance, Count, Direction, Nearest, Force).
- Fields with **Also push engine physics** push every rigid body within reach, with no Receiver needed.

## Build lines from a field

The **World Topology** card builds points and lines from what a World Field collected, for example the particles a field remembered, and a Ribbon Draw can draw them. See [Particle topology](particle-topology.md).

## Samples

- `CpuRibbonGlow.lfxproj`: a blue stream tagged `Libera.Trail` is collected as a ribbon; sparks glow while they are near it.
- `FieldExplosion.lfxproj`: **Blast** pushes out for 0.15 s (Time **Burst**), pushes the game's rigid bodies once and lingers for 1.5 s. The dust reads every `Libera.Wind` Field through **Air**, so it keeps drifting after the blast.
- `FieldPlasmaBall.lfxproj`: sparks run over a glass ball and the World Topology graph draws a filament from the center to each. Put a **Libera Field Source** tagged `Libera.Hand` on the player's hand: **Collect External Shapes** with a negative Push strength pulls the sparks and filaments toward it. The preview has no hand.
- `FluidWind.lfxproj`: **Breeze** blows along +X and the smoke reads every `Libera.Wind` Field through **Air** as a World force, so it leans to the right. Wind other effects leave behind (**Linger**) blows it too.

Open one with **File → Open** from `Assets/Samples` in the editor package, then open its World Field card.
