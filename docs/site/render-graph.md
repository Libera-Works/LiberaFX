---
title: Render Graph
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [GPU particles](gpu-particles.md) · [Particle topology & ribbons](particle-topology.md)

# Render Graph

> **Audience:** Effect Artists & Designers — customize how each particle or item is placed, oriented, and colored at render time.

Sprite, Model and Metaball renderers each own a **Render Graph**: a small, pure graph that
decides where and how each particle is drawn. The simulation runs once; the
engine evaluates the Render Graph for every drawn particle while it draws, using
the camera it draws for. A billboard that faces the camera, a streak stretched
along the velocity or a model turned to face something are therefore ordinary
graph edits, not renderer options.

A Render Graph only reads values. It cannot change the simulation, and a
renderer without one is invalid: there is no built-in fallback.

## Opening and editing

* **CPU Particle**: in the particle's Flow, choose **Edit Graph** on a
  **CPU Sprite Renderer**, **CPU Model Renderer** or **CPU Metaball Renderer** card.
* **GPU Particle**: choose **Edit Graph** on a **GPU Sprite Renderer**,
  **GPU Model Renderer** or **GPU Metaball Renderer** card.

The Render Graph opens in the normal node editor, with breadcrumbs and
copy/paste. A new renderer starts with a default graph:

* Sprite: a camera-facing billboard,
  `Render View → Matrix Axes → (X Axis, Y Axis) → Render Output (Right, Up)`,
  with Position, Size and Color wired from **Render Particle**.
* CPU Model: the model's axes follow the **Draw Matrix**
  (`Render Context → Matrix Axes → Render Output (X/Y/Z Axis)`).
  GPU Model: unconnected axes, so the model keeps its own orientation.
* Metaball: Position and Color wired from **Render Particle**, with Radius
  (`0.25`) and Weight (`1.0`) defaulting to constants.

The graph is saved with the project and compiled into the package.

