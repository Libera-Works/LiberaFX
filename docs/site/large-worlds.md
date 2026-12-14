---
title: Large worlds and long play
---

[Documentation home](index.md) · [SDK and runtime reference](engine-integration.md)

# Large worlds and long play

An effect computes the same result a million metres from the world origin as at
the origin, and the same result after a day of play as in its first second. This
page explains how, and what game code and custom engines need to know.

## The effect origin {#the-effect-origin}

Values inside an effect are single-precision floats (about 7 significant
digits). A world position like 1,000,000.25 m does not fit in that, so every
effect keeps its positions **relative to its own origin O**, a
double-precision point in the world:

* **O is the owner's position when the effect starts**: the translation of the
  first Owner Matrix the engine sends, rounded to single precision. An effect
  that reads no Owner Matrix starts with O at the world origin. The game can
  choose another O before the start (see below).
* **O never moves** while the effect plays. When the owner moves, the effect
  sees the owner's movement relative to O, which stays small and exact.
* Spawned instances (Spawnable Groups) share their effect's O.
* A pooled effect taken out of the pool again gets a new O.

Inside the effect, the Owner Matrix, the Emitter and Draw Matrices, particle
positions, Fields and the camera are all relative to O. Because the owner's path
relative to O is the same wherever the owner is, **an effect at a far position
gives the same particles, bit for bit, as the same effect at the world origin**.

**An unconnected placement matrix is always the world origin**, wherever O is:
an unconnected Draw Matrix of a Fluid 2D, Fluid 3D, Direct Draw or list/history Direct Ribbon Renderer,
a particle system whose Emitter and Draw Matrices are both unconnected, and an
unconnected Spawn Input (Matrix) pin. Inside the effect this world identity is the
translation by −O, exact in single precision, so the engine adding O back lands
on the world origin bit for bit. When a particle system has one of its two
matrices wired, the other one maps between the system's own spaces and stays
the identity there: Owner Matrix → Emitter Matrix with the Draw Matrix unconnected
draws the particles where they were emitted. A Ribbon renderer of a topology draws
points its producer already placed, so its own unconnected Draw Matrix stays the
identity on top of the producer's placement. Wire **Owner Matrix** to follow the
owner, as in [Place the effect in the world](authoring.md#world-placement).

## World Position properties {#world-position-properties}

A Game I/O **Input Property** or **Output Property** whose **Type** is
**World Position** carries a point in world coordinates (three values, like
Vector3). The game writes and reads absolute world positions; inside the effect
the value is relative to O, so its **Value** pin is a Vector3 near the effect.
Use it for targets, impact points and anything the game measures in the world.
A plain **Vector3** passes through unchanged: use it for offsets, directions and
colours.

## Fields between effects

World Fields have their own origin F: by default the first effect's O, or a
position the game sets. Each effect exchanges Field data with the offset O − F,
computed in double precision. Two effects a few metres apart see each other the
same way at the world origin and a million metres away. Field shapes, queries
and physics events from the game use world coordinates as before.

## Units and axes {#units}

Everything the game sends or reads here is in the engine's own units and axes:
centimetres and Z up in Unreal, metres in Unity and Godot. The effect works in
metres, Y up; the runtime converts at the border, so the same effect is the
same size in every engine. See [Engine differences](engine-differences.md#units)
for what is converted and the sprite size rule.

The owner's scale is a scale, not a unit conversion: an actor scaled ×2 makes
the effect twice as big in every engine. Distances the effect measures (Field
reach, camera-distance fades, LOD distances, teleport and camera-cut
thresholds) stay in metres, whatever the engine's units.

All effects that share a world use **one coordinate basis**: World Fields,
queries and physics events are exchanged in it. Give every effect in a world
the same axes and units per metre. If two differ, the engine warns once and the
world uses the first effect's basis.

## Long play {#long-play}

Time is kept exactly. The runtime counts time in ticks of 1/705,600,000 s (every
common frame rate, 24 to 240 Hz and 44.1/48 kHz audio, divides it), and turns it
into seconds only where a node reads it:

* A **Delay**, a Signal timeline key or a **Life Time** whose length is a
  frame multiple (for example 2/60 s) ends exactly on that frame, after any
  length of play.
* Phase time, age and "time since" values are differences taken in ticks, so
  they stay exact after hours or days.
* A node that outputs the absolute effect time gives a float. A day in, a float
  can no longer tell apart moments 1 ms apart (it steps by about 8 ms). Use
  phase time, age or a Delay for anything that must stay precise.

## For game code

* Nothing to do for engine components: Unreal, Unity and Godot send the owner
  before the effect starts and place the effect at O (Unreal camera-relative in
  double; see [Engine differences](engine-differences.md) for Unity and Godot).
* O is fixed at the first update and never changes; a far effect that reads no
  Owner Matrix keeps O at the world origin and computes in world coordinates.
  Wire Owner Matrix for effects that play far from the origin.
* To choose O yourself (for example a fixed point of a level section), call
  the component **before** it plays: Unreal `SetEffectOrigin(WorldPosition)`
  (Blueprint callable), Unity `SetEffectOrigin(Vector3)`, Godot
  `set_effect_origin(Vector3)`. It applies to effects that read Owner Matrix,
  stays for later plays and is removed with `ClearEffectOrigin` /
  `clear_effect_origin`.
* Send **World Position** properties as absolute world coordinates.

## For custom engines

The C ABI exposes the origin:

| Function | Use |
| --- | --- |
| `libera_spawnable_host_set_owner_matrix(host, m[12])` | The owner's world transform, a 3x4 row-major matrix (translation at 3, 7, 11) in host coordinates and double precision. The first call before the start fixes O. |
| `libera_spawnable_host_set_origin(host, position[3])` | Fixes O explicitly (host coordinates) before the start; `LIBERA_BUSY` once O is fixed, `LIBERA_NOT_READY` for an effect that reads no Owner Matrix (its O stays at the world origin). |
| `libera_spawnable_host_get_origin(host, effect[3], host[3], &fixed)` | O in effect coordinates and in host coordinates. |
| `libera_effect_world_set_field_origin` / `libera_effect_world_get_field_origin` | The World Field origin F, host coordinates. |

Everything an effect outputs in effect space (particle snapshots, draw
descriptions, Draw and Emitter Matrices, ribbons, metaballs, fluid domains, GPU
particle uniforms) is relative to O. Place it with *EffectToHost × Translate(O)*,
and build camera-relative transforms in double: `(O − camera) + relative`, then
round to float once. Pass O to `renderViewFromHost` and
`convertRenderOutputsToHost` (their `effectOrigin` argument) so a camera and
rendered positions cross the origin in double. Engine meshes, splines and
external points for Point Sets are given in the owner's or the mesh's local
space and need no origin.

## Next steps

* [Time and determinism](time-and-determinism.md): what repeats bit for bit.
* [Game I/O](game-io.md): Input and Output Properties.
* [SDK and runtime reference](engine-integration.md): coordinates and units.
