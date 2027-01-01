---
title: Moving from Godot particles
---

[Home](index.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Render Graph](render-graph.md)

# Moving from Godot particles

> **For:** effect artists and designers who know Godot's GPUParticles3D / CPUParticles3D and ParticleProcessMaterial — find where each familiar feature lives in LIBERA FX, using the Effect Graph only (CPU and GPU particles, Direct Draw, materials, curves, the Render Graph and Scalability).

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
| GPUParticles3D / CPUParticles3D node | **Particle** node in the Effect Graph (**Runs on**: **GPU** or **CPU**) |
| Scene with several particle nodes | One effect (`.lfxproj`) with several particle nodes |
| ParticleProcessMaterial (start values) | **Spawn** stage |
| ParticleProcessMaterial (per-frame) | **Update** stage |
| Amount, Explosiveness | The particle's **Emission** graph and **Capacity** |
| Draw Passes + material | Renderer cards, each with a **Render Graph** |

One layer (one flame layer, say) sets its start values once in Spawn, moves each step in Update and draws through its renderer cards. The modules you know are [standard modules](cpu-particles.md#standard-modules) placed in Spawn or Update (Initialize Particle, Add Velocity, Size / Color over Life, Drag, Noise Force…), set in the Inspector; the rest are a few nodes. Save combinations you reuse as Graph Groups. The same nodes and modules work on both CPU and GPU ([Particles on the GPU](gpu-particles.md#gpu-standard-modules)).

## A different way of thinking {#mindset}

Three habits change when you come to LIBERA FX:

* **Place an effect once and emit with signals.** Instead of instancing a particles scene (one shot) for every hit, keep one effect in the level or on the actor and fire a signal with the hit's position; each firing starts its own Spawnable instance. Creating the effect costs nothing during play, and one effect can hold every variant (every element of a hit, every move of an enemy). See [Emit without new effects](emit-without-new-effects.md).
* **Build by connecting domains.** Points (Point Sets), Fields, the effect's particles, Topology and Draw are separate graphs that pass data through explicit connections; the root page shows how they are wired. A World Field (wind, say) that one effect writes is read by every effect in the world, and shared points by every effect that reads their name.
* **Author once for three engines.** The same `.lfxp` plays in Unreal Engine, Unity and Godot with the same simulation; the engine supplies the scene, the camera and the draw calls ([Engine differences](engine-differences.md)).

## Feature map

### Emission

| Feature | Status | In LIBERA FX |
|---|---|---|
| Amount | ↔ Different way | **Particle capacity** on the particle (fixed; what goes over it is [not born, and counted](limits-and-costs.md#what-is-counted)). |
| Lifetime | ✓ Same idea | **Initialize Particle** standard module in Spawn: random Life, Size (± Size Random), Color, random Rotation and Inverse Mass in one node. See [Standard modules](cpu-particles.md#standard-modules). |
| One Shot / Explosiveness | ✓ Same idea | **Initial Burst** (once at start) or **Burst** fed by a Signal, in the Emission graph. |
| Preprocess | ✓ Same idea | [Effect Warmup](time-and-determinism.md#effect-warmup) on the root, for the whole effect (CPU and GPU particles; not fluids). |
| Speed Scale | ↔ Different way | The game advances the effect with its own time (pause and slow motion follow it); no per-effect speed setting in the graph. |
| Randomness / Seed | ✓ Same idea | **Seed** on the particle; same graph and seed give the same result ([Time and determinism](time-and-determinism.md)). |
| Fixed FPS / Interpolate | ↔ Different way | **Fixed Step** on the effect root: 30, 60 or 120 Hz, off by default ([Fixed step](time-and-determinism.md#fixed-step)). It covers CPU and GPU particles and fluids; particles are drawn interpolated between the last two steps (one step behind; the game can turn it off), fluids at the last step. |
| Visibility AABB | ✓ Same idea | Bounds on the [Draw order](draw-order.md#bounds) card. |
| Local Coords | ↔ Different way | Particles live in effect space. Wire a transform to **Emitter Matrix** and add **Follow Emitter** in Update to move them with the emitter. |
| Emission Shape: Point, Sphere, Box, Ring | ✓ Same idea | **Emit from Shape** (New: Sphere, Box or Circle) and the **Sphere / Box / Torus / Cone Location** standard modules in Spawn. |
| Emission Shape: Points / Directed Points (from mesh) | ✓ Same idea | [Point Sets](point-sets.md): **Point Set Sample** on a Procedural Model, Engine Mesh or Skeletal Mesh (bone groups, sections, weights). |
| Sub Emitter (Constant, At End, At Collision) | ✓ Same idea | Per particle: **Emit Event** in the Update of a CPU or GPU particle marks a particle (on death, on a **Hit**, or on any condition) and [Event Points](point-sets.md#event-points) spawns from those positions. The events of GPU particles reach GPU particles one frame later, and CPU particles 2–3 frames later, where some can be missed ([GPU events](point-sets.md#gpu-event-points)). Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs. |

### Process material

| Feature | Status | In LIBERA FX |
|---|---|---|
| Direction, Spread, Initial Velocity | ✓ Same idea | **Add Velocity** standard module (a cone around Direction, random speed), **Add Velocity from Point** for outward speed; turn with the emitter through **Transform Direction**. See [Standard modules](cpu-particles.md#standard-modules). |
| Angle, Angular Velocity | ✓ Same idea | **Rotation Rate** (degrees per second, ± random) or **Rotation over Life** standard modules for the roll; write **Orientation** (quaternion) for meshes. |
| Orbit Velocity, Radial / Tangential Accel | ↔ Different way | **Vortex Force** (around an axis) or **Radial Velocity** (outward). |
| Linear Accel | ✓ Same idea | Add any acceleration vector into **Integrate Motion**'s Acceleration. |
| Gravity | ✓ Same idea | **Gravity Force** standard module, into **Integrate Motion**. |
| Damping | ✓ Same idea | **Drag** standard module. |
| Velocity Limit | ✓ Same idea | **Limit Velocity** standard module (Max Speed, Dampen). |
| Scale, Scale Curve, Scale over Velocity | ✓ Same idea | **Size over Life** standard module (Start / End Scale and a Scale Curve); **Size by Speed** for speed. |
| Color, Color Ramp, Initial Ramp | ✓ Same idea | **Color over Life** (Start → End Color with Color Keys between, Fade In / Out, Alpha Curve) or **Alpha over Life** standard modules in Update. |
| Hue Variation | ↔ Different way | Random hue: **Random Scalar** into a colour **LerpVector4** in Spawn. |
| Animation (Anim Speed, Offset) | ✓ Same idea | [Sprite Animation](sprite-animation.md) on the sprite renderer (any cell layout, frame times, **Frame blending**). |
| Turbulence | ✓ Same idea | **Noise Force** standard module (flowing curl noise), or **Curl Noise**, **Turbulence**, **Fbm** and **Gradient Noise** in Update (CPU and GPU). |
| Collision + GPUParticlesCollision nodes | ✓ Same idea | **Collide Plane**, **Collide Sphere**, **Collide Box** or **Collide Shape** in Update (CPU and GPU): bounce, friction, inside a sphere or box, and a **Hit** output to kill, count or spawn from hits (Emit Event → [Event Points](point-sets.md#event-points)). See [Collision](cpu-particles.md#collide-with-planes-spheres-and-boxes). With the level itself: **Collide Field** in Update (CPU and GPU) with a Scene Depth Field or SDF Field, or **Collide Scene Depth** on the CPU (no Field; only what is on screen, with a depth one or two frames old), see [Collide with what the camera sees](cpu-particles.md#collide-with-the-scene-depth). |
| GPUParticlesAttractor (sphere, box) | ✓ Same idea | **Point Attraction Force** standard module (Strength, Radius falloff), or **Spring / Arrive** ([Goals](particle-goals.md)), on CPU and GPU. |
| GPUParticlesAttractor (vector field) | ✗ Missing | Not in the Effect Graph alone; a Flow Map or other [World Field](fields.md) drives particles (see Beyond). |
| Custom process shader / custom data | ✓ Same idea | **Particle Custom Attribute** / **Set Particle Custom Attribute**, by name on CPU and GPU; read in the Render Graph with **Render Particle Custom**. |

### Rendering

Decals, soft particles, distortion, fluids and GPU particles also depend on the renderer of your project: see [What each renderer can draw](engine-differences.md#renderers).

| Feature | Status | In LIBERA FX |
|---|---|---|
| Draw Pass meshes (quad, mesh) | ✓ Same idea | **Model Renderer** card (Engine Model or Procedural Model; CPU and GPU). |
| Particle billboard mode | ✓ Same idea | **Sprite Renderer** card, with its [Render Graph](render-graph.md) (CPU and GPU). |
| Align Y to Velocity | ✓ Same idea | Render Graph, [Which way it faces](render-graph.md#which-way-it-faces): the **Facing** node with the mode Camera, Velocity, Target or Axis. |
| Trails (ribbon / tube) | ✓ Same idea | **Ribbon Renderer** along a particle Trail (CPU and GPU), or a **Direct Ribbon Renderer** drawing a Ribbon Point History. Trails can keep a fixed length (**Length (distance)** / **Maximum length**), pin the texture to the world (UV mode **Tile (World)**) and thin or fade along their length (Render Graph **Normalized Age**). See [Ribbon renderer](ribbon-renderer.md). Not yet: a tube shape of the ribbon itself. For a tube along a fixed curve, use a **Procedural Model** that starts with a [Sweep](procedural-resources.md#sweep-along-a-spline) (#192). |
| Draw Order (View Depth, Lifetime) | ✓ Same idea | **Sort particles** on the **Sprite Renderer** or **Model Renderer** (CPU and GPU): view depth, distance, oldest or youngest first ([Draw smoke back to front](cpu-particles.md#sort-particles)). An exact or a faster approximate [Sort method](cpu-particles.md#sort-method). Order between renderers and effects: [Draw order](draw-order.md). |
| Proximity Fade / Distance Fade | ✓ Same idea | **Depth Fade** (soft particle) and **Camera Fade** in a [Procedural Material](procedural-resources.md#soft-particles), multiplied into alpha; an Engine Material can do it too. With no Material connected, the sprite renderer's **Soft distance** and **Camera fade** settings do the same. |
| Decal node | ✓ Same idea | **Direct Decal Renderer** in a Direct Draw, or **Decal Renderer** for one decal per particle (CPU and GPU); see [Decal renderer](decal-renderer.md). |
| Lights in particles | ✓ Same idea | **Light Renderer** beside the particle's other renderer cards (CPU and GPU), or **Direct Light Renderer** in a Direct Draw; without shadows. See [Light renderer](light-renderer.md). |
| Materials | ✓ Same idea | **Engine Material** or **Procedural Material** on the renderer's Material pin; colour reaches it as per-instance data. |
| Screen-reading (distortion) shaders | ✓ Same idea | **Target** cards: draw into a Render Texture slot such as **Distortion** ([Render Target](render-targets.md)). |

## Not there yet

What the Effect Graph alone cannot do yet, with the issue that tracks it. The right-hand column of the tables shows the closest way today.

* Attractors from a vector field: not in the Effect Graph alone; a Flow Map or other [World Field](fields.md) drives particles (see Beyond).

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
| `SparkPortal.lfxproj` | Portal: a ring of sparks that bends as it burns, and another place seen through it. The one exception here: most of its sparks run on the GPU. Their cards are the same as the CPU ones and get the shape of the ring through the same four wires. |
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
* [Particles](cpu-particles.md) and [Particles on the GPU](gpu-particles.md): stages, standard modules and limits.
* [Render Graph](render-graph.md): orientation, colour and size just before drawing.
