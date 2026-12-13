---
title: Moving from Niagara
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Render Graph](render-graph.md)

# Moving from Niagara

> **For:** effect artists and designers who know Unreal Engine's Niagara — find where each familiar feature lives in LIBERA FX, using the Effect Graph only (CPU and GPU particles, Direct Draw, materials, curves, the Render Graph and Scalability).

Marks in the tables: **✓ Same idea** (a feature that works the same way), **↔ Different way** (built from nodes, or a different concept), **✗ Missing** (not possible with the Effect Graph alone yet; the number is the tracking issue).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## The same ideas, different names

| You know | LIBERA FX |
|---|---|
| Niagara System | The effect (`.lfxproj`), opened as its root Effect Graph |
| Emitter | **CPU Particle** or **GPU Particle** node in the Effect Graph |
| Emitter Spawn / Emitter Update | The particle's **Emission** graph |
| Particle Spawn | **Spawn** stage |
| Particle Update | **Update** stage |
| Render (renderers) | Renderer cards, each with a **Render Graph** |
| Module / Scratch Pad | Nodes, standard modules and Graph Groups |
| User Parameters | Game I/O inputs, Spawn Input, Owner Matrix |
| Niagara Component | The engine's Spawnable component (SDK) |

One layer (one flame layer, say) sets its start values once in Spawn, moves each step in Update and draws through its renderer cards. Many modules you know become a few nodes in Spawn or Update; save combinations you reuse as Graph Groups.

## Feature map

### Spawning

