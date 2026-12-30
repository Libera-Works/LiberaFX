---
title: Moving from Unity VFX Graph
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Render Graph](render-graph.md)

# Moving from Unity VFX Graph

> **For:** effect artists and designers who know Unity's Visual Effect Graph — find where each familiar feature lives in LIBERA FX, using the Effect Graph only (CPU and GPU particles, Direct Draw, materials, curves, the Render Graph and Scalability).

Marks in the tables: **✓ Same idea** (a feature that works the same way), **↔ Different way** (built from nodes, or a different concept), **✗ Missing** (not possible with the Effect Graph alone yet; the number is the tracking issue).

The marks say whether the idea exists in LIBERA FX. They do not say that it was checked in your engine: that is in [Engine differences](engine-differences.md#marks). Nothing is imported automatically: use this page to rebuild an effect by hand.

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

One layer (one flame layer, say) sets its start values once in Spawn, moves each step in Update and draws through its renderer cards. The modules you know are [standard modules](cpu-particles.md#standard-modules) placed in Spawn or Update (Initialize Particle, Add Velocity, Size / Color over Life, Drag, Noise Force…), set in the Inspector; the rest are a few nodes. Save combinations you reuse as Graph Groups. The same modules work in the kernels of GPU particles ([GPU standard modules](gpu-particles.md#gpu-standard-modules)).

## A different way of thinking {#mindset}

Three habits change when you come to LIBERA FX:

* **Place an effect once and emit with signals.** Instead of instantiating a Visual Effect for every hit, keep one effect in the level or on the actor and fire a signal with the hit's position; each firing starts its own Spawnable instance. Creating the effect costs nothing during play, and one effect can hold every variant (every element of a hit, every move of an enemy). See [Emit without new effects](emit-without-new-effects.md).
* **Build by connecting domains.** Points (Point Sets), Fields, the effect's particles, Topology and Draw are separate graphs that pass data through explicit connections; the root page shows how they are wired. A World Field (wind, say) that one effect writes is read by every effect in the world, and shared points by every effect that reads their name.
* **Author once for three engines.** The same `.lfxp` plays in Unreal Engine, Unity and Godot with the same simulation; the engine supplies the scene, the camera and the draw calls ([Engine differences](engine-differences.md)).

## Feature map

### Spawning

| Feature | Status | In LIBERA FX |
|---|---|---|
| Constant Spawn Rate | ✓ Same idea | **Emitter Rate** in the particle's [Emission](cpu-particles.md#emission-host-graph) graph. |
| Single Burst | ✓ Same idea | **Initial Burst** (once at start) or **Burst** fed by a Signal, in the Emission graph. |
| Periodic Burst | ↔ Different way | **Burst** fed by a repeating Signal (Timeline keys, **Delay**); no cycle count or probability setting on the Burst itself. |
| Spawn over distance | ✓ Same idea | **Spawn per Unit Distance** standard module in the Emission graph; add its Emitted Total into Spawn requests. |
| Set Position (AABox, Sphere, Circle, Cone, Torus) | ✓ Same idea | **Emit from Shape** (New: Sphere, Box or Circle) and the **Sphere / Box / Torus / Cone Location** standard modules in Spawn. |
| Set Position (Line, Sequential) | ↔ Different way | **Linear interpolation** between two points by **Random Scalar** or Particle ID. |
| Set Position (Mesh, Skinned Mesh), Point Cache | ✓ Same idea | [Point Sets](point-sets.md): **Point Set Sample** on a Procedural Model, Engine Mesh or Skeletal Mesh (bone groups, sections, weights). |
| Set Position (Depth) | ✗ Missing | Not in the Effect Graph alone; a Scene Depth Field gives positions on what the camera sees (see Beyond). |
| Set Lifetime / Size / Color Random | ✓ Same idea | **Initialize Particle** standard module in Spawn: random Life, Size (± Size Random), Color, random Rotation and Inverse Mass in one node. See [Standard modules](cpu-particles.md#standard-modules). |
| Set Velocity Random / from Direction & Speed | ✓ Same idea | **Add Velocity** standard module (a cone around Direction, random speed), **Add Velocity from Point** for outward speed; turn with the emitter through **Transform Direction**. See [Standard modules](cpu-particles.md#standard-modules). |
| Inherit source velocity | ✓ Same idea | **Inherit Velocity** standard module in Spawn (Amount); **Follow Emitter** in Update to keep following. |
| Local / World space | ↔ Different way | Particles live in effect space. Wire a transform to **Emitter Matrix** and add **Follow Emitter** in Update to move them with the emitter. |
| Prewarm | ✓ Same idea | [Effect Warmup](time-and-determinism.md#effect-warmup) on the root, for the whole effect. CPU particles only. |
| Capacity | ✓ Same idea | **Particle capacity** on the particle (fixed; what goes over it is [not born, and counted](limits-and-costs.md#what-is-counted)). |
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
| Conform to Sphere / Attractor | ✓ Same idea | CPU: **Point Attraction Force** standard module (Strength, Radius falloff). GPU: the same module [in the Update kernel](gpu-particles.md#gpu-standard-modules), or **Spring / Arrive** ([Goals](particle-goals.md)). |
| Set Color over Life (gradient) | ✓ Same idea | **Color over Life** (Start → End Color, Fade In / Out, Alpha Curve) or **Alpha over Life** standard modules in Update. |
| Set Size over Life | ✓ Same idea | **Size over Life** standard module (Start / End Scale and a Scale Curve); **Size by Speed** for speed. |
| Set Size / Color by Speed | ✓ Same idea | **Size by Speed** / **Color by Speed** standard modules in Update. |
| Angular velocity / Orient | ✓ Same idea | **Rotation Rate** (degrees per second, ± random) or **Rotation over Life** standard modules for the roll; write **Orientation** (quaternion) for meshes. |
| Kill (AABox, Sphere) | ✓ Same idea | **Kill in Sphere** / **Kill in Box** standard modules in Update (Invert to kill outside). |
| Collide with Plane / Sphere / AABox | ✓ Same idea | **Collide Plane**, **Collide Sphere** and **Collide Box** in a CPU Update (no Field), **Collide Shape** in a GPU Update: bounce, friction, inside a sphere or box, and a **Hit** output to kill, count or spawn from hits (Emit Event → [Event Points](point-sets.md#event-points)). See [Collision](cpu-particles.md#collide-with-planes-spheres-and-boxes). |
| Collide with Depth Buffer / SDF | ↔ Different way | GPU particles: **Collide** with a Scene Depth Field (what the camera sees) or an SDF Field. CPU particles: **Collide Scene Depth** (no Field; only what is on screen, with a depth one or two frames old), see [Collide with what the camera sees](cpu-particles.md#collide-with-the-scene-depth). Plane / sphere / box shapes need no Field. |
| Flipbook Player | ✓ Same idea | [Sprite Animation](sprite-animation.md) on the sprite renderer (any cell layout, frame times, **Frame blending**). |
| Custom attributes | ✓ Same idea | **Particle Custom Attribute** / **Set Particle Custom Attribute**, by name on CPU and GPU; read in the Render Graph with **Render Particle Custom**. |
| Custom HLSL block | ✓ Same idea | Write [.lsl shaders](shader-language.md); they compile to every engine. |

### Rendering

Decals, soft particles, distortion, fluids and GPU particles also depend on the renderer of your project: see [What each renderer can draw](engine-differences.md#renderers).

| Feature | Status | In LIBERA FX |
|---|---|---|
| Output Particle Quad | ✓ Same idea | **CPU / GPU Sprite Renderer** card, with its [Render Graph](render-graph.md). |
| Orient: Face Camera, Along Velocity, Fixed Axis | ✓ Same idea | Render Graph orientation presets: **Camera Billboard**, **Particle Facing (velocity)**, **Target LookAt**; the **Facing** node for a fixed axis. |
| Output Particle Mesh | ✓ Same idea | **CPU / GPU Model Renderer** card (Engine Model or Procedural Model). |
| Output Particle Strip | ✓ Same idea | **CPU/GPU Ribbon Renderer** along a particle Trail, or a **Direct Ribbon Renderer** drawing a Ribbon Point History. Trails can keep a fixed length (**Length (distance)** / **Maximum length**), pin the texture to the world (UV mode **Tile (World)**) and thin or fade along their length (Render Graph **Normalized Age**). See [Ribbon renderer](ribbon-renderer.md). |
| Output Particle Line / beams | ↔ Different way | Particles stretched along their velocity (Render Graph preset **Stretch by Speed**) for lines; for a beam, a **Direct Ribbon** with the material [Glowing Line](procedural-resources.md#glowing-line), placed and stretched between two points by **Transform Between Points**, see `ReferenceBeam.lfxproj`. |
| Output Point / Line | ↔ Different way | **Particle Facing (velocity)** sprite with a thin Size. |
| Output Decal | ✓ Same idea | **CPU Decal Renderer** (one decal per particle) or **Direct Decal Renderer** in a Direct Draw, drawn by URP Decal Projectors; see [Decal renderer](decal-renderer.md). GPU particles have a **GPU Decal Renderer** (its decals follow a few frames late). |
| Sort | ✓ Same idea | **Sort particles** on the CPU and GPU Sprite / Model Renderer: view depth, distance, oldest or youngest first ([Draw smoke back to front](cpu-particles.md#sort-particles)). An exact or a faster approximate [Sort method](cpu-particles.md#sort-method). Order between renderers and effects: [Draw order](draw-order.md). |
| Soft Particle / Camera Fade | ✓ Same idea | **Depth Fade** (soft particle) and **Camera Fade** in a [Procedural Material](procedural-resources.md#soft-particles), multiplied into alpha; an Engine Material can do it too. With no Material connected, the sprite renderer's **Soft distance** and **Camera fade** settings do the same. |
| Shader Graph outputs | ✓ Same idea | **Engine Material** or **Procedural Material** on the renderer's Material pin; colour reaches it as per-instance data. |
| Distortion output | ✓ Same idea | **Target** cards: draw into a Render Texture slot such as **Distortion** ([Render Target](render-targets.md)). |
| Bounds (manual or recorded) | ✓ Same idea | Bounds on the [Draw order](draw-order.md#bounds) card. |

### Events and control

| Feature | Status | In LIBERA FX |
|---|---|---|
| GPU Events (Trigger on Die / Collide / Always) | ↔ Different way | Per particle: **Emit Event** in the Update of a CPU or GPU particle marks a particle (on death, on a **Hit**, or on any condition) and [Event Points](point-sets.md#event-points) spawns from those positions. The events of GPU particles reach GPU particles one frame later, and CPU particles 2–3 frames later, where some can be missed ([GPU events](point-sets.md#gpu-event-points)). Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs. |
| OnPlay / OnStop / custom events | ✓ Same idea | Effect inputs: **Input Signal** from [Game I/O](game-io.md) into a **Burst** or any part. |
| Exposed properties | ✓ Same idea | [Game I/O](game-io.md) inputs, **Spawn Input** of a Spawnable Group, and the **Owner Matrix** fed by the engine. |
| Output Event (to scripts) | ↔ Different way | [Game I/O](game-io.md) outputs and events; programmers can read CPU particles through the SDK. |
| Quality settings / LOD | ✓ Same idea | **Scalability** node and platform profiles ([Quality and platform limits](scalability.md)). |
| Fixed delta time | ↔ Different way | **Fixed Step** on the effect root: 30, 60 or 120 Hz, off by default ([Fixed step](time-and-determinism.md#fixed-step)). It covers CPU and GPU particles and fluids; particles are drawn interpolated between the last two steps (one step behind; the game can turn it off), fluids at the last step. |
| Instancing and batching | ✓ Same idea | Each renderer draws all its particles in one batch; no scene object per particle. |

## Not there yet

What the Effect Graph alone cannot do yet, with the issue that tracks it. The right-hand column of the tables shows the closest way today.

* Set Position (Depth): not in the Effect Graph alone; a Scene Depth Field gives positions on what the camera sees (see Beyond).
* Vector Field Force: not in the Effect Graph alone; a Flow Map or other [World Field](fields.md) drives particles (see Beyond).

## Open the reference effects

Bundled samples build the classic effects with the Effect Graph and simple shapes to emit from. Open them from `Assets/Samples` with **File → Open** and compare their Spawn, Update and renderer cards with what you know. None of them uses a Field or Topology graph, and the Attribute Graph only holds those shapes.

| Sample | What it shows |
|---|---|
| `ReferenceFire.lfxproj` | Fire: flames, embers and smoke above them (looping). |
| `ReferenceSmoke.lfxproj` | Smoke: alpha-blended puffs that grow as they rise. |
| `ReferenceSparks.lfxproj` | Sparks: velocity-aligned streaks under gravity. |
| `ReferenceExplosion.lfxproj` | Explosion (one shot): flash, fireball, debris sparks, smoke, a shock ring and a scorch mark. |
| `HitMarkBasic.lfxproj` | Hit mark (one shot): a white core, uneven spikes and sparks. |
| `ReferenceMuzzleFlash.lfxproj` | Muzzle flash (one shot): core, cone along +Z and smoke. |
| `ReferenceMagicCircle.lfxproj` | Magic circle: two turning Direct Draw circles, a soft glow on the ground and rising motes. |
| `SparkPortal.lfxproj` | Portal: a ring of sparks that bends as it burns, and another place seen through it. The one exception here: most of its sparks are GPU particles, which read the ring from an Attribute Graph. |
| `ReferenceTrail.lfxproj` | Trail: a glowing head circles and bobs, leaving a 3 m trail with a world-pinned texture, a head glow and sparks. |
| `ReferenceLandingDust.lfxproj` | Landing dust (one shot): a dust ring pushed out along the ground and pebbles that bounce (Collide Plane). |
| `ReferenceSplash.lfxproj` | Water splash (one shot): velocity-stretched droplets that fall and stop on the ground, spray mist and a ripple ring. |
| `ReferenceAura.lfxproj` | Aura: wisps rising around a character and swayed by curl noise, sparks and a turning ring at the feet. |
| `ReferenceBeam.lfxproj` | Beam: a beam of about 10 m between two moving points, with a pulsing width and light that runs along it (a Direct Ribbon with the material Glowing Line, placed by Transform Between Points), a source glow and hit sparks. |
| `ReferenceToonFlame.lfxproj` | Toon flame: flat colours with a hard edge, from a **Masked** Procedural Material whose opacity loses the particle's age. |
| `ReferenceMagicFire.lfxproj` | A campfire beside a magic fire: the campfire follows the camera's exposure, the magic fire looks the same at every exposure ([Exposure compensation](procedural-resources.md#exposure-compensation)). |

For more trails and ribbons, see [Ribbon renderer](ribbon-renderer.md).

## Beyond: what other tools do not have

* [World Fields](fields.md): forces, wind and density shared across effects; a Scene Depth Field lets GPU particles collide with what the camera sees.
* [Topology](particle-topology.md): links between particles (ribbons, shortest paths, travelling waves).
* [Point Attributes](point-sets.md): named values on points of a shape, used for emission.
* [Fluid](fluid.md): grid simulations for smoke, fire and water.
* One effect plays the same in Unreal, Unity and Godot (the real differences are listed in [Engine differences](engine-differences.md)).

## Next steps

* [Make a fountain](first-fountain.md): Spawn, Update and a renderer, one step at a time.
* [CPU particles](cpu-particles.md) and [GPU particles](gpu-particles.md): stages, standard modules and limits.
* [Render Graph](render-graph.md): orientation, colour and size just before drawing.
