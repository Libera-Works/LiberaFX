---
title: Render Graph
---

[Home](index.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Topology](particle-topology.md)

# Render Graph

> **Audience:** Effect Artists & Designers — customize how each particle or item is placed, oriented, and colored at render time.

Turn, stretch, resize or tint each particle as it is drawn: smoke that always faces the camera, sparks that get longer when they are fast, arrows that point where they fly. The motion stays the same; only the picture changes.

Every Sprite, Model and Metaball renderer has a **Render Graph** for this. It sees each particle and the camera that looks at it, so in split screen each player gets the right view. For the usual directions there is a mode of a node or a ready group: see [Which way it faces](#which-way-it-faces).

A Render Graph reads the values of a particle but never changes them. A renderer cannot do without one, so change its graph instead of deleting it.

## Opening and editing

* **Particle card (CPU or GPU)**: in the particle's Flow, choose **Edit Graph** on a **Sprite Renderer**, **Model Renderer** or **Metaball Renderer** card.

The Render Graph opens in the normal node editor, with breadcrumbs and
copy/paste. A new renderer starts with a default graph:

* Sprite: a camera-facing billboard that rolls by the particle's Rotation,
  `Facing (Camera) → Roll Axes (Angle = Render Particle Rotation) → Render Output (Right, Up)`,
  with Position, Size and Color wired from **Render Particle**.
* Model (CPU and GPU): the model's axes are the **Draw Matrix** times the particle's
  Orientation (`Render Context Draw Matrix + Render Particle Orientation → Orient Axes → Render Output (X/Y/Z Axis)`).
  A particle that never sets Orientation keeps the Draw Matrix axes.
* Metaball: Position and Color wired from **Render Particle**, with Radius
  (`0.25`) and Weight (`1.0`) defaulting to constants.

The graph is saved with the project and compiled into the package.

**Ribbon renderers** (the Ribbon card of a **Direct Draw** and the **Ribbon Renderer** inside a **Particle** card) have a Render Graph too; see [Ribbon contract](#ribbon-contract-direct-draw). Their strip settings stay in the Inspector (see [Topology](particle-topology.md)).

## Context nodes

![Render Graph pipeline: Simulation feeds Render Graph (Render Particle, Render View, Render Context) into Sprite, Model, Metaball, or Direct Ribbon contracts](images/diagrams/render-graph-pipeline.png)

These nodes are available only inside a Render Graph.

| Node | Outputs | Notes |
|---|---|---|
| **Render View** | View Matrix, Projection | The camera being drawn for, in world effect space. Columns are Right, Up, Forward and Position; use **Matrix Axes** to split them. Projection is (0 perspective / 1 orthographic, vertical field of view in radians or orthographic height in metres, aspect, near in metres). |
| **Render Particle** | Position, Local Position, Velocity, Color, Size, Age, Life, Normalized Age, ID, Seed, Rotation, Orientation, Tangent | Read-only. Position and Velocity are in world effect space; Size includes the renderer's draw scale. Seed is a stable 0–1 value derived from the particle. Rotation is the particle's roll in radians and Orientation its quaternion (x, y, z, w) in simulation space; a particle that never sets them reads 0 and the identity. **Tangent** (advanced pin, ribbon Render Graphs only) is the ribbon point's unit direction along its strip, in world effect space; reading it in another renderer's graph is a compile error. |
| **Render Particle Custom** | Value | One custom attribute of the particle. Choose it by its name (**Attribute**); the pin has its type, and a Bool is 1 or 0. |
| **Render Context** | Draw Matrix | The renderer's draw transform from simulation space to world effect space. |
| **Render Output** | — | Created with the renderer; exactly one per graph. Its pins come from the renderer's contract. Unconnected pins use the stated default. On a Sprite or Model Renderer, **Material parameters** adds pins for [values the engine material reads](material-parameters.md). |

All other value nodes (math, vectors, matrices, noise, curves, Graph Groups)
can be used on CPU. Nodes with Signals, Game I/O, lifecycle nodes, particle
stages and simulation containers are rejected: drawing never changes
simulation state.

The standard module **Camera Offset** moves the drawn Position toward the
camera by **Offset** metres (a glow in front of a mesh, sprites that do not cut
into walls); wire Render Particle Position in and its Position to Render Output.

## Sprite contract

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| Right | Vector3 | Direction | (1, 0, 0) |
| Up | Vector3 | Direction | (0, 1, 0) |
| Size | Vector2 | Length | Particle Size |
| Color | Color | — | Particle Color |

Spaces tell the engine how to convert each value to its own coordinates and
units: positions are transformed, directions only rotated, lengths scaled.

## Facing and orientation nodes

These nodes build Right / Up or model axes from the drawing view and the
particle. They compile to plain vector math, so they work the same on CPU and GPU.

| Node | Inputs | Outputs | Notes |
|---|---|---|---|
| **Facing** | Position, Velocity, Axis, Target | Right, Up | **Camera** faces the view (its Right and Up). **Velocity** and **Axis** keep Up along the particle's Velocity or a fixed Axis and turn Right toward the viewer, so the sprite stretches along that direction; a zero direction or one that points at the viewer falls back to Camera. **Target** faces a point as if a camera stood there looking at the particle (world Y is up); a target straight above or below the particle, or at it, falls back to Camera. Unconnected Position and Velocity read the particle. |
| **Roll Axes** | Right, Up, Angle | Right, Up | Rolls Right and Up by Angle (radians); Right turns toward Up. |
| **Orient Axes** | Matrix, Orientation | X Axis, Y Axis, Z Axis | Matrix × Orientation: the quaternion turns the unit axes, then the Matrix (for example the Draw Matrix) carries them into the world with its scale. Unconnected Matrix is the identity. |
| **Ribbon Facing** | Position, Tangent, Target, Axis, Twist | Normal, Width Direction | Ribbon Render Graphs only (CPU ribbons). Keeps the strip's Tangent and turns the ribbon's face toward the **Camera** (the drawing view's position; -Forward under an orthographic view), a **Target position**, or a **Fixed axis**: the direction is projected onto the plane perpendicular to the Tangent and becomes the Normal. **Twist** (radians) then turns the Normal around the Tangent. Width Direction is Tangent × Normal. Unconnected Position and Tangent read the ribbon point. See [Ribbon orientation](#ribbon-orientation). |

Particles set Rotation and Orientation in their stages (CPU particle attribute
pins; on GPU, Rotation is built in and Orientation is a Float4 attribute named
`Orientation` that the particle declares).

## Which way it faces

The Render Graph alone decides which way a particle faces. Open it with
**Edit Graph** on the renderer. What you wire to these pins of Render Output
always counts: no setting elsewhere changes it.

| Renderer | Pins | In a new graph |
|---|---|---|
| Sprite | **Right**, **Up** | `Facing (Camera) → Roll Axes (Rotation)`: it faces the camera |
| Model | **X / Y / Z Axis** | `Draw Matrix + Orientation → Orient Axes` |
| Ribbon | **Normal** | Not wired: the ribbon's own **Camera facing** or **Fixed up** |

For another way, change the mode of the node, or place a group from the node
list (**Orientation**):

| You want | Use |
|---|---|
| A sprite along its velocity | **Facing**, mode Velocity |
| A sprite that faces a point | **Facing**, mode Target |
| A sprite that stays upright | **Facing**, mode Axis |
| A sprite flat on the ground: rings, magic circles | The group **Flat on Ground** |
| Streaks that get longer with the speed: sparks, rain | The group **Stretch by Speed** |
| A model that looks at a point | The group **Model Look At** |
| A ribbon that faces the camera or a point, or lies on the ground | **Ribbon Facing** to **Normal**, mode Camera, Target position or Fixed axis |

To use a group, place it and wire its outputs to the pins of Render Output with
the same names. Placing it changes no wire and removes no node. Size, Position
and Rotation take the particle's own values until you wire them. So your own
nodes can stand before the group and behind it.

**Stretch by Speed** has two settings:

- **Length per m/s**: how much longer the sprite gets for each m/s, as a part of
  its own length. With 0.05, a spark at 20 m/s is twice as long. For slow
  particles use more, for example 1.
- **Front End**: 0 puts the middle of the sprite at the particle, 1 its front
  end. With 1 the streak lies behind the particle, so a spark does not reach into
  what it hits. Wire **Position** too.

Your own orientations work the same way: put the nodes into a Graph Group, save
it, and it stands in the node list beside these. The list offers a group only
where the nodes inside work. A group with **Ribbon Facing** or **Tangent** is
offered only in a ribbon's Render Graph.

Target positions are in world effect space: they do not move with the owner.

MCP: `libera_render_graph_orientation` lists what drives these pins. To change
it, place and wire nodes as above, with `libera_graph_insert_module` for a group.

## Render view

Each effect and each Spawnable Group names the **render view** it draws into
(Inspector: **Render View**, default `Game`). The effect simulates once and
draws its scope only into the cameras that draw that view:

- A camera without view tags draws `Game` only.
- A tagged camera draws exactly the views it names (add `Game` to the list to
  keep the game effects too). Tag a camera with the **Libera Render Views**
  component (Unreal, on the camera or Scene Capture actor), the
  `LiberaFxRenderViews` component (Unity), or the group `libera_view_<Name>`
  (Godot). A camera mapped with `SetCameraView` draws that view too.
- The Render View node, camera facing, Camera Wrap and Camera bounds of the
  scope use the camera that draws its view.
- A view that no camera draws is drawn nowhere, and the engine logs it.

In VR both eyes face the centre between the eyes, so the two eyes see the same
sprite. Unreal can face each eye for GPU particles with
`Libera.RenderViews.StereoFacing 1`. See
[Engine differences](engine-differences.md) for the Godot layer rules.

### Show an effect to chosen cameras {#chosen-cameras}

Ink on one half of a split screen, or rain in one camera only: the game decides it for each play, and the effect file stays as it is.

1. Give the camera a view name, for example `Left`, in one of the ways above.
2. Before **Play**, set **Render View** of the effect to `Left`: `RenderView` on the Libera Effect component (Unreal) and on `LiberaFxEffect`
   (Unity), `render_view` on the `LiberaFxEffect` node (Godot). You can also set it in the editor of the engine.

Everything that the author drew into `Game` now draws into `Left`. What the author put into another view stays there. The effect simulates once, and
its Render View node, its facing, Camera Wrap and Camera bounds follow the chosen camera, so rain falls around that camera only.

- **Empty:** the effect draws as its author made it.
- **All cameras but one:** give a name, for example `Others`, to all the other cameras, and set the effect to `Others`.
- **A tagged camera** needs `Game` in its list too, or it does not show the other effects.
- **During a play** the view does not change. The next Play takes the new one.
- **Decals and lights of the engine** belong to the scene. In Unity and Unreal every camera shows them.
  See [Engine differences](engine-differences.md).

## Camera Wrap (rain, snow, dust)

**Camera Wrap** draws particles inside a box that travels with the camera.
Each position is wrapped by **Box size** around the camera position plus
**Box centre**: a particle that leaves one face comes back at the opposite
face, so a small simulated box looks endless while the drops keep their
place in the world. Only the drawn position changes; simulation, collision
and World Fields still see the simulated one. The box follows the camera's
position, never its rotation, so turning the camera does not swirl the rain.

Wire Render Particle's Position into it and its Position into Render
Output's Position (and into Facing's Position when it faces by velocity).
**Edge Fade** is 1 inside the box and falls to 0 over **Edge fade** metres at
the faces; multiply your alpha by it. Set the renderer's bounds to
**Camera** (or Auto on CPU); Fixed fails to compile. The `CameraRainVolume`
sample shows the whole set-up.

This is one of several independent options for weather near the player; the
others (Camera Anchor, Owner Discontinuity) are in
[Game I/O](game-io.md#owner-discontinuity-cuts-switches-teleports). Mix them
as the shot needs; the samples' choices are starting points.

## Model contract

Used by **Model Renderer** (CPU or GPU) and **Direct Model Renderer**.

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| X Axis | Vector3 | Direction | (1, 0, 0) |
| Y Axis | Vector3 | Direction | (0, 1, 0) |
| Z Axis | Vector3 | Direction | (0, 0, 1) |
| Scale | Vector3 | — | (1, 1, 1) |
| Color | Color | — | Particle Color |

While the renderer's Model is a [Vertex Animation](vertex-animation.md), a **Model Renderer** (CPU or GPU) also has **Animation** (Float):
the place in the animation, 0 to 1. Not wired, the animation plays by itself.

The axes turn the model; Scale multiplies it. Color reaches the model's
material as per-instance color (materials that do not read it ignore it; see
[SDK & runtime reference](engine-integration.md) for engine shader helpers).

## Metaball contract

Used by **Metaball Renderer** (CPU or GPU) and **Direct Metaball Renderer**.

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| Radius | Float | Length | 0.25 |
| Weight | Float | — | 1.0 |
| Color | Color | — | Particle Color |

Active particles (`Radius > 0`, `Weight > 0`) are surfaced as a fused Marching Cubes
triangle mesh. Colors from contributing particles blend smoothly onto the surface
as vertex colors. A color above 1 glows, and an alpha can go above 1 or below 0; a **Saturate** or **Clamp** in the Render Graph
keeps them from 0 to 1. The vertex colors are linear light. Two cases take 0 to 1 only: Unreal's mobile renderer, and in Godot a material
that does not call `LIBERA_METABALL_VERTEX` ([Engine materials](engine-integration.md#engine-materials)).

<a id="metaball-shapes"></a>

**Boxes, capsules and rings.** Set **Shape** on the card to change all particles, or connect the **Shape** output to choose for each particle. Then these outputs count too:

| Output | Type | Space | Default |
|---|---|---|---|
| Shape | Float | — | the Shape of the card: 0 Sphere, 1 Box, 2 Capsule, 3 Ring |
| Size | Vector3 | — | 0.5, 0.5, 0.5 |
| Melt Width | Float | Length | 0.1 |
| X Axis, Y Axis, Z Axis | Vector3 | Direction | 1, 0, 0 · 0, 1, 0 · 0, 0, 1 |

* **Size** is the whole box around the shape, in metres. A capsule stands along Y: Y is its length, X its diameter. A ring lies flat: X is its outer
  diameter, Y the thickness of its tube (at most a third of X).
* The **axes** turn the shape, and their lengths scale Size. A new card connects them to the particle's Orientation.
* **Melt Width** is how far from its face a shape reaches for others, at least one **Voxel Size**. Two shapes become one body when the gap between them is about
  half a Melt Width.
* A **Sphere** uses only Radius. As long as all particles are spheres, nothing of this is calculated.

## Decal contract

Used by **Decal Renderer** (CPU or GPU) and **Direct Decal Renderer** ([Decal renderer](decal-renderer.md)).

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| X Axis | Vector3 | Direction | (1, 0, 0) |
| Y Axis | Vector3 | Direction | (0, 1, 0) |
| Z Axis | Vector3 | Direction | (0, 0, 1) |
| Size | Vector3 | — | (1, 0.5, 1) |
| Color | Color | — | Particle Color |

Each particle places a box: its centre, its axes and its size in metres (width, projection depth, length). The
decal projects along −Y Axis onto the surfaces inside the box. Color tints the decal and its alpha fades it.

## Light contract

Used by **Light Renderer** (CPU or GPU) and **Direct Light Renderer** ([Light renderer](light-renderer.md)).

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| Color | Color | — | Particle Color |
| Brightness | Float | — | 1 |
| Radius | Float | Length | 3 |

Each particle lights the scene within Radius metres. Color, its alpha and Brightness multiply to the strength: 1 lights a
white matte surface that faces the light from one metre to white.

<a id="radial-blur-contract"></a>

## Radial Blur contract

Used by **CPU Radial Blur Renderer** and **Direct Radial Blur Renderer** ([Radial Blur](draw.md#radial-blur)).

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| Strength | Float | — | 1 |
| Reach | Float | Length | 5 |
| Length | Float | — | 0.25 |
| Falloff | Float | — | 1 |
| Spin | Float | — | 0 |
| Inner Radius | Float | — | 0 |
| Softness | Float | — | 0.5 |
| Opacity | Float | — | 1 |
| Depth Margin | Float | Length | 0 |

Each particle is a place that the radial blur goes out from. The values mean the same as those of the Output Properties
`PostProcess.RadialBlur` ([Post process](engine-integration.md#post-process)); a Reach of 0 is the whole screen. A Render Graph that reads the camera is worked out
again for each camera.

## Ribbon contract (Direct Draw)

A Direct Draw's Ribbon card evaluates its Render Graph for each point of its
point list or position history; the **Ribbon Renderer** of a **Particle** card (and a
ribbon of a Field or Point Set topology) evaluates it for each strip point,
after Width multiplier and Tint. Render Particle's Position, Size and Color are
the point's position, width and color. Age, Life and Normalized Age are the place
along the strip, not a time: Age is the distance from the newest point, Life the
strip's length, so Normalized Age is 0 at the newest point and 1 at the oldest.
Velocity is 0.

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Point position |
| Width (X) | Vector2 | Length | Point width |
| Color | Color | — | Point color |
| Normal (twist) | Vector3 | Direction | (0, 0, 0) |
| Width Direction | Vector3 | Direction | (0, 0, 0) |

Normal is the ribbon's surface normal at the point: a nonzero Normal turns the
strip around its path there (a twist); zero keeps the ribbon's Facing setting.
**Width Direction** says where the two edges are: half the width along it on each
side of the point. It may be slanted to the path, so a ribbon can follow the edge of
a blade or the span of a wing. Its length does not matter, only the way it points.
Where it is not zero, it wins over Normal and the Facing setting, it is never turned
around, and a tight bend does not make the ribbon narrower. Keep its sign the same
along the ribbon: if it changes, the ribbon crosses itself there.
Width is the X lane of a Vector2 slot. A ribbon of GPU particles evaluates its
graph on the GPU for each built strip point, after the topology is built: the
point is a Render Particle with Position, Size (width, width), Color and
Tangent in effect world; the nodes must be usable in GPU Render Graphs; Render Particle ID and Seed are not
available. The default graph is not evaluated at all.

The Ribbon card of a **Particle** card (CPU or GPU) can read that particle's custom attributes
with **Render Particle Custom**, for example a width or a direction that each
particle keeps. Between two joined particles the value changes evenly from one to
the other. On a trail, a point keeps the value its particle had when the point was
laid, like its color. When **Runs on** is **GPU**, the material and the Render Graph of the card
read at most 16 numbers together, and Render Particle Custom offers no whole numbers.
The ribbon must join the particles of the Particle that
the card is in: a ribbon of a point list, a history, a Field, a Point Set or
another particle has no such values, and the export says so.

<a id="ribbon-orientation"></a>

### Ribbon orientation

**Ribbon Facing** turns a ribbon's face toward the camera, a target or along an
axis while it keeps following its path. For each strip point the direction (to
the camera, to the target, or the axis) is projected onto the plane
perpendicular to the point's Tangent; that projection is the Normal, and the
ribbon's width runs along Tangent × Normal. Render Particle **Tangent** is the
strip direction at the point (from the previous to the next point, one-sided at
the ends; a point that repeats its predecessor takes that point's direction),
measured before the Render Graph moves the point.

Fragile cases and what happens:

* **Direction parallel to the Tangent** (the camera straight ahead along the
  strip, a vertical strip with Fixed axis up): the point has no width direction
  of its own and keeps the previous point's, so the ribbon does not snap. The
  first point of a strip falls back to an axis perpendicular to the Tangent.
* **Zero direction** (the target at the point, a zero Axis): the Normal is zero
  and the point uses the Ribbon renderer's own facing (Camera facing / Fixed up).
* **Flips between neighbouring points**: along every strip of a CPU ribbon, a
  width direction that would turn more than 90° from the previous point's is
  reversed. A Normal and its opposite describe the same surface, so the ribbon
  never folds into a bow tie, whether the Normal comes from the graph or from the
  Ribbon renderer's facing.
* **Twist**: Ribbon Facing's Twist turns the Normal around the Tangent (constant
  or wired, for example from Normalized Age). Any other nonzero Normal output
  twists the ribbon too; twists of more than 90° between two neighbouring points
  are read as a flip (above), so twist gradually over several points.

GPU particle ribbons keep the same continuity for Normals from the Render Graph:
one GPU thread walks each strip after the graph ran. Points whose Normal is zero
use the Ribbon renderer's facing, built per point on the GPU; there a flip between
neighbours is not corrected.

## Render targets

A Render Graph does not depend on where its renderer draws. Under a Render
Texture [target](render-targets.md) the same graph places the quads, and the
material writes its RGBA into the slot instead of the screen. The Color output
still reaches the material, so its alpha can fade a distortion.

## Examples

* **Camera-facing billboard** — the default Sprite graph.
* **Face a fixed direction** — leave Right/Up unconnected, or connect
  constants.
* **Velocity-aligned streak** — connect a normalized Velocity to Up and the
  cross product of Up and the view's Forward axis to Right.
* **Per-particle colour fade** — multiply Color by a curve of Normalized Age.
* **Model pointing along its motion** — build the model's axes from the
  normalized Velocity (for example with Cross against a fixed up vector).
* **Ribbons that face something** — the sample `CpuRibbonFaceCamera`
  draws one curve loop three times, next to each other, with three modes of **Ribbon Facing**:
  toward a point at the loop's centre, like a band around a crystal (left),
  toward the camera (above), and flat along the ground, Fixed axis up (right).

## GPU particles

When **Runs on** is **GPU**, each **Sprite Renderer**, **Model Renderer**, **Metaball Renderer** or **Ribbon Renderer** card in the **Particle** card's Flow owns its Render Graph. The graph is compiled to a small GPU program that the engine runs on the GPU before drawing; the simulation never runs twice.

Differences from the CPU Render Graph:

* **Render Particle** offers Position, Local Position, Velocity, Color, Size,
  Age, Life, Normalized Age, Seed, Rotation and Orientation. **ID** is not
  available on GPU; use Seed for a stable per-particle value. Orientation reads
  the particle's Float4 attribute `Orientation` (the identity when it has none).
* **Render Particle Custom** reads an attribute of the **Particle** card **by name**: choose it
  in the **Attribute** list. The Value pin gets the attribute's type, for example Float3;
  a Bool gives 1 or 0. Int and UInt attributes are not in the list. The node follows
  when you rename the attribute. An attribute that nothing writes reads 0. A GPU
  particle's Ribbon renderer cannot use this node yet.

  [![A Sprite Renderer's Render Graph on the GPU: the attribute Heat goes through Vector3 to Vector4 and Vector4 to Color into the Color of Render Output](images/editor/gpu-render-attribute-en.png)](images/editor/gpu-render-attribute-en.png)

* Usable nodes: the menus of a GPU Render Graph offer only the nodes whose
  definition says they are usable there. Scalability and Quality Tier follow the
  live quality tier (see [Quality and platform limits](scalability.md#in-render-graphs)).
  The list below is generated from the node definitions; Reroutes, Named Reroutes,
  Groups and Comments are usable too. A node that is not usable (pasted or loaded)
  gets a red frame with the reason and fails the compile, pointing at the node; see
  [where nodes are usable](editor-reference.md#node-availability).

<!-- node-availability:gpuRender:begin -->
Absolute value, AbsVector2, AbsVector3, AbsVector4, Add, Add Vector2, Add Vector3, Add Vector4, And, ATan, ATan2, Bool, Bool to Scalar, Break Matrix, Break Vector2, Break Vector3, Break Vector4, Camera Wrap, Ceil, Clamp, Color, Color Ramp, Color to Vector4, Compose Matrix, Compose Vector2, Compose Vector3, Compose Vector4, Cos, CrossVector3, Curl Noise, Decompose Transform, DegToRad, Delta Time, Divide, Divide Vector2, Divide Vector3, Divide Vector4, DotVector2, DotVector3, DotVector4, Ease, Effect Age, Enum Select (Color), Enum Select (Scalar), Enum Select (Vector 2), Enum Select (Vector 3), Enum Select (Vector 4), Enum Value, Even Directions, Exponential, Extract TR Matrix (No Scale), Facing, Fbm, Finish State, Floor, Fraction, Gradient Noise, Instance Age, Instance Normalized Age, Int, Int32 Add, Int32 Divide, Int32 Multiply, Int32 Subtract, Int32 to Scalar, Inverse Lerp, Inverse Matrix, LengthVector2, LengthVector3, LengthVector4, LerpVector2, LerpVector3, LerpVector4, Linear interpolation, Log, Log10, Mad, Mask Vector2, Mask Vector3, Mask Vector4, Matrix Axes, Matrix Multiply (Parent x Local), Maximum, MaxVector2, MaxVector3, MaxVector4, Minimum, MinVector2, MinVector3, MinVector4, Modulo, Multiply, Multiply Vector2, Multiply Vector3, Multiply Vector4, NormalizeDeg, NormalizeRad, NormalizeVector2, NormalizeVector3, NormalizeVector4, Not, Or, Orient Axes, PI, Pow, Power of Two, Quality Tier, Quaternion, Quaternion Axis Angle, Quaternion Compose XYZW, Quaternion Conjugate, Quaternion From Euler, Quaternion Identity, Quaternion Inverse, Quaternion Multiply, Quaternion Normalize, Quaternion Rotate Vector, Quaternion Slerp, Quaternion To Euler, Quaternion To Matrix, RadToDeg, Random In Sphere, Random Integer (Scalar), Random Scalar, Random Unit Sphere, Random Vector3, Remap, Remap Vector2, Remap Vector3, Remap Vector4, Render Context, Render Output, Render Particle, Render Particle Custom, Render View, Ribbon Facing, Roll Axes, Round, Saturate, Scalability, Scalar, Scalar F-Curve, Scalar to Int32 (Truncate toward zero), Scalar to Vector2, Scalar to Vector3, Scalar to Vector4, Select, Sign, Sin, Smoothstep, Sqrt, Step, Subtract, Subtract Vector2, Subtract Vector3, Subtract Vector4, Tan, Time, To Matrix 3x3, To Matrix 3x4, To Matrix 4x4, Transform, Transform Between Points, Transform Direction, Transform Point, Truncate, Turbulence, TwoPI, Vector2, Vector2 to Vector3, Vector2 to Vector4, Vector3, Vector3 to Vector2, Vector3 to Vector4, Vector4, Vector4 to Color, Vector4 to Vector2, Vector4 to Vector3, Xor
<!-- node-availability:gpuRender:end -->

## CPU sprites on the GPU {#cpu-sprites-on-the-gpu}

A **Sprite Renderer** (when **Runs on** is **CPU**) whose graph uses only nodes that can run on the GPU is drawn
through the engine's GPU sprite path: the editor also compiles its Render Graph to a GPU
program, and each frame the engine uploads the live CPU particles and runs that program,
the draw order and the sprite instances on the GPU. The rules stay the CPU's: **ID**,
**Seed**, **Normalized Age**, **Orientation** and **Render Particle Custom** read the CPU
values, **Time** reads the seconds the effect (or the Spawnable instance the system is in)
has run, on both paths, an F-Curve without a wire follows it, curves are evaluated exactly from their keys, and a composition's
parts are drawn part by part. Only the precision changes: the CPU evaluates in double,
the GPU in float, so positions and colours can differ in the last float digit.

A sprite under a Render Texture target, or with an Engine Material, takes the same path.
A sprite stays on the CPU path when its graph uses **Render Particle Tangent** (the
compile reports why), or when it has a Procedural Material and a Sort Mode and sits under a
Render Texture target. Available in Unreal, Godot and Unity. In Godot, Compatibility as the engine's renderer has no RenderingDevice, Unreal's mobile renderer below Shader Model 5 does not run it, and in Unity a
device without compute shaders cannot run the chain, so sprites stay on the CPU path there. Without a Fixed bounds box, the culling box is the box of the
particles' positions in the frame being drawn, grown by how far the sprites reach past them
(measured on the GPU a frame or two later, with room to spare). When the graph's Position is
not the particle position (for example an offset added in the graph), the sprite has no culling
box: it is never culled or skipped unless you give it Fixed bounds. Setting the environment variable `LIBERAFX_CPU_SPRITES_GPU=0` keeps every CPU sprite
on the CPU path, for comparisons.

In Godot a **Model Renderer** on the CPU takes the same path: its Render Graph runs on the GPU and
writes each model's placement and colour straight into the MultiMesh that draws it, with any
material and nothing added to it. A model whose placement is mirrored (a negative scale) is
drawn from a second, mirrored MultiMesh, as on the CPU path. A Procedural Model stays on the
CPU path. The render statistics count the models drawn this way (`cpu_model_gpu_draws`).
In Unreal and Unity, and for Decal, Metaball and Ribbon renderers, CPU particles are still
evaluated on the CPU.

## Camera Matrix in simulation graphs

**Current Camera** outputs **Camera Matrix**, **Valid**, **Projection** and
**Cut**. Use **Matrix Axes** (or Decompose Transform) to read its Translation and
axes. Projection is x = 0 perspective or 1 orthographic, y = vertical field of
view in radians or orthographic height in metres, z = aspect, w = near. Cut is 1
on the frame the camera jumped (a camera cut or a teleport), so a weather emitter
can reset instead of filling the whole jump: wire **Cut** to the **Reset** of the
**Previous Value** that measures how far the emitter moved. Resetting history
does not remove particles already spawned.

Its **View** setting picks which camera it reads:

* **Game** (default): the player's camera.
* Any other name (letters, digits, `_`), for example `Minimap`: a camera the
  game supplies by this name with `SetCameraView` / `set_camera_view`, or a
  camera tagged with it (see [SDK and runtime reference](engine-integration.md)).
  The project chooses the names. Only `Game` has a meaning of its own.

An effect may hold one Current Camera per view. Current Camera is for
simulation logic; drawing should use **Render View** inside the Render Graph.
Engines also report Cut when a view moves farther than its cut distance in one
frame (10 m by default; **Camera Cut Distance** / `camera_cut_distance`).

In Unity, `Game` is the enabled camera that draws last on the main screen. When no camera draws there, it is the one that draws last
into a texture or on another display. **Effect Camera Override** on `LiberaFxEffect` names a camera yourself.

<a id="engine-support"></a>

## Camera used for Render View

| Engine | Camera used for Render View |
|---|---|
| Unreal Engine | Sprites, models, ribbons and metaballs: every view being rendered (each camera, scene capture and editor viewport). Decals and render-target slots: one render camera — the effect component's **Effect Camera Override**, else the player camera, else the active level editor viewport. In a world without a player whose only view is a Scene Capture, set **Effect Camera Override** (**Libera FX > Playback**, also from a Blueprint) to a camera at the capture; without it the sprites do not face the capture. |
| Unity | Sprites, models, ribbons and metaballs: each camera that renders the effect. Decals, lights, and CPU cards under a render-target slot: one camera — the effect's **Effect Camera Override**, else the `Game` camera [above](#camera-matrix-in-simulation-graphs). The `MainCamera` tag is not needed. While no camera is enabled, the last one is kept, so a camera that a script renders by hand works too. |
| Godot | Sprites, models, ribbons and metaballs: each `Camera3D` that renders the effect. Decals, lights, and CPU cards under a render-target slot: the effect's **Camera Path**, else the viewport's active `Camera3D`. |

A scope whose [render view](#render-view) is not `Game` uses the camera that
draws that view instead, in every engine.

See [Engine differences](engine-differences.md) for what differs between engines.

See [Sprite Animation](sprite-animation.md) for flipbook playback and [Engine materials](engine-integration.md#engine-materials) for the material shader contract.
