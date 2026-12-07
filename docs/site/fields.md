---
layout: bilingual
title: World Fields
lang: en
---

# World Fields

A **World Field** lets an effect react to other effects in the game world: sparks that glow near a stream, a crystal that lights up when energy particles reach it, particles pulled toward another effect. Effects find each other by **tags**, not by wiring.

Fields that an effect makes and reads only by itself, such as fluid velocity, are [Local Fields](local-field.md).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## How it works

1. **Tag** what other effects should find. Select a particle (or the effect) and use the **Tags** button, for example `Libera.Trail`. Tags use dots for parent and child names, such as `Ki.Goku`.
2. Open the **World Field** card at the top of the file and choose **Edit Graph**. Add a node that collects tagged things and give the field a **Field name**.
3. In the Effect Graph, read the field by its name with a **World Field** node inside a particle's Spawn or Update.

Every effect reads the world as it was at the start of the frame, so the order in which effects update does not matter.

## Collect and publish

| Node (World Field graph) | Does |
|---|---|
| **Collect Libera Particles** | Collects, each frame, the particles of every effect whose tags match. **Radius** sets how far its influence reaches. **Shape** 1 joins each system's particles into ribbons, like a trail. **Remember what comes in** records each particle that came within Radius of the centre (**Offset**): when and in which order; it forgets a particle that has been outside for **Forget after** seconds. |
| **Publish Attractor** | Puts a point into the world, with your tags, that pulls nearby things. The force falls from **Strength** at the point to 0 at **Radius**. |
| **Collect Libera Fields** | Collects the attractors other effects publish whose tags match. |

**Match** chooses whether any of the tags, all of them, or none of them must match. **Exclude this effect** is on by default. An effect played on its own, such as in the preview, sees only itself, so turn it off to test with your own particles.

## Read a field in particles

In a CPU Particle, add **World Field** to Spawn or Update and choose the field. Its outputs:

| Output | Meaning |
|---|---|
| **Influence** | 1 at the nearest source, falling to 0 at Radius. Multiply it into color or size for a glow. |
| **Inside** | 1 within Radius, otherwise 0. |
| **Distance**, **Direction**, **Nearest Point** | Where the nearest source is. |
| **Count** | How many sources are within Radius. |
| **Force** | The sum of the collected attractors' pulls. Add it to Velocity to pull particles. |
| **Along**, **Tangent** | With a ribbon-shaped field: 0 to 1 along the ribbon, and its direction. |
| **Captured**, **Time Since Captured**, **Capture Order** | With a field that remembers: whether the nearest particle was captured, how long ago, and its place in the order (0 first). |

**World Field (Scalar)** and **World Field (Vector3)** read one output as a single value. GPU particles read the same outputs in their kernels, and Fluid 3D can use World forces; see [GPU particles](gpu-particles.md) and [Fluid 3D](fluid-3d.md).

## Collide with the scene (Scene Depth)

**Scene Depth** (World Field graph) is a field made from the depth of what the camera sees, so GPU particles can hit the floor, walls and characters on screen. Give it a **Field name**. **Thickness** is how far behind a surface still counts as inside it; anything deeper is treated as being behind the object, not in it.

In a GPU Particle kernel:

- **Collide** pushes a particle that hit the scene back onto the surface and bounces it. Its inputs are the position, the velocity and settings (radius, bounce, friction). Choose the output **position**, **velocity** or **hit** (1 when it touched), and write position and velocity back with two Collide nodes. In the text view: `collide("Scene:velocity", p, v, float3(0.05, 0.5, 0.1))`.
- **World Field** on the Scene Depth field reads **Distance** (height above the surface along the view), **Inside**, **Direction** (the surface normal) and **Nearest Point** (the surface point).

Limits:

- Only what is on screen collides. Particles outside the view, or behind something closer to the camera, do not.
- The depth is the previous frame's, as each step reads the depth captured after the last frame's base pass.
- Only GPU particles can read Scene Depth. It runs in Unreal Engine (deferred rendering); Unity and Godot do not load effects that use it yet.

## Build lines from a field

The **World Topology** card builds points and lines from what a World Field collected, for example the particles a field remembered, and a Ribbon Draw can draw them. See [Particle topology](particle-topology.md).

## Sample

- `CpuRibbonGlow.lfxproj`: a blue stream tagged `Libera.Trail` is collected as a ribbon; sparks glow while they are near it.

Open it with **File → Open** from `Assets/Samples` in the editor package, then open its World Field card.
