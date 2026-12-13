# Collision without a Field (#167)

Status: CPU Collide Plane / Sphere / Box and GPU Collide Shape are done. CPU scene-depth collision and GPU hit events
are open (below).

## Goal

Bounce particles off a ground, a wall, a ball or a crate without a Field, as every engine's particle tool does
(Niagara Collision, VFX Graph Collide with Plane / Sphere / AABox, Shuriken Collision Planes, Godot
GPUParticlesCollision). Field and scene-depth collision (#111, W7c) stay for shapes that come from the world.

## One formula, two places

* **CPU**: three built-in custom nodes (`Runtime/Core/Collision/LbCollideNodes.cpp`, Unreal wrapper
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

## Kill, stop, count, spawn

No extra settings: Bounce 0 + Friction 1 stops; Life × (1 − Hit) kills; Hit added to a custom attribute counts;
Compare (Hit > 0.5) → Emit Event feeds [Event Points](event-points.md) (#152), as `CpuCollideRain` does.

## Open

* **CPU scene depth.** The CPU simulation cannot read the engine's depth buffer. Decision: the engine hands the CPU
  a small depth readback (the Scene Depth Field's mapping rows plus a downsampled linear depth, one frame late)
  through the same Field table the GPU uses; Core then runs the GPU's `LiberaGpuSceneCollide` steps on it. Until
  then, CPU particles use planes, spheres and boxes, or a GPU particle for scene collision.
* **GPU hit events.** GPU Event Points are not there yet (#152 §6); a GPU Hit can kill or count, not spawn.
