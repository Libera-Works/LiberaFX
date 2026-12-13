---
title: Moving from Unity's Particle System (Shuriken)
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Render Graph](render-graph.md)

# Moving from Unity's Particle System (Shuriken)

> **For:** effect artists and designers who know Unity's built-in Particle System (Shuriken) — find where each familiar feature lives in LIBERA FX, using the Effect Graph only (CPU and GPU particles, Direct Draw, materials, curves, the Render Graph and Scalability).

Marks in the tables: **✓ Same idea** (a feature that works the same way), **↔ Different way** (built from nodes, or a different concept), **✗ Missing** (not possible with the Effect Graph alone yet; the number is the tracking issue).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## The same ideas, different names

| You know | LIBERA FX |
|---|---|
| Particle System component | The effect (`.lfxproj`) played by the engine's Spawnable component |
| One Particle System | One **CPU Particle** (or **GPU Particle**) node |
| Child Particle Systems | Several particle nodes in one Effect Graph |
| Main module (start values) | **Spawn** stage |
| Emission module | The particle's **Emission** graph |
| …over Lifetime modules | **Update** stage |
| Renderer module | Renderer cards, each with a **Render Graph** |

One layer (one flame layer, say) sets its start values once in Spawn, moves each step in Update and draws through its renderer cards. Many modules you know become a few nodes in Spawn or Update; save combinations you reuse as Graph Groups.

## Feature map

### Main module

