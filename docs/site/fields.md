---
layout: bilingual
title: World Fields
lang: en
---

# World Fields

> **Audience:** Effect Artists & Designers — connect effects across the scene with tagged velocity, density, noise, and curve fields.

A **World Field** lets an effect react to other effects and to the game world: sparks that glow near a stream, a crystal that lights up when energy particles reach it, wind that blows smoke and leaves, a hand that pushes plasma aside. Effects find each other by **tags**, not by wiring.

Fields that an effect makes and reads only by itself, such as fluid velocity, are [Local Fields](local-field.md).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## How it works

![World Fields flow: tagged effects, Primitive Fields, and game shapes feed the World Field graph, which named effects read](images/diagrams/world-fields-flow.png)

1. **Tag** what other effects should find. Select a particle (or the effect) and use the **Tags** button, for example `Libera.Trail`. Tags use dots for parent and child names, such as `Ki.Goku`. A particle system (CPU Particle, GPU Particle, Fluid 3D or Direct Draw) is collected only when its **Write to World Field** is on. It is off by default, so tagging an effect does not publish all of its particles.
2. Open the **World Field** card at the top of the file and choose **Edit Graph**. Add a node that collects tagged things and give the field a **Field name**.
3. In the Effect Graph, read the field by its name with a **World Field** node inside a particle's Spawn or Update.

Every effect reads the world as it was at the start of the frame, so the order in which effects update does not matter.

## Collect and publish

