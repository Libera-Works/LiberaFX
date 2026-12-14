---
title: Moving from Godot particles
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Render Graph](render-graph.md)

# Moving from Godot particles

> **For:** effect artists and designers who know Godot's GPUParticles3D / CPUParticles3D and ParticleProcessMaterial — find where each familiar feature lives in LIBERA FX, using the Effect Graph only (CPU and GPU particles, Direct Draw, materials, curves, the Render Graph and Scalability).

Marks in the tables: **✓ Same idea** (a feature that works the same way), **↔ Different way** (built from nodes, or a different concept), **✗ Missing** (not possible with the Effect Graph alone yet; the number is the tracking issue).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## The same ideas, different names

| You know | LIBERA FX |
|---|---|
| GPUParticles3D / CPUParticles3D node | **GPU Particle** / **CPU Particle** node in the Effect Graph |
| Scene with several particle nodes | One effect (`.lfxproj`) with several particle nodes |
| ParticleProcessMaterial (start values) | **Spawn** stage |
| ParticleProcessMaterial (per-frame) | **Update** stage |
| Amount, Explosiveness | The particle's **Emission** graph and **Capacity** |
| Draw Passes + material | Renderer cards, each with a **Render Graph** |

One layer (one flame layer, say) sets its start values once in Spawn, moves each step in Update and draws through its renderer cards. The modules you know are [standard modules](cpu-particles.md#standard-modules) placed in Spawn or Update (Initialize Particle, Add Velocity, Size / Color over Life, Drag, Noise Force…), set in the Inspector; the rest are a few nodes. Save combinations you reuse as Graph Groups. GPU particles have the same modules as kernel texts ([GPU standard modules](gpu-particles.md#gpu-standard-modules)).

## Feature map

### Emission

| Feature | Status | In LIBERA FX |
|---|---|---|
| Amount | ↔ Different way | **Capacity** on the particle (fixed; going over stops the effect with an error). |
| Lifetime | ✓ Same idea | **Initialize Particle** standard module in Spawn: random Life, Size (± Size Random), Color, random Rotation and Inverse Mass in one node. See [Standard modules](cpu-particles.md#standard-modules). |
| One Shot / Explosiveness | ✓ Same idea | **Initial Burst** (once at start) or **Burst** fed by a Signal, in the Emission graph. |
| Preprocess | ✓ Same idea | **Warmup time (s)** on the CPU Particle, **Effect Warmup** on the root. |
| Speed Scale | ↔ Different way | The game advances the effect with its own time (pause and slow motion follow it); no per-effect speed setting in the graph. |
| Randomness / Seed | ✓ Same idea | **Seed** on the particle; same graph and seed give the same result ([Time and determinism](time-and-determinism.md)). |
| Fixed FPS / Interpolate | ↔ Different way | **Fixed Step** on the effect root: 30, 60 or 120 Hz, off by default ([Fixed step](time-and-determinism.md#fixed-step)). It covers the CPU simulation; GPU particles and fluids still step per frame, and drawing shows the last step (no interpolation). |
| Visibility AABB | ✓ Same idea | Bounds on the [Draw order](draw-order.md#bounds) card. |
| Local Coords | ↔ Different way | Particles live in effect space. Wire a transform to **Emitter Matrix** and add **Follow Emitter** in Update to move them with the emitter. |
| Emission Shape: Point, Sphere, Box, Ring | ✓ Same idea | **Emitter Box / Sphere / Circle** nodes and the **Sphere / Box / Torus / Cone Location** standard modules in Spawn. |
| Emission Shape: Points / Directed Points (from mesh) | ✓ Same idea | [Point Sets](point-sets.md): **Point Set Sample** on a Procedural Model, Engine Mesh or Skeletal Mesh (bone groups, sections, weights). |
| Sub Emitter (Constant, At End, At Collision) | ✓ Same idea | Per particle: in CPU particles, **Emit Event** in an Update marks a particle (on death, on a **Hit**, or on any condition) and [Event Points](point-sets.md#event-points) spawns from those positions; GPU particles have no events yet. Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs. |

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
| Color, Color Ramp, Initial Ramp | ✓ Same idea | **Color over Life** (Start → End Color, Fade In / Out, Alpha Curve) or **Alpha over Life** standard modules in Update. |
| Hue Variation | ↔ Different way | Random hue: **Random Float** into a colour **LerpVector4** in Spawn. |
| Animation (Anim Speed, Offset) | ✓ Same idea | [Sprite Animation](sprite-animation.md) on the sprite renderer (any cell layout, frame times, **Frame blending**). |
| Turbulence | ✓ Same idea | CPU particles: the **Noise Force** standard module (flowing curl noise), or the **Curl Noise**, **Turbulence**, **Fbm** and **Gradient Noise** nodes in Update. GPU particles: `curlnoise`, `turbulence`, `fbm` in the program, with the same values. |
| Collision + GPUParticlesCollision nodes | ✓ Same idea | **Collide Plane**, **Collide Sphere** and **Collide Box** in a CPU Update (no Field), **Collide Shape** in a GPU Update: bounce, friction, inside a sphere or box, and a **Hit** output to kill, count or spawn from hits (Emit Event → [Event Points](point-sets.md#event-points)). See [Collision](cpu-particles.md#collide-with-planes-spheres-and-boxes). |
| GPUParticlesAttractor (sphere, box) | ✓ Same idea | CPU: **Point Attraction Force** standard module (Strength, Radius falloff). GPU: the same module as [kernel text](gpu-particles.md#gpu-standard-modules), or **Spring / Arrive** ([Particle Goals](particle-goals.md)). |
| GPUParticlesAttractor (vector field) | ✗ Missing | Not in the Effect Graph alone; a Flow Map or other [World Field](fields.md) drives particles (see Beyond). |
| Custom process shader / custom data | ✓ Same idea | **Particle Custom Attribute** / **Set Particle Custom Attribute** (64 CPU slots; named GPU attributes); read in the Render Graph with **Render Particle Custom**. |

### Rendering

| Feature | Status | In LIBERA FX |
|---|---|---|
| Draw Pass meshes (quad, mesh) | ✓ Same idea | **CPU / GPU Model Renderer** card (Engine Model or Procedural Model). |
| Particle billboard mode | ✓ Same idea | **CPU / GPU Sprite Renderer** card, with its [Render Graph](render-graph.md). |
| Align Y to Velocity | ✓ Same idea | Render Graph orientation presets: **Camera Billboard**, **Particle Facing (velocity)**, **Target LookAt**; the **Facing** node for a fixed axis. |
| Trails (ribbon / tube) | ✓ Same idea | **CPU/GPU Ribbon Renderer** along a particle Trail, or a **Direct Ribbon Renderer** drawing a Ribbon Point History. Trails can keep a fixed length (**Length (distance)** / **Maximum length**), pin the texture to the world (UV mode **Tile (World)**) and thin or fade along their length (Render Graph **Normalized Age**). See [Ribbon renderer](ribbon-renderer.md). Not yet: a tube shape (follow-up in #149). |
| Draw Order (View Depth, Lifetime) | ✓ Same idea | **Sort particles** on the CPU Sprite / Model Renderer: view depth, distance, oldest or youngest first ([Draw smoke back to front](cpu-particles.md#sort-particles)). GPU renderers: not yet. Order between renderers and effects: [Draw order](draw-order.md). |
| Proximity Fade / Distance Fade | ✓ Same idea | **Depth Fade** (soft particle) and **Camera Fade** in a [Procedural Material](procedural-resources.md#soft-particles), multiplied into alpha; an Engine Material can do it too. The built-in sprite material has no fade setting yet (#169). |
| Decal node | ✓ Same idea | **Direct Decal Renderer** in a Direct Draw, or **CPU Decal Renderer** for one decal per particle; see [Decal renderer](decal-renderer.md). |
| Lights in particles | ✗ Missing | No light renderer yet (#150). |
| Materials | ✓ Same idea | **Engine Material** or **Procedural Material** on the renderer's Material pin; colour reaches it as per-instance data. |
| Screen-reading (distortion) shaders | ✓ Same idea | **Target** cards: draw into a Render Texture slot such as **Distortion** ([Render targets](render-targets.md)). |

## Not there yet

What the Effect Graph alone cannot do yet, with the issue that tracks it. The right-hand column of the tables shows the closest way today.

* CPU particles cannot collide with the scene depth yet (#167). Planes, spheres and boxes need no Field; GPU particles collide with the scene depth through a Scene Depth Field.
* Fixed Step does not cover GPU particles and fluids yet, and drawing is not interpolated between steps (#147).
* No light renderer yet (#150).
* The built-in sprite material has no soft-particle or camera fade setting yet (#169); use **Depth Fade** / **Camera Fade** in a [Procedural Material](procedural-resources.md#soft-particles).
* GPU Sprite / Model renderers do not sort their particles yet (#168); CPU renderers do ([Draw smoke back to front](cpu-particles.md#sort-particles)).
* Per particle: in CPU particles, **Emit Event** in an Update marks a particle (on death, on a **Hit**, or on any condition) and [Event Points](point-sets.md#event-points) spawns from those positions; GPU particles have no events yet. Per effect part: a [Spawnable Group](groups.md) spawned on **Destroy (natural)** with captured inputs.
* Not in the Effect Graph alone; a Flow Map or other [World Field](fields.md) drives particles (see Beyond).

## Open the reference effects

Bundled samples build the classic effects with the Effect Graph only. Open them from `Assets/Samples` with **File → Open** and compare their Spawn, Update and renderer cards with what you know. None of them uses a Field, Topology or Attribute graph.

| Sample | What it shows |
|---|---|
| `ReferenceFire.lfxproj` | Fire: flames, embers and smoke above them (looping). |
| `ReferenceSmoke.lfxproj` | Smoke: alpha-blended puffs that grow as they rise. |
| `ReferenceSparks.lfxproj` | Sparks: velocity-aligned streaks under gravity. |
| `ReferenceExplosion.lfxproj` | Explosion (one shot): flash, fireball, debris sparks, smoke, a shock ring and a scorch mark decal. |
| `ReferenceHitImpact.lfxproj` | Hit impact (one shot): flash, sparks and a ring. |
| `ReferenceMuzzleFlash.lfxproj` | Muzzle flash (one shot): core, cone along +Z and smoke. |
| `ReferenceMagicCircle.lfxproj` | Magic circle: two turning Direct Draw circles, a glow decal on the ground and rising motes. |
| `ReferenceRainSnow.lfxproj` | Rain and snow: a box of rain streaks and drifting snow. |
| `ReferencePortal.lfxproj` | Portal: an upright turning rim and swirl, with motes pulled into the centre. |
| `ReferenceTrail.lfxproj` | Trail: a glowing head circles and bobs, leaving a 3 m trail with a world-pinned texture, a head glow and sparks. |
| `ReferenceLandingDust.lfxproj` | Landing dust (one shot): a dust ring pushed out along the ground and pebbles that bounce (Collide Plane). |
| `ReferenceSplash.lfxproj` | Water splash (one shot): velocity-stretched droplets that fall and stop on the ground, spray mist and a ripple ring. |
| `ReferenceAura.lfxproj` | Aura: wisps rising around a character and swayed by curl noise, sparks and a turning ring at the feet. |
| `ReferenceBeam.lfxproj` | Beam: a 10 m beam along +Z with a pulsing core and glow (Direct Draw of a procedural Cylinder placed by Transform Between Points), a source glow and hit sparks. |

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
