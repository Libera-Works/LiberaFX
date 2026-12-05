---
title: Render Graph
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Particle topology & ribbons](particle-topology.md)

# Render Graph

Every renderer owns a **Render Graph**: a small, pure graph that decides how each
particle is drawn **for each view**. The simulation runs once; the Render Graph
is evaluated per *renderer × view × particle* by the engine while it draws.
Billboards that face several cameras (split screen, scene captures, editor
viewports) or face something other than a camera are therefore ordinary graph
edits, not renderer options.

## Opening and editing

Click a renderer card in the CPU particle Flow, or **Open Render Graph** on a
GPU **RenderSprite** card. The card opens the renderer's
Render Graph in the normal node editor, with breadcrumbs, Undo and copy/paste.
A new renderer starts with a default graph that reproduces a camera-facing
Sprite billboard:

`Render View → Matrix Axes → (X Axis, Y Axis) → Render Output (Right, Up)`

The graph is saved with the project and compiled into the package. A renderer
without a Render Graph is invalid; there is no fallback behaviour.

## Context nodes

These nodes are available only inside a Render Graph.

| Node | Outputs | Notes |
|---|---|---|
| **Render View** | View Matrix | Camera of the view being drawn, in world effect space. Columns are Right, Up, Forward and Position; use **Matrix Axes** to split them. |
| **Render Particle** | Position, Local Position, Velocity, Color, Size, Age, Life, Normalized Age, ID, Seed | Read-only. Position and Velocity are in world effect space; Size includes the draw scale. Seed is a stable 0–1 value derived from ID. |
| **Render Particle Custom** | Value | One CPU custom attribute slot (select **Slot**). |
| **Render Context** | Draw Matrix | The renderer's draw transform from simulation space to world effect space. |
| **Render Output** | — | Created with the renderer; one per graph. Its pins come from the renderer's contract. Unconnected pins use the stated default. |

All other value nodes (math, vectors, matrices, noise, curves, Graph Groups)
can be used. Nodes with Signals, Game I/O, lifecycle nodes, particle stages and
simulation containers are rejected: drawing never changes simulation state.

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

## Examples

* **Camera-facing billboard** — the default graph.
* **Face a fixed direction** — leave Right/Up unconnected, or connect
  constants.
* **Velocity-aligned streak** — connect a normalized Velocity to Up and the
  cross product of Up and the view's Forward axis to Right.
* **Per-particle colour fade** — multiply Color by a curve of Normalized Age.

## GPU particles

Each GPU **RenderSprite** step owns a **GPU Sprite** or **GPU Sprite Animation**
renderer node (matching the CPU Sprite and Sprite Animation renderers) with the same
Sprite contract and the same default graph. Switching between the two keeps the graph. It is created and removed with the
flow step; it cannot be placed by hand. The graph is compiled to a small
Render-stage GPU program that the engine evaluates on the GPU once per view,
then the sprite quads are built from its outputs. Simulation never runs twice.

Differences from the CPU Render Graph:

* **Render Particle** offers Position, Local Position, Velocity, Color, Size,
  Age, Life, Normalized Age and Seed. **ID** is not available on GPU.
* **Render Particle Custom** reads GPU custom slots 0–2.
* Supported nodes: arithmetic, Min/Max/Clamp, Lerp, Mad, trigonometry, Abs,
  Floor/Ceil/Round/Fraction/Sign/Modulo, Pow/Sqrt/Exp/Log, Saturate, vector
  compose/break/convert, Normalize, Length, Dot, Cross, Matrix Axes, Time and
  constants. Other nodes are reported as compile errors.
* GPU Ribbon renderers do not have a Render Graph yet.

## Camera Matrix in simulation graphs

**Current Camera** outputs **Camera Matrix** and **Valid**. Use **Matrix Axes**
(or Decompose Transform) to read its Translation and axes. Current Camera is
one game-supplied camera for simulation logic; per-view drawing should use
**Render View** inside the Render Graph.

## Engine support

| Engine | Status |
|---|---|
| Unreal Engine 5.7+ | Implemented for CPU sprites (evaluated per view in the scene proxy) and GPU sprites (evaluated per view by a compute pass before drawing), so each camera, scene capture and editor viewport gets its own orientation. |
| Unity, Godot | Not implemented yet. Packages that use Render Graph renderers are rejected by these runtimes. |

In Unreal, Render Graph sprites are a dynamic mesh built per view. A custom
CPU Sprite material receives the particle colour as **Vertex Color** (UV0 is
the sprite UV); see the Unreal `USAGE.txt` for the full material contract.

Extension point: future renderers declare their own Render Output contract and
automatically get an editable Render Graph. Topology and Field reads are
planned as additional context nodes.