| Feature | Status | In LIBERA FX |
|---|---|---|
| Spawn Rate | ✓ Same idea | **Emitter Rate** in the particle's [Emission](cpu-particles.md#emission-host-graph) graph. |
| Spawn Burst Instantaneous | ✓ Same idea | **Initial Burst** (once at start) or **Burst** fed by a Signal, in the Emission graph. |
| Spawn Per Unit | ↔ Different way | Build it from **Emitter Context** (current and previous transform) in the Emission graph; no one-node module yet (#170). |
| Shape Location (box, sphere, torus, cone) | ✓ Same idea | **Emitter Box / Sphere / Circle** nodes and the **Sphere / Box / Torus / Cone Location** standard modules in Spawn. |
| Shape Location (cylinder) | ↔ Different way | **Emitter Circle** plus a random height (**Random Float**). |
| Static / Skeletal Mesh Location | ✓ Same idea | [Point Sets](point-sets.md): **Point Set Sample** on a Procedural Model, Engine Mesh or Skeletal Mesh (bone groups, sections, weights). |
| Initialize Particle (lifetime, size, colour…) | ↔ Different way | Nodes in the **Spawn** stage: **Random Float / Random Vector3** (seeded by the particle) into **Particle Stage Output** (Life, Size, Color, Rotation). No single module yet (#170). |
| Add Velocity / Add Velocity in Cone | ↔ Different way | **Random Vector3** plus a base direction, through **Transform Direction** (Emitter Input matrix), into Velocity; **Radial Velocity** for outward speed. Cone spread is built with nodes (#170). |
| Inherit Velocity | ↔ Different way | **Emitter Input → Delta Matrix**, or the **Follow Emitter** standard module. |
| Local Space | ↔ Different way | Particles live in effect space. Wire a transform to **Emitter Matrix** and add **Follow Emitter** in Update to move them with the emitter. |
| Warmup Time | ✓ Same idea | **Warmup time (s)** on the CPU Particle, **Effect Warmup** on the root. |
| Max particles (fixed allocation) | ✓ Same idea | **Capacity** on the particle (fixed; going over stops the effect with an error). |
| Deterministic random seed | ✓ Same idea | **Seed** on the particle; same graph and seed give the same result ([Time and determinism](time-and-determinism.md)). |

### Update

| Feature | Status | In LIBERA FX |
|---|---|---|
| Solve Forces and Velocity | ✓ Same idea | **Integrate Motion** (position, velocity, acceleration, step) in Update. |
| Gravity Force | ✓ Same idea | **Gravity Force** standard module, into **Integrate Motion**. |
| Drag | ✓ Same idea | **Drag** standard module. |
| Vortex Velocity / Force | ✓ Same idea | **Vortex Force** standard module. |
| Acceleration Force / Linear Force | ✓ Same idea | Add any acceleration vector into **Integrate Motion**'s Acceleration. |
| Point Attraction Force | ↔ Different way | GPU: **Spring / Arrive** ([Particle Goals](particle-goals.md)). CPU: build direction × strength into the acceleration; no module yet (#170). |
| Curl Noise Force | ✓ Same idea | CPU particles: the **Noise Force** standard module (flowing curl noise), or the **Curl Noise**, **Turbulence**, **Fbm** and **Gradient Noise** nodes in Update. GPU particles: `curlnoise`, `turbulence`, `fbm` in the program, with the same values. |
| Scale Color / Color from curve | ↔ Different way | **Normalize Age** (or Age ÷ Life, **Saturate**) into **Linear interpolation** / **LerpVector4** or an **Float F-Curve** in Update. No gradient module yet (#170). |
| Scale Sprite Size / Scale Mesh Size | ↔ Different way | **Normalize Age** (or Age ÷ Life, **Saturate**) into **Linear interpolation** / **LerpVector4** or an **Float F-Curve** in Update. No gradient module yet (#170). |
| Sprite Rotation Rate / Mesh Rotation | ↔ Different way | Write **Rotation** (roll, radians) or **Orientation** (quaternion) in Update; quaternion helpers are coming (#156). |
| Limit velocity | ↔ Different way | Build it with **LengthVector3**, **Minimum** and **NormalizeVector3**; no module yet (#170). |
| Kill Particles in Volume | ↔ Different way | Set Life to the current Age (or 0) with **Compare** (or **Step**) and **Linear interpolation** in Update; no kill-volume module yet (#170). |
| Collision | ✓ Same idea | **Collide Plane**, **Collide Sphere** and **Collide Box** in a CPU Update (no Field), **Collide Shape** in a GPU Update: bounce, friction, inside a sphere or box, and a **Hit** output to kill, count or spawn from hits (Emit Event → [Event Points](point-sets.md#event-points)). See [Collision](cpu-particles.md#collide-with-planes-spheres-and-boxes). |
| Sub UV Animation | ✓ Same idea | [Sprite Animation](sprite-animation.md) on the sprite renderer (any cell layout, frame times, **Frame blending**). |
| Dynamic Material Parameters / custom attributes | ✓ Same idea | **Particle Custom Attribute** / **Set Particle Custom Attribute** (64 CPU slots; named GPU attributes); read in the Render Graph with **Render Particle Custom**. |
| Simulation stages, Grid 2D / 3D | ✗ Missing | Not in the Effect Graph alone; [Fluid 2D](fluid-2d.md) / [Fluid 3D](fluid-3d.md) and World Fields cover grid simulations (see Beyond). |
| Neighbor Grid 3D | ✗ Missing | Not in the Effect Graph alone; neighbour queries are Topology and World Field features (see Beyond). |
| GPU simulation, custom HLSL | ✓ Same idea | **GPU Particle** node; edit its kernels or write [.lsl shaders](shader-language.md). |

### Rendering

| Feature | Status | In LIBERA FX |
|---|---|---|
| Sprite Renderer | ✓ Same idea | **CPU / GPU Sprite Renderer** card, with its [Render Graph](render-graph.md). |
| Facing and alignment modes | ✓ Same idea | Render Graph orientation presets: **Camera Billboard**, **Particle Facing (velocity)**, **Target LookAt**; the **Facing** node for a fixed axis. |
| Mesh Renderer | ✓ Same idea | **CPU / GPU Model Renderer** card (Engine Model or Procedural Model). |
| Ribbon Renderer | ✓ Same idea | **CPU/GPU Ribbon Renderer** along a particle Trail, or a **Direct Ribbon Renderer** drawing a Ribbon Point History. Trails can keep a fixed length (**Length (distance)** / **Maximum length**), pin the texture to the world (UV mode **Tile (World)**) and thin or fade along their length (Render Graph **Normalized Age**). See [Ribbon renderer](ribbon-renderer.md). |
| Light Renderer | ✗ Missing | No light renderer yet (#150). |
| Decal Renderer | ✗ Missing | No decal renderer yet (#171). |
| Component Renderer | ✗ Missing | No per-particle scene objects; call game code with Game I/O script actions. |
| Sort mode (view depth, distance) | ✓ Same idea | **Sort particles** on the CPU Sprite / Model Renderer: view depth, distance, oldest or youngest first ([Draw smoke back to front](cpu-particles.md#sort-particles)). GPU renderers: not yet. Order between renderers and effects: [Draw order](draw-order.md). |
| Camera Offset | ↔ Different way | Offset Position toward **Render View** in the Render Graph; no module yet (#170). |
| Materials, dynamic parameters | ✓ Same idea | **Engine Material** or **Procedural Material** on the renderer's Material pin; colour reaches it as per-instance data. |
| Distortion / custom render targets | ✓ Same idea | **Target** cards: draw into a Render Texture slot such as **Distortion** ([Render targets](render-targets.md)). |
| Soft particles / depth fade (material) | ✗ Missing | No soft-particle or camera fade in the built-in materials yet (#169); an Engine Material can do it. |
| Fixed bounds | ✓ Same idea | Bounds on the [Draw order](draw-order.md#bounds) card. |

### Events and control

| Feature | Status | In LIBERA FX |
|---|---|---|
| Event handlers (death, collision, location) | ✗ Missing | Per particle: not yet (#152). Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs. |
| Emitter / System State (loop, inactive, complete) | ✓ Same idea | [Signals and lifecycle](signals-and-lifecycle.md): **On Start**, **Delay**, Phases (Start, Loop, End), **End automatically when idle**, **On Destroy**. |
| User Parameters | ✓ Same idea | [Game I/O](game-io.md) inputs, **Spawn Input** of a Spawnable Group, and the **Owner Matrix** fed by the engine. |
| Export particle data / Data Channels | ↔ Different way | [Game I/O](game-io.md) outputs and events; programmers can read CPU particles through the SDK. |
| Effect Types and Scalability | ✓ Same idea | **Scalability** node and platform profiles ([Quality and platform limits](scalability.md)). |
| Fixed tick delta | ✓ Same idea | **Fixed Step** on the effect root: 30, 60 or 120 Hz, off by default ([Fixed step](time-and-determinism.md#fixed-step)). It covers the CPU simulation; GPU particles and fluids still step per frame, and drawing shows the last step (no interpolation). |

## Not there yet

What the Effect Graph alone cannot do yet, with the issue that tracks it. The right-hand column of the tables shows the closest way today.

* CPU particles cannot collide with the scene depth yet (#167). Planes, spheres and boxes need no Field; GPU particles collide with the scene depth through a Scene Depth Field.
* No per-particle scene objects; call game code with Game I/O script actions.
* No decal renderer yet (#171).
* Fixed Step does not cover GPU particles and fluids yet, and drawing is not interpolated between steps (#147).
* Not in the Effect Graph alone; [Fluid 2D](fluid-2d.md) / [Fluid 3D](fluid-3d.md) and World Fields cover grid simulations (see Beyond).
* No light renderer yet (#150).
* Not in the Effect Graph alone; neighbour queries are Topology and World Field features (see Beyond).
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
