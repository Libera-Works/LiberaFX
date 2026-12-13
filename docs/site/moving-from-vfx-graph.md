---
title: Moving from Unity VFX Graph
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Render Graph](render-graph.md)

# Moving from Unity VFX Graph

> **For:** effect artists and designers who know Unity's Visual Effect Graph — find where each familiar feature lives in LIBERA FX, using the Effect Graph only (CPU and GPU particles, Direct Draw, materials, curves, the Render Graph and Scalability).

Marks in the tables: **✓ Same idea** (a feature that works the same way), **↔ Different way** (built from nodes, or a different concept), **✗ Missing** (not possible with the Effect Graph alone yet; the number is the tracking issue).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## The same ideas, different names

| You know | LIBERA FX |
|---|---|
| Visual Effect asset | The effect (`.lfxproj`), opened as its root Effect Graph |
| System (GPU) | **GPU Particle**, or **CPU Particle** when you want CPU |
| Spawn context | The particle's **Emission** graph |
| Initialize Particle context | **Spawn** stage |
| Update Particle context | **Update** stage |
| Output contexts | Renderer cards, each with a **Render Graph** |
| Blocks / Operators | Nodes and standard modules |
| Subgraphs | Graph Groups |
| Exposed properties / Property Binders | Game I/O inputs, Owner Matrix |
| Events (OnPlay, OnStop, custom) | Signals, Game I/O **Input Signal** |

One layer (one flame layer, say) sets its start values once in Spawn, moves each step in Update and draws through its renderer cards. Many modules you know become a few nodes in Spawn or Update; save combinations you reuse as Graph Groups.

## Feature map

### Spawning