| Feature | Status | In LIBERA FX |
|---|---|---|
| Duration, Looping | ↔ Different way | A **Spawnable Group** with **Life Time**, or Emitter Rate 0 and **End automatically when idle**. |
| Prewarm | ✓ Same idea | **Warmup time (s)** on the CPU Particle, **Effect Warmup** on the root. |
| Start Delay | ✓ Same idea | **Delay** node before the particle's start Signal. |
| Start Lifetime / Speed / Size / Rotation / Color | ↔ Different way | Nodes in the **Spawn** stage: **Random Float / Random Vector3** (seeded by the particle) into **Particle Stage Output** (Life, Size, Color, Rotation). No single module yet (#170). |
| Gravity Modifier | ✓ Same idea | **Gravity Force** standard module, into **Integrate Motion**. |
| Simulation Space (Local / World) | ↔ Different way | Particles live in effect space. Wire a transform to **Emitter Matrix** and add **Follow Emitter** in Update to move them with the emitter. |
| Simulation Speed | ↔ Different way | The game advances the effect with its own time (pause and slow motion follow it); no per-effect speed setting in the graph. |
| Scaling Mode | ↔ Different way | The **Owner Matrix** scale reaches the Draw and Emitter matrices. |
| Max Particles | ✓ Same idea | **Capacity** on the particle (fixed; going over stops the effect with an error). |
| Random seed | ✓ Same idea | **Seed** on the particle; same graph and seed give the same result ([Time and determinism](time-and-determinism.md)). |
| Stop Action, Culling Mode | ↔ Different way | Bounds and [Draws nobody sees](scalability.md#unseen-draws). |

### Emission and Shape

| Feature | Status | In LIBERA FX |
|---|---|---|
| Rate over Time | ✓ Same idea | **Emitter Rate** in the particle's [Emission](cpu-particles.md#emission-host-graph) graph. |
| Rate over Distance | ↔ Different way | Build it from **Emitter Context** (current and previous transform) in the Emission graph; no one-node module yet (#170). |
| Bursts (cycles, interval, probability) | ↔ Different way | **Burst** fed by a repeating Signal (Timeline keys, **Delay**); no cycle count or probability setting on the Burst itself. |
| Shape: Sphere, Cone, Donut, Box, Circle | ✓ Same idea | **Emitter Box / Sphere / Circle** nodes and the **Sphere / Box / Torus / Cone Location** standard modules in Spawn. |
| Shape: Edge, Rectangle | ↔ Different way | **Linear interpolation** between two points by **Random Float** or Particle ID. |
| Shape: Mesh, Skinned Mesh Renderer | ✓ Same idea | [Point Sets](point-sets.md): **Point Set Sample** on a Procedural Model, Engine Mesh or Skeletal Mesh (bone groups, sections, weights). |

### Over lifetime

| Feature | Status | In LIBERA FX |
|---|---|---|
| Velocity over Lifetime (linear, orbital, radial) | ↔ Different way | **Vortex Force** (around an axis) or **Radial Velocity** (outward). |
| Limit Velocity over Lifetime (Drag) | ✓ Same idea | **Drag** standard module. |
| Limit Velocity over Lifetime (speed limit) | ↔ Different way | Build it with **LengthVector3**, **Minimum** and **NormalizeVector3**; no module yet (#170). |
| Inherit Velocity | ↔ Different way | **Emitter Input → Delta Matrix**, or the **Follow Emitter** standard module. |
| Force over Lifetime | ✓ Same idea | Add any acceleration vector into **Integrate Motion**'s Acceleration. |
| Color over Lifetime | ↔ Different way | **Normalize Age** (or Age ÷ Life, **Saturate**) into **Linear interpolation** / **LerpVector4** or an **Float F-Curve** in Update. No gradient module yet (#170). |
| Color by Speed / Size by Speed | ↔ Different way | **LengthVector3** of Velocity, remapped, into Size or Color in Update. |
| Size over Lifetime | ↔ Different way | **Normalize Age** (or Age ÷ Life, **Saturate**) into **Linear interpolation** / **LerpVector4** or an **Float F-Curve** in Update. No gradient module yet (#170). |
| Rotation over Lifetime / by Speed | ↔ Different way | Write **Rotation** (roll, radians) or **Orientation** (quaternion) in Update; quaternion helpers are coming (#156). |
| External Forces | ✗ Missing | Not in the Effect Graph alone; wind and force zones across effects are [World Fields](fields.md) (see Beyond). |
| Noise | ✓ Same idea | CPU particles: the **Noise Force** standard module (flowing curl noise), or the **Curl Noise**, **Turbulence**, **Fbm** and **Gradient Noise** nodes in Update. GPU particles: `curlnoise`, `turbulence`, `fbm` in the program, with the same values. |
| Collision (Planes, World) | ✓ Same idea | **Collide Plane**, **Collide Sphere** and **Collide Box** in a CPU Update (no Field), **Collide Shape** in a GPU Update: bounce, friction, inside a sphere or box, and a **Hit** output to kill, count or spawn from hits (Emit Event → [Event Points](point-sets.md#event-points)). See [Collision](cpu-particles.md#collide-with-planes-spheres-and-boxes). |
| Triggers | ↔ Different way | Set Life to the current Age (or 0) with **Compare** (or **Step**) and **Linear interpolation** in Update; no kill-volume module yet (#170). |
| Sub Emitters (Birth, Collision, Death) | ✗ Missing | Per particle: not yet (#152). Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs. |
| Texture Sheet Animation | ✓ Same idea | [Sprite Animation](sprite-animation.md) on the sprite renderer (any cell layout, frame times, **Frame blending**). |
| Custom Data | ✓ Same idea | **Particle Custom Attribute** / **Set Particle Custom Attribute** (64 CPU slots; named GPU attributes); read in the Render Graph with **Render Particle Custom**. |

### Rendering

| Feature | Status | In LIBERA FX |
|---|---|---|
| Lights module | ✗ Missing | No light renderer yet (#150). |
| Trails module | ✓ Same idea | **CPU/GPU Ribbon Renderer** along a particle Trail, or a **Direct Ribbon Renderer** drawing a Ribbon Point History. Trails can keep a fixed length (**Length (distance)** / **Maximum length**), pin the texture to the world (UV mode **Tile (World)**) and thin or fade along their length (Render Graph **Normalized Age**). See [Ribbon renderer](ribbon-renderer.md). |
| Render Mode: Billboard, Stretched Billboard | ✓ Same idea | Render Graph orientation presets: **Camera Billboard**, **Particle Facing (velocity)**, **Target LookAt**; the **Facing** node for a fixed axis. |
| Render Mode: Horizontal / Vertical Billboard | ↔ Different way | **Facing (Axis)** in the Render Graph (for example a horizontal or vertical billboard). |
| Render Mode: Mesh | ✓ Same idea | **CPU / GPU Model Renderer** card (Engine Model or Procedural Model). |
| Material, Trail Material | ✓ Same idea | **Engine Material** or **Procedural Material** on the renderer's Material pin; colour reaches it as per-instance data. |
| Sort Mode | ✓ Same idea | **Sort particles** on the CPU Sprite / Model Renderer: view depth, distance, oldest or youngest first ([Draw smoke back to front](cpu-particles.md#sort-particles)). GPU renderers: not yet. Order between renderers and effects: [Draw order](draw-order.md). |
| Sorting Fudge, Order in Layer | ✓ Same idea | **Draw Stack** order and Sort Groups on the [Draw order](draw-order.md) card. |
| Soft Particles (shader) | ✗ Missing | No soft-particle or camera fade in the built-in materials yet (#169); an Engine Material can do it. |
| GPU instancing | ✓ Same idea | Each renderer draws all its particles in one batch; no scene object per particle. |

## Not there yet

What the Effect Graph alone cannot do yet, with the issue that tracks it. The right-hand column of the tables shows the closest way today.

* CPU particles cannot collide with the scene depth yet (#167). Planes, spheres and boxes need no Field; GPU particles collide with the scene depth through a Scene Depth Field.
* Not in the Effect Graph alone; wind and force zones across effects are [World Fields](fields.md) (see Beyond).
* No light renderer yet (#150).
* No soft-particle or camera fade in the built-in materials yet (#169); an Engine Material can do it.
* GPU Sprite / Model renderers do not sort their particles yet (#168); CPU renderers do ([Draw smoke back to front](cpu-particles.md#sort-particles)).
* Per particle: not yet (#152). Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs.

## Open the reference effects

Bundled samples build the classic effects with the Effect Graph only. Open them from `Assets/Samples` with **File → Open** and compare their Spawn, Update and renderer cards with what you know. None of them uses a Field, Topology or Attribute graph.

| Sample | What it shows |
|---|---|
| `ReferenceFire.lfxproj` | Fire: flames, embers and smoke above them (looping). |
| `ReferenceSmoke.lfxproj` | Smoke: alpha-blended puffs that grow as they rise. |
| `ReferenceSparks.lfxproj` | Sparks: velocity-aligned streaks under gravity. |
| `ReferenceExplosion.lfxproj` | Explosion (one shot): flash, fireball, debris sparks, smoke and a shock ring. |
| `ReferenceHitImpact.lfxproj` | Hit impact (one shot): flash, sparks and a ring. |
| `ReferenceMuzzleFlash.lfxproj` | Muzzle flash (one shot): core, cone along +Z and smoke. |
| `ReferenceMagicCircle.lfxproj` | Magic circle: two turning Direct Draw circles and rising motes. |
| `ReferenceRainSnow.lfxproj` | Rain and snow: a box of rain streaks and drifting snow. |
| `ReferencePortal.lfxproj` | Portal: an upright turning rim and swirl, with motes pulled into the centre. |
| `ReferenceTrail.lfxproj` | Trail: a glowing head circles and bobs, leaving a 3 m trail with a world-pinned texture, a head glow and sparks. |

For more trails and ribbons, see [Ribbon renderer](ribbon-renderer.md).

## Beyond: what other tools do not have

* [World Fields](fields.md): forces, wind and density shared across effects; a Scene Depth Field lets GPU particles collide with what the camera sees.
* [Topology](particle-topology.md): links between particles (ribbons, shortest paths, travelling waves).
* [Point Attributes](point-sets.md): named values on points of a shape, used for emission.
* [Fluid 2D](fluid-2d.md) / [Fluid 3D](fluid-3d.md): grid simulations for smoke, fire and water.
* One effect plays the same in Unreal, Unity and Godot (the real differences are listed in [Engine differences](engine-differences.md)).

## Next steps

* [Make a fountain](first-fountain.md): Spawn, Update and a renderer, one step at a time.
* [CPU particles](cpu-particles.md) and [GPU particles](gpu-particles.md): stages, standard modules and limits.
* [Render Graph](render-graph.md): orientation, colour and size just before drawing.