| Node (World Field graph) | Does |
|---|---|
| **Collect Libera Particles** | Collects, each frame, the particles of every effect whose tags match. **Radius** sets how far its influence reaches. **Shape** 1 joins each system's particles into ribbons, like a trail. **Remember what comes in** records each particle that came within Radius of the centre (**Offset**): when and in which order; it forgets a particle that has been outside for **Forget after** seconds. |
| **Primitive Field** | Puts a shape Field (sphere, box or capsule) into the world, with your tags, that pushes nearby things. See [Publish a Field](#publish-a-field). |
| **Collect Libera Fields** | Collects the Fields other effects publish whose tags match. **Combine** chooses how several Fields mix: **Add** sums their forces (Influence is the strongest one), **Strongest** keeps only the strongest and **Weakest** only the weakest. The result never depends on which effect published first. |
| **Collect External Shapes** | Collects the shapes the game registers with a **Libera Field Source** (spheres, capsules and boxes, with tags and velocity). See [Fields from the game](#fields-from-the-game). |
| **Collect Libera Fluids** | Collects the Fluid 2D and Fluid 3D simulations of every effect whose tags match, so their flow can carry particles of other systems. See [Fluids as Fields](#fluids-as-fields). |

**Match** chooses whether any of the tags, all of them, or none of them must match. **Exclude this effect** is on by default. An effect played on its own, such as in the preview, sees only itself, so turn it off to test with your own particles.

## Publish a Field

**Primitive Field** pushes what reads it: particles that add Force to Velocity, other effects, and (optionally) rigid bodies in the game.

| Setting | Does |
|---|---|
| **Shape** | **Point** (a sphere of Radius), **Box** of **Half size**, or **Capsule** (a segment along the effect's Y, half length = Half size Y). Box and capsule turn with the effect. |
| **Radius**, **Strength** | The push is **Strength** at the core (the point, or inside the box) and falls to 0 at **Radius** outside it. A negative Strength pushes the other way. |
| **Push** | **Pull in** draws things to the center, **Wind** blows along **Direction**, **Swirl** turns around Direction. |
| **Time** | **Always**; **Burst** lasts **Duration** seconds; **Fade** weakens from Strength to 0 over Duration. Time counts from the effect's start, and an effect that only publishes stays alive while its Field does. |
| **Also push engine physics** | Rigid bodies within reach are pushed too. A burst is one push (a change of velocity); otherwise an acceleration every frame. |
| **Linger** | Seconds the push stays in the air after it passes (0 off). See below. |
| **Offset** | Moves the core from the effect's origin. |
| **Shell** | Metres. Pushes only in a band this thick at the outer edge of the reach, strongest in its middle, like a shock wave (0 = the whole reach). |
| **Growth** | Metres a second the Radius grows (negative shrinks it; at 0 the Field is gone). |
| **Delay** | Seconds before the Field starts; Time, Growth and Duration count from then. |

Example: an explosion is a Point with a negative Strength, Time **Burst** and engine physics on; a gust is a Box with Push **Wind** and Time **Fade**.

**Implode, then explode** (sample **FieldImplodeExplode**): one Point pulls in with Time **Burst** for 0.6 s; a second Point with a negative Strength, **Delay** 0.6, **Growth** 12, **Shell** 1.5 and Time **Fade** sends a shock wave out after it.

Settings that do nothing for the current choice are greyed out: Half size needs Box or Capsule, Direction needs a Push other than Pull in, and Duration needs a Time other than Always.

**Lingering wind.** With **Linger**, the push also fills the world's shared wind grid while the Field blows. After the Field moves on or ends, the push stays in each cell, fades over Linger seconds and spreads to the neighbouring cells. Collect Libera Fields adds this lingering push of matching tags to **Force**, on CPU and GPU particles, and Libera Field Receivers feel it too. The grid has 1 m cells, so it suits large, soft motion such as the wake of a passing car. A Field that covers more than 32,768 cells does not linger, and a reader sees at most 64 cells (64 m) along each axis.

## Fluids as Fields

A Fluid 2D or Fluid 3D joins the World Field when its **Write to World Field** is on; choose its tags with the **Tags** button on the fluid node. A **Collect Libera Fluids** Field with matching tags then reads the fluid's flow:

| Output | With Collect Libera Fluids |
|---|---|
| **Velocity** | The fluid's velocity there (m/s), in effect axes. |
| **Force** | Velocity × **Strength**. Add it to a particle's Velocity to let the fluid carry it. |
| **Influence** | The fluid's density there, up to 1. |
| **Inside**, **Count** | 1 inside a fluid's box; how many fluids contain the point. |

Overlapping fluids add their velocities. **Max fluids** (1 to 8, default 4) limits how many fluids one Field reads. A Fluid 2D is one coarse cell thick around its plane.

The engine reduces each collected fluid to a coarse grid on the GPU (at most 64 cells along an axis and 32,768 in all) and reads it back without waiting, so the Field is 2 to 3 frames behind the fluid. A 64³ smoke becomes a 32³ grid, about 512 KB a frame. While no Field collects a fluid, nothing is reduced or read back. To read a fluid of the same effect, turn off **Exclude this effect** (on by default). The editor preview does not hand fluids to the World Field, so the Field is empty there; play the effect in an engine. Sample **FieldFluidCarry**.

## Field kinds: combine, formulas, lines and moving air

Besides collecting and publishing, the World Field graph can build Fields of its own. These are read only by the effect that has them (they carry no tags), with the same **World Field** outputs.

| Node | Does |
|---|---|
| **Composite Field** | Combines the two Fields wired to **A** and **B** (wire a Field node's output into them). **Add** sums the forces; **Multiply** masks A by B's Influence; **Blend** mixes A to B by **Blend**, or by the Influence of the Field wired to **Weight**; **Max** / **Min** keep the one with the stronger / weaker Influence. To combine more Fields, wire a Composite into the next Composite's A (up to 8 in a chain). |
| **Procedural Field** | A formula of the position, with no edge. **Noise**: curl noise (it swirls without piling up), with **Frequency**, **Octaves**, **Flow speed** and **Seed**; its Influence is a 0–1 noise. **Gradient**: 0 at **Offset** to 1 at Offset + **End**, pushing along End. **Radial**: pushes out from Offset, fading to 0 at **Radius** by the **Falloff** power. |
| **Derived Field** | A Field read from lines the effect already has: a CPU particle system's particles joined in birth order (**Ribbon**), a topology's lines (**Topology**), or a curve Point Set (**Curve**: a Procedural Spline or an Engine Spline). It gives Distance, Direction, Along and Tangent of the nearest line within **Radius**, and a **Force** that pulls toward it (Direction × Strength × Influence). From a curve, **Flow** pushes along the line (Tangent × Flow) and **Swirl** turns around it ((Tangent × Direction) × Swirl). |
| **Simulation Field** | Air that moves on its own: a grid of cells (**Half size** around **Offset**, **Cell size**) pushed every frame by the Field wired to **Source**. The air is carried along by itself, spreads by **Diffusion** and fades over **Decay** seconds. **Fluid** keeps it from piling up, so a push rolls up into swirls and vortex rings. Readers get **Velocity**, and **Force** = Velocity × Strength. At most 64 cells along an axis and 32,768 in all. |

A **Primitive Field** is also a Field of the effect: wire its output into a Composite, or read it with a World Field node, without tags.

Typical uses:

- **Turbulence inside a ball**: Noise × a Primitive sphere (Multiply), then + the same sphere (Add) to pull strays back. Sample **FieldNoiseSphere**.
- **A puff of air**: a Gradient push × a short-lived Primitive sphere (Time **Burst**) as the Source of a Fluid Simulation Field. Sample **FieldVortexPuff**.
- **Things that cling to lines**: a Derived Field from a topology. Sample **FieldWebLines**.
- **A wind tunnel along a path**: a Derived Field from a curve, with Flow and Swirl; see [Use a curve](point-sets.md#use-a-curve).

The Simulation Field is stepped on the CPU; GPU particles read the same grid, and the other kinds run the same formulas on the GPU.

**Baking a Simulation Field.** Select the node and press **Bake** in Node Properties. The editor runs the effect from 0 s at 1/60 s steps for **Bake Seconds**, records the grid **Bake Frames per Second** times a second (1–60, a divisor of 60), stores it in the node and turns **Play Baked** on. While Play Baked is on the field plays the recording (blending between frames; after the last frame it holds it, or starts over with **Bake Loops**) instead of simulating: no simulation cost, and the same result on every engine. Something in the effect must read the field while baking. Node Properties says when the bake is out of date (the graph or the bake settings changed since); press Bake again. **Clear Bake** removes the data and plays live again. Turning Play Baked off keeps the data but plays live. The command line does the same with `LiberaFxConverter bake <project> <out.lfxbake> --field <name>`, and the assistant with `libera_field_bake`. See [bake.md](https://github.com/Libera-Works/LiberaFX/blob/main/docs/design/bake.md). See the design notes in [field-kinds.md](https://github.com/Libera-Works/LiberaFX/blob/main/docs/design/field-kinds.md).

## Read a field in particles

In a CPU Particle, add **World Field** to Spawn or Update and choose the field. Its outputs:

| Output | Meaning |
|---|---|
| **Influence** | 1 at the nearest source, falling to 0 at Radius. Multiply it into color or size for a glow. |
| **Inside** | 1 within Radius, otherwise 0. |
| **Distance**, **Direction**, **Nearest Point** | Where the nearest source is. |
| **Count** | How many sources are within Radius. |
| **Force** | The combined push of the collected Fields (and the lingering wind). Add it to Velocity to push particles. |
| **Velocity** | With Collect External Shapes: the velocity of the nearest shape, for example to let a hand drag particles along. With a Simulation Field: the air's velocity there. With Collect Libera Fluids: the fluid's velocity there. |
| **Along**, **Tangent** | With a ribbon-shaped field: 0 to 1 along the ribbon, and its direction. |
| **Captured**, **Time Since Captured**, **Capture Order** | With a field that remembers: whether the nearest particle was captured, how long ago, and its place in the order (0 first). |

**World Field (Scalar)** and **World Field (Vector3)** read one output as a single value. GPU particles read the same outputs in their kernels, and Fluid 2D and Fluid 3D can use World forces; see [GPU particles](gpu-particles.md), [Fluid 2D](fluid-2d.md#push-the-fluid-with-world-fields-wind) and [Fluid 3D](fluid-3d.md).

## Surfaces: SDF Field

An **SDF Field** is the signed distance to a surface: particles can stick to it, flow along it, bounce off it or test whether they are inside. Add it in the World Field graph and give it a **Field name**.

- **Source — Shapes:** chain **SDF Shape** nodes through **Previous** and wire the last one into **Shapes**. Each shape is a **Sphere** (Size X = radius), **Box** (Size = half size), **Capsule** (X = radius, Y = half length along Y), **Torus** (X = ring radius, Y = tube radius) or **Plane** (the XZ plane facing +Y), with a **Centre** and **Rotation** (degrees). The first shape starts the surface; each next one folds in by **Operation**: Union, Subtract, Intersect, or their Smooth versions, which blend over **Smooth** metres.
- **Source — Baked:** press **Bake** in Node Properties. The editor bakes the shapes, or the OBJ file named in **Bake from mesh file** (relative to the saved project), into a distance grid of **Bake resolution** cells along its longest side (at most 64) and switches Source to Baked. The grid covers the shapes plus Radius; outside it, the distance keeps growing correctly. The status line says when the shapes, the mesh or the settings changed since. The command line does the same with `LiberaFxConverter bake <project> <out.lfxbake> --sdf <Field name>`.
- **Force mode:** **Repel** pushes out of the surface within **Radius**; **Attract** pulls toward the surface and holds particles **Hover** metres outside it; **Flow** moves them along the surface (the **Flow direction** pressed onto it); **None** only answers questions.

Readers get, everywhere: **Distance** (negative inside), **Inside**, **Direction** (the outward normal) and **Nearest Point** (the closest surface point). **Influence** is 1 inside and fades to 0 at Radius outside. **Offset**, the Draw Matrix and the Owner Matrix move the surface with the effect.

In a GPU Particle kernel, **Collide** also works on an SDF Field: `collide("Surface:position", p, v, float3(radius, bounce, friction))`, with the outputs **position**, **velocity** and **hit**, like Scene Depth below but for the whole surface, on screen or not.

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
| Unity | The main camera's depth texture, after the camera renders (built-in render pipeline). For another camera, call `LiberaFxSceneDepth.Capture(camera)`. In URP, turn on the Depth Texture. |
| Godot | A `LiberaSceneDepthEffect` is added to the current camera's Compositor (Forward+ and Mobile). |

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
- `FieldFluidCarry.lfxproj`: a Fluid 3D smoke writes to the World Field as `Libera.Smoke`. **Wind** (Collect Libera Fluids, this effect included) reads its flow, and the CPU dust reads Wind as a force, so it rises and swirls with the smoke. Play it in an engine.
- `FieldExplosion.lfxproj`: **Blast** pushes out for 0.15 s (Time **Burst**), pushes the game's rigid bodies once and lingers for 1.5 s. The dust reads every `Libera.Wind` Field through **Air**, so it keeps drifting after the blast.
- `FieldImplodeExplode.lfxproj`: **Gather** pulls the dust on a 4 m sphere in for 0.6 s; then **Shock** (Delay 0.6, Growth 12, Shell 1.5) throws it back out as a growing shock wave.
- `FieldPlasmaBall.lfxproj`: sparks run over a glass ball and the World Topology graph draws a filament from the center to each. Put a **Libera Field Source** tagged `Libera.Hand` on the player's hand: **Collect External Shapes** with a negative Push strength pulls the sparks and filaments toward it. The preview has no hand.
- `FieldNoiseSphere.lfxproj`: **Swirl** = (**Noise** × **Bounds**) + **Bounds**: curl noise only inside a 3.5 m Primitive sphere, which also pulls strays back.
- `FieldSdfCrawl.lfxproj`: **Surface** = **Stick** + **Crawl**, two SDF Fields on one SDF Shape torus: Attract holds the dust just outside the ring and Flow slides it over the surface.
- `FieldVortexPuff.lfxproj`: **Jet** × **Nozzle** (a sphere that lasts 0.4 s) pushes **Air**, a Fluid Simulation Field, so the smoke rolls up into a vortex ring that travels along +X.
- `FieldWebLines.lfxproj`: **Pull**, a Derived Field from the topology **Web** of CpuPointSetTopology, gathers the dust onto the web's lines.
- `FluidWind.lfxproj`: **Breeze** blows along +X and the smoke reads every `Libera.Wind` Field through **Air** as a World force, so it leans to the right. Wind other effects leave behind (**Linger**) blows it too.

Open one with **File → Open** from `Assets/Samples` in the editor package, then open its World Field card.