| Feature | Status | In LIBERA FX |
|---|---|---|
| Constant Spawn Rate | ✓ Same idea | **Emitter Rate** in the particle's [Emission](cpu-particles.md#emission-host-graph) graph. |
| Single Burst | ✓ Same idea | **Initial Burst** (once at start) or **Burst** fed by a Signal, in the Emission graph. |
| Periodic Burst | ↔ Different way | **Burst** fed by a repeating Signal (Timeline keys, **Delay**); no cycle count or probability setting on the Burst itself. |
| Spawn over distance | ↔ Different way | Build it from **Emitter Context** (current and previous transform) in the Emission graph; no one-node module yet (#170). |
| Set Position (AABox, Sphere, Circle, Cone, Torus) | ✓ Same idea | **Emitter Box / Sphere / Circle** nodes and the **Sphere / Box / Torus / Cone Location** standard modules in Spawn. |
| Set Position (Line, Sequential) | ↔ Different way | **Linear interpolation** between two points by **Random Float** or Particle ID. |
| Set Position (Mesh, Skinned Mesh), Point Cache | ✓ Same idea | [Point Sets](point-sets.md): **Point Set Sample** on a Procedural Model, Engine Mesh or Skeletal Mesh (bone groups, sections, weights). |
| Set Position (Depth) | ✗ Missing | Not in the Effect Graph alone; a Scene Depth Field gives positions on what the camera sees (see Beyond). |
| Set Lifetime / Size / Color Random | ↔ Different way | Nodes in the **Spawn** stage: **Random Float / Random Vector3** (seeded by the particle) into **Particle Stage Output** (Life, Size, Color, Rotation). No single module yet (#170). |
| Set Velocity Random / from Direction & Speed | ↔ Different way | **Random Vector3** plus a base direction, through **Transform Direction** (Emitter Input matrix), into Velocity; **Radial Velocity** for outward speed. Cone spread is built with nodes (#170). |
| Inherit source velocity | ↔ Different way | **Emitter Input → Delta Matrix**, or the **Follow Emitter** standard module. |
| Local / World space | ↔ Different way | Particles live in effect space. Wire a transform to **Emitter Matrix** and add **Follow Emitter** in Update to move them with the emitter. |
| Prewarm | ✓ Same idea | **Warmup time (s)** on the CPU Particle, **Effect Warmup** on the root. |
| Capacity | ✓ Same idea | **Capacity** on the particle (fixed; going over stops the effect with an error). |
| Random seed | ✓ Same idea | **Seed** on the particle; same graph and seed give the same result ([Time and determinism](time-and-determinism.md)). |

### Update

| Feature | Status | In LIBERA FX |
|---|---|---|
| Integration (Update Position) | ✓ Same idea | **Integrate Motion** (position, velocity, acceleration, step) in Update. |
| Gravity | ✓ Same idea | **Gravity Force** standard module, into **Integrate Motion**. |
| Linear Drag | ✓ Same idea | **Drag** standard module. |
| Force (constant) | ✓ Same idea | Add any acceleration vector into **Integrate Motion**'s Acceleration. |
| Turbulence | ✓ Same idea | CPU particles: the **Noise Force** standard module (flowing curl noise), or the **Curl Noise**, **Turbulence**, **Fbm** and **Gradient Noise** nodes in Update. GPU particles: `curlnoise`, `turbulence`, `fbm` in the program, with the same values. |
| Vector Field Force | ✗ Missing | Not in the Effect Graph alone; a Flow Map or other [World Field](fields.md) drives particles (see Beyond). |
| Conform to Sphere / Attractor | ↔ Different way | GPU: **Spring / Arrive** ([Particle Goals](particle-goals.md)). CPU: build direction × strength into the acceleration; no module yet (#170). |
| Set Color over Life (gradient) | ↔ Different way | **Normalize Age** (or Age ÷ Life, **Saturate**) into **Linear interpolation** / **LerpVector4** or an **Float F-Curve** in Update. No gradient module yet (#170). |
| Set Size over Life | ↔ Different way | **Normalize Age** (or Age ÷ Life, **Saturate**) into **Linear interpolation** / **LerpVector4** or an **Float F-Curve** in Update. No gradient module yet (#170). |
| Set Size / Color by Speed | ↔ Different way | **LengthVector3** of Velocity, remapped, into Size or Color in Update. |
| Angular velocity / Orient | ↔ Different way | Write **Rotation** (roll, radians) or **Orientation** (quaternion) in Update; quaternion helpers are coming (#156). |
| Kill (AABox, Sphere) | ↔ Different way | Set Life to the current Age (or 0) with **Compare** (or **Step**) and **Linear interpolation** in Update; no kill-volume module yet (#170). |
| Collide with Plane / Sphere / AABox | ✓ Same idea | **Collide Plane**, **Collide Sphere** and **Collide Box** in a CPU Update (no Field), **Collide Shape** in a GPU Update: bounce, friction, inside a sphere or box, and a **Hit** output to kill, count or spawn from hits (Emit Event → [Event Points](point-sets.md#event-points)). See [Collision](cpu-particles.md#collide-with-planes-spheres-and-boxes). |
| Collide with Depth Buffer / SDF | ↔ Different way | GPU particles: **Collide** with a Scene Depth Field (what the camera sees) or an SDF Field. CPU particles cannot read the scene depth yet (#167). Plane / sphere / box shapes need no Field. |
| Flipbook Player | ✓ Same idea | [Sprite Animation](sprite-animation.md) on the sprite renderer (any cell layout, frame times, **Frame blending**). |
| Custom attributes | ✓ Same idea | **Particle Custom Attribute** / **Set Particle Custom Attribute** (64 CPU slots; named GPU attributes); read in the Render Graph with **Render Particle Custom**. |
| Custom HLSL block | ✓ Same idea | Write [.lsl shaders](shader-language.md); they compile to every engine. |

### Rendering

| Feature | Status | In LIBERA FX |
|---|---|---|
| Output Particle Quad | ✓ Same idea | **CPU / GPU Sprite Renderer** card, with its [Render Graph](render-graph.md). |
| Orient: Face Camera, Along Velocity, Fixed Axis | ✓ Same idea | Render Graph orientation presets: **Camera Billboard**, **Particle Facing (velocity)**, **Target LookAt**; the **Facing** node for a fixed axis. |
| Output Particle Mesh | ✓ Same idea | **CPU / GPU Model Renderer** card (Engine Model or Procedural Model). |
| Output Particle Strip | ✓ Same idea | **CPU/GPU Ribbon Renderer** along a particle Trail, or a **Direct Ribbon Renderer** drawing a Ribbon Point History. Trails can keep a fixed length (**Length (distance)** / **Maximum length**), pin the texture to the world (UV mode **Tile (World)**) and thin or fade along their length (Render Graph **Normalized Age**). See [Ribbon renderer](ribbon-renderer.md). |
| Output Point / Line | ↔ Different way | **Particle Facing (velocity)** sprite with a thin Size. |
| Output Decal | ✗ Missing | No decal renderer yet (#171). |
| Sort | ✓ Same idea | **Sort particles** on the CPU Sprite / Model Renderer: view depth, distance, oldest or youngest first ([Draw smoke back to front](cpu-particles.md#sort-particles)). GPU renderers: not yet. Order between renderers and effects: [Draw order](draw-order.md). |
| Soft Particle / Camera Fade | ✗ Missing | No soft-particle or camera fade in the built-in materials yet (#169); an Engine Material can do it. |
| Shader Graph outputs | ✓ Same idea | **Engine Material** or **Procedural Material** on the renderer's Material pin; colour reaches it as per-instance data. |
| Distortion output | ✓ Same idea | **Target** cards: draw into a Render Texture slot such as **Distortion** ([Render targets](render-targets.md)). |
| Bounds (manual or recorded) | ✓ Same idea | Bounds on the [Draw order](draw-order.md#bounds) card. |

### Events and control

| Feature | Status | In LIBERA FX |
|---|---|---|
| GPU Events (Trigger on Die / Collide / Always) | ✗ Missing | Per particle: not yet (#152). Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs. |
| OnPlay / OnStop / custom events | ✓ Same idea | Effect inputs: **Input Signal** from [Game I/O](game-io.md) into a **Burst** or any part. |
| Exposed properties | ✓ Same idea | [Game I/O](game-io.md) inputs, **Spawn Input** of a Spawnable Group, and the **Owner Matrix** fed by the engine. |
| Output Event (to scripts) | ↔ Different way | [Game I/O](game-io.md) outputs and events; programmers can read CPU particles through the SDK. |
| Quality settings / LOD | ✓ Same idea | **Scalability** node and platform profiles ([Quality and platform limits](scalability.md)). |
| Fixed delta time | ↔ Different way | **Fixed Step** on the effect root: 30, 60 or 120 Hz, off by default ([Fixed step](time-and-determinism.md#fixed-step)). It covers the CPU simulation; GPU particles and fluids still step per frame, and drawing shows the last step (no interpolation). |
| Instancing and batching | ✓ Same idea | Each renderer draws all its particles in one batch; no scene object per particle. |

## Not there yet

What the Effect Graph alone cannot do yet, with the issue that tracks it. The right-hand column of the tables shows the closest way today.

* CPU particles cannot collide with the scene depth yet (#167). Planes, spheres and boxes need no Field; GPU particles collide with the scene depth through a Scene Depth Field.
* No decal renderer yet (#171).
* Not in the Effect Graph alone; a Scene Depth Field gives positions on what the camera sees (see Beyond).
* Fixed Step does not cover GPU particles and fluids yet, and drawing is not interpolated between steps (#147).
* No soft-particle or camera fade in the built-in materials yet (#169); an Engine Material can do it.
* GPU Sprite / Model renderers do not sort their particles yet (#168); CPU renderers do ([Draw smoke back to front](cpu-particles.md#sort-particles)).
* Per particle: not yet (#152). Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs.
* Not in the Effect Graph alone; a Flow Map or other [World Field](fields.md) drives particles (see Beyond).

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