**Ribbon renderers** inside a CPU or GPU Particle draw a ◆ topology and have no
Render Graph to edit; their look is set in the Inspector (see
[Particle topology & ribbons](particle-topology.md)). The Ribbon card of a
**Direct Draw** does have one; see [Ribbon contract](#ribbon-contract-direct-draw).

## Context nodes

![Render Graph pipeline: Simulation feeds Render Graph (Render Particle, Render View, Render Context) into Sprite, Model, Metaball, or Direct Ribbon contracts](images/diagrams/render-graph-pipeline.png)

These nodes are available only inside a Render Graph.

| Node | Outputs | Notes |
|---|---|---|
| **Render View** | View Matrix, Projection | The camera being drawn for, in world effect space. Columns are Right, Up, Forward and Position; use **Matrix Axes** to split them. Projection is (0 perspective / 1 orthographic, vertical field of view in radians or orthographic height in metres, aspect, near in metres). |
| **Render Particle** | Position, Local Position, Velocity, Color, Size, Age, Life, Normalized Age, ID, Seed | Read-only. Position and Velocity are in world effect space; Size includes the renderer's draw scale. Seed is a stable 0–1 value derived from the particle. |
| **Render Particle Custom** | Value | One custom attribute slot of the particle (choose **Slot**). |
| **Render Context** | Draw Matrix | The renderer's draw transform from simulation space to world effect space. |
| **Render Output** | — | Created with the renderer; exactly one per graph. Its pins come from the renderer's contract. Unconnected pins use the stated default. |

All other value nodes (math, vectors, matrices, noise, curves, Graph Groups)
can be used on CPU. Nodes with Signals, Game I/O, lifecycle nodes, particle
stages and simulation containers are rejected: drawing never changes
simulation state.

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

## Model contract

Used by **CPU Model Renderer** and **GPU Model Renderer**.

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| X Axis | Vector3 | Direction | (1, 0, 0) |
| Y Axis | Vector3 | Direction | (0, 1, 0) |
| Z Axis | Vector3 | Direction | (0, 0, 1) |
| Scale | Vector3 | — | (1, 1, 1) |
| Color | Color | — | Particle Color |

The axes turn the model; Scale multiplies it. Color reaches the model's
material as per-instance color (materials that do not read it ignore it; see
[SDK & runtime reference](engine-integration.md) for engine shader helpers).

## Metaball contract

Used by **CPU Metaball Renderer**, **Direct Metaball Renderer** and **GPU Metaball Renderer**.

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Particle Position |
| Radius | Float | Length | 0.25 |
| Weight | Float | — | 1.0 |
| Color | Color | — | Particle Color |

Active particles (`Radius > 0`, `Weight > 0`) are surfaced as a fused Marching Cubes
triangle mesh. Colors from contributing particles blend smoothly onto the surface
as vertex colors.

## Ribbon contract (Direct Draw)

A Direct Draw's Ribbon card evaluates its Render Graph for each point of its
point list or position history.

| Output | Type | Space | Default |
|---|---|---|---|
| Position | Vector3 | Position | Point position |
| Size (X = width) | Vector2 | Length | Point size |
| Color | Color | — | Point color |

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

## GPU particles

Each Sprite, Model or Metaball renderer step of a GPU Particle owns a **GPU Sprite
Renderer**, **GPU Model Renderer** or **GPU Metaball Renderer** node with its contract.
The node is created and removed with the renderer card; it cannot be placed by
hand. The graph is compiled to a small GPU program that the engine runs on the
GPU before drawing; the simulation never runs twice.

Differences from the CPU Render Graph:

* **Render Particle** offers Position, Local Position, Velocity, Color, Size,
  Age, Life, Normalized Age and Seed. **ID** is not available on GPU; use Seed
  for a stable per-particle value.
* **Render Particle Custom** reads the GPU custom slots 0–2 (Custom0–Custom2).
* Usable nodes: the menus of a GPU Render Graph offer only the nodes whose
  definition says they are usable there. Scalability and Quality Tier follow the
  live quality tier (see [Quality and platform limits](scalability.md#in-render-graphs)).
  The list below is generated from the node definitions; Reroutes, Named Reroutes,
  Groups and Comments are usable too. A node that is not usable (pasted or loaded)
  gets a red frame with the reason and fails the compile, pointing at the node; see
  [where nodes are usable](editor-reference.md#node-availability).

<!-- node-availability:gpuRender:begin -->
Absolute value, AbsVector2, AbsVector3, AbsVector4, Add, Add Vector2, Add Vector3, Add Vector4, Break Matrix, Break Vector2, Break Vector3, Break Vector4, Ceil, Clamp, Color, Color to Vector4, Compose Matrix, Compose Vector4, Cos, CrossVector3, DegToRad, Divide, Divide Vector2, Divide Vector3, Divide Vector4, DotVector2, DotVector3, DotVector4, Ease, Exponential, Floor, Fraction, Inverse Lerp, LengthVector2, LengthVector3, LengthVector4, LerpVector2, LerpVector3, LerpVector4, Linear interpolation, Log, Log10, Mad, Matrix Axes, Matrix Multiply (Parent x Local), Maximum, MaxVector2, MaxVector3, MaxVector4, Minimum, MinVector2, MinVector3, MinVector4, Modulo, Multiply, Multiply Vector2, Multiply Vector3, Multiply Vector4, NormalizeVector2, NormalizeVector3, NormalizeVector4, PI, Pow, Power of Two, Quality Tier, RadToDeg, Render Context, Render Output, Render Particle, Render Particle Custom, Render View, Round, Saturate, Scalability, Scalar, Scalar to Vector2, Scalar to Vector3, Scalar to Vector4, Sign, Sin, Smoothstep, Sqrt, Step, Subtract, Subtract Vector2, Subtract Vector3, Subtract Vector4, Tan, Time, Transform Direction, Transform Point, Translate Point, Truncate, TwoPI, Vector2, Vector2 to Vector3, Vector2 to Vector4, Vector3, Vector3 to Vector2, Vector3 to Vector4, Vector4, Vector4 to Color, Vector4 to Vector2, Vector4 to Vector3
<!-- node-availability:gpuRender:end -->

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
* **Menu**: a camera you assign for menus, for example a screen-locked
  orthographic camera. Unreal: **Menu Camera** on the spawnable component.
  Unity: **Menu Camera** on the spawnable component. Godot: `menu_camera_path`
  on the effect player.
* Any other name (letters, digits, `_`): a camera the game supplies by name (see [SDK and runtime reference](engine-integration.md)).

An effect may hold one Current Camera per view. Current Camera is for
simulation logic; drawing should use **Render View** inside the Render Graph.
Engines also report Cut when a view moves farther than its cut distance in one
frame (10 m by default; **Camera Cut Distance** / `camera_cut_distance`).

## Engine support

All three engines evaluate Render Graphs for CPU and GPU Sprite and Model
renderers.

| Engine | Camera used for Render View |
|---|---|
| Unreal Engine | GPU renderers: every view being rendered (each camera, scene capture and editor viewport). CPU renderers: one render camera — the effect component's **Effect Camera Override**, else the player camera, else the active level editor viewport. |
| Unity | CPU renderers: the renderer's billboard camera, else `Camera.main`. GPU renderers: each camera that renders the effect (only the assigned camera when one is set). |
| Godot | The viewport's active `Camera3D`. |

See [Engine differences](engine-differences.md) for what differs between engines.

See [Animate particle textures](sprite-animation.md) for flipbook playback and [Engine materials](engine-integration.md#engine-materials) for the material shader contract.
