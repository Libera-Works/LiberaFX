# Collision without a Field (#167)

Status: CPU Collide Plane / Sphere / Box and GPU Collide Shape are done. CPU scene-depth collision and GPU hit events
are open (below).

## Goal

Bounce particles off a ground, a wall, a ball or a crate without a Field, as every engine's particle tool does
(Niagara Collision, VFX Graph Collide with Plane / Sphere / AABox, Shuriken Collision Planes, Godot
GPUParticlesCollision). Field and scene-depth collision (#111, W7c) stay for shapes that come from the world.

## One formula, two places

* **CPU**: three built-in custom nodes (`Core/Source/Collision/LbCollideNodes.cpp`, Unreal wrapper
  `LbUnrealCollideNodes.cpp`, type ids `5e1d0167-7a1d-4e2b-9c3f-0000000000{01,02,03}`). Inputs Position, Velocity,
  Radius, Bounce, Friction and the shape; outputs Position, Velocity, Hit. Custom node JSON may now declare up to 16
  inputs and 8 outputs, as the custom ABI v2 compiler already allowed (#144).
* **GPU**: `GpuOp.CollideShape` (65), an authoring operation like Spring and Arrive. `GpuCollideLowering` replaces it
  with existing typed math before packets, so the shared interpreter, the shader SDK and the three engines need no
  change. `Value = [shape, inside]`, `ComponentIndex` = output (0 position, 1 velocity, 2 hit); the DSL is
  `collideShape("box inside:velocity", position, velocity, settings, center, size)`.

Both follow the same steps:

1. The contact: an outward normal **n** and the centre's distance **d** from the surface.
   * Plane: n = normalize(Normal) (up when Normal is zero), d = dot(p − Point, n).
   * Sphere: n = normalize(p − C) (up at the centre), d = |p − C| − R; inside: n = −n, d = R − |p − C|.
   * Box (half size h ≥ 0, axis-aligned in the particle's space): outside, n and d come from p minus its clamp to the
     box; with the centre inside, the nearest face (least h − |local| per axis, ties x, then y, then z) gives n and
     d = −distance to it. Inside a box: the nearest face, n pointing in, d = distance to it.
2. Touching when d < radius: Position = p + n (radius − d); Hit = 1.
3. Velocity, only while touching and moving into the surface (v·n < 0): the Scene Depth Collide response,
   tangent × (1 − saturate(friction)) − n (v·n) max(bounce, 0).

Collision is discrete: tested once per step at the moved position. A shape thinner than one step's travel can be
passed through. The samples keep their roofs thicker than a drop's step.

## Radius from the size (#208)

A choice on every Collide node, off by default: `radius = min(Size.x, Size.y) × factor / 2`.

* **Half**: Size is the full width and height. **The smaller side**: a radius is one number for a sprite with two; the
  larger one lets a flat sprite float above the ground at every angle, the smaller one lets it lie there and only dips
  the long side in while it stands upright. A size of 0 or less is a point (the radius is clamped at 0 as before).
* **Which Size**: the one the stage writes in this step, so a growing particle is lifted in the same step and never lags
  behind its picture. The push-out moves the position only; the velocity response is unchanged, so growing gives no speed.
  The Size before the step is read when nothing writes it, when not every particle gets it (CPU: a Stage Output behind a
  condition, or several of them), or when it depends on such a collision itself, which would be a circle.
* **Units (#162)**: Size and positions are both metres in the particle's space. Draw scale belongs to a renderer, of which
  a particle can have several, and the Draw Matrix does not size sprites, so neither is included.
* **No new operation.** CPU: `CpuParticleCompilation.CollideRadius.cs` wires Break Vector2, Min and Multiply to Radius
  (two operations for the stage, one and its constant for each node). GPU: `GpuCollideRadius` rewrites settings before the
  other lowerings (at most the Size read and seven operations, which equal nodes share). SDF Collide and Scene Depth
  Collide take the same rewritten settings. Off, packages keep every byte.
* Stored as `radiusFromSize` and `sizeFactor` on the CPU nodes, as `RadiusFromSize` (the factor) on a GPU node, and as
  `:size 1.5` after the output in the DSL. A wire to Radius is ignored while the choice is on.
* The Constraint's Collide radius stays one number for the whole Constraint.
* Tests: `--collide-shapes` (growing and shrinking sparks, native CPU against the lowered GPU kernel), Converter/Gpu.Tests.

## Samples

`CpuCollideSparks` (Collide Plane, Box and Scene Depth in one chain), `CpuCollideRain` (roof, ground, splashes) and
`GpuCollideDebris` (Collide Shape, hard hits as CPU flashes) draw the shapes that they hit. The checks and measurements
play the graphs from before #368, `Tests/CollideFixtures.cs`, so their counts and times stay comparable.

## Kill, stop, count, spawn

No extra settings: Bounce 0 + Friction 1 stops; Life × (1 − Hit) kills; Hit added to a custom attribute counts;
Compare (Hit > 0.5) → Emit Event feeds [Event Points](event-points.md) (#152), as `CpuCollideRain` does.

## CPU scene depth (#175)

**Collide Scene Depth** (CPU op `0x76`) is the CPU form of the GPU `LiberaGpuSceneDepth` / `LiberaGpuSceneCollide`
steps (`Core/Source/Collision/LbSceneDepthCollide.cpp`, the same projection, neighbour normal, thickness and
response), computed in the particle's space so distances stay in effect units.
A particle also touches when it was in front of the surface one step before (#496): height > -max(Thickness,
-(v·n) dt), with the dt of this step (0 in Spawn). A way shorter than Thickness gives the same bits as before.
Known limit: the surface counts as a flat plane without an end, so in a very long step a particle that passes
beside an object's edge can be caught. On an SDF Field every depth inside counts already, so only a whole shape
thinner than one step can be passed.
Contact and push-out use the height above the plane through the surface point (along its normal), not the
distance along the view ray: pushing to the view-ray point moved a resting particle sideways, off the view axis,
on every step it touched, so at high frame rates sparks slid out of the view (found in Unity batchmode). The
GPU `LiberaGpuSceneCollide` uses the same rule; `--collide-shapes` checks 3000 steps a second against 60.

* The depth belongs to the **EffectWorld**, not to an effect: `EffectWorld::setSceneDepth` / C ABI
  `libera_effect_world_set_scene_depth` take a linear depth image (host units along the view, row 0 at the top,
  0 = nothing drawn, at most 1024 a side) and the camera (row-major; columns Right, Up, Forward, Position in host
  coordinates). Core converts it to canonical metres once; each advance puts a copy relative to the Field origin F
  into the World Field frame, and CPU systems that use op `0x76` bind it with their Field world × Draw Matrix.
  Without an image (or outside an EffectWorld) the node never hits.
* **Orthographic cameras** (#627): a view without perspective is as wide at every depth, so a place in the picture is `x * P00`, not `x *
  P00 / z`, and the ray to the surface runs along the view. The mark is the sign: P00 and P11 are both negative for such a view, in the C
  ABI, in Core's image and in row 3 of the GPU's mapping rows. A projection's own numbers are positive, so nothing got longer, a caller from
  before still says the same, and views with perspective give the same bits. `sceneSpread` (Core) and `LiberaGpuSceneSpread` (shader) are
  the place where the two differ: a factor inside of the products, since a choice between two results gives a view with perspective other
  bits on a graphics card; `liberafx_gpu_particle_record_tests` compares the two sources. P00 is per host unit there, so Core turns it into
  metres with the depth. The linear depth also differs: the kernel's `d * x + y + 1 / (d * z - w)` with (x, y + 1, 0, 1) is the even depth
  of such a camera, which Unreal's `InvDeviceZToWorldZTransform` gives by itself and Unity and Godot work out from their projection.
* `libera_spawnable_host_uses_scene_depth` tells the engine glue whether to read back anything. The engines run the
  scene-depth kernel (`scene-depth@2`, `Flags.z` = sampling step: the centre texel of each step × step block) into a
  small texture of at most 256 a side and read it back asynchronously (Unreal `FRHIGPUTextureReadback` ring,
  Unity `AsyncGPUReadback`, Godot `texture_get_data_async`); the shared world hands the newest image to Core before
  each advance. CPU particles therefore see the depth one or two frames late.
* Tests: ctest `liberafx_scene_depth_collide_tests`, .NET `--collide-shapes` (part 4, through the C ABI), Unreal
  `Libera.Runtime.CpuSceneDepth`, Godot `cpu_scene_depth_smoke` / `cpu_scene_depth_capture_smoke`, Unity
  `LiberaCpuSceneDepthVerification.Run` / `RunCapture`.

## Open

* **GPU hit events.** GPU Event Points are not there yet (#152 §6); a GPU Hit can kill or count, not spawn.
