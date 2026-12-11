---
title: Ribbon Draw
---

[Home](index.md) · [Editor reference](editor-reference.md)

# Ribbon Draw

> **Audience:** Effect Artists & Designers — draw ropes, beams, sword arcs, and trails from point lists, histories, or topologies.

**Ribbon Draw** turns an ordered line of points into a textured ribbon: a rope, a beam, a sword arc or a trail. It gets its points in one of two ways:

* **Wire** a **Ribbon Point List** (points you place) or a **Ribbon Point History** (the path of a moving point) into its **Points** input.
* **Pick a ◆ topology** in its **Topology** setting, for example a particle Trail built in a [Topology Graph](particle-topology.md).

To draw a particle system as a ribbon, add a **CPU / GPU Ribbon Renderer** to the particle instead; see [CPU particles](cpu-particles.md#draw-particles-as-a-ribbon). A **Direct Draw** can also have a **Direct Ribbon Renderer** card: it draws the point list wired to the Direct Draw's Points pin, and its Render Graph places each point. A CPU Ribbon Renderer has a Render Graph too: it runs for each strip point and can change its position, width and color or twist the ribbon with a Normal ([Ribbon contract](render-graph.md#ribbon-contract-direct-draw)). To face the camera, a target point or lie along the ground while following the path, use the **Orientation** presets or a **Ribbon Facing** node in that Render Graph; a connected Normal always wins over Camera facing / Fixed up below ([Ribbon orientation](render-graph.md#ribbon-orientation)). All three cards use the settings below.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Draw a line from points you place

A rope with both ends fixed and a moving middle is a typical example:

1. Add **Ribbon Point List** and **Ribbon Draw**.
2. Use **+** / **-** on the Point List to set the number of **Position** pins (2–64).
3. Connect a position to each pin. Keep the first and last fixed and animate the ones in between.
4. Connect the Point List's output to the Draw's **Points**. Leave **Topology** at **(none)**.
5. Set a **Texture**, or connect a **Procedural Material** to the Draw's **Procedural Material** input.

[![A rope: three positions into a Ribbon Point List, wired into a Ribbon Draw](images/editor/ribbon-point-list-en.png)](images/editor/ribbon-point-list-en.png)

An unconnected Position pin uses its default: `[0,0,0]`, `[1,0,0]`, then `[index,0,0]`, with width 1 and white.

Give the Point List a **Source name** to use it in the World Topology graph instead of a wire; see [World Topology](particle-topology.md#world-topology). Ribbon Point History has the same setting.

## Draw the path of a moving point

1. Add **Ribbon Point History** and **Ribbon Draw**, and wire History into **Points**.
2. Connect an animated position to History's **Position**. You can also connect **Width** and **Color**.
3. Set **Capacity** (how many samples to keep, 2–4096, default 64) and **Maximum age (seconds)** (how long each sample lives, default 1).

The trail appears once the point has been in at least two different places. It is not replayed when you seek backwards; it starts again.

## Draw a ◆ topology

Pick a name under **Topology** in the Inspector, or add one directly with **Add Node ▸ Topology ▸ ◆ name**. The list shows every ◆ topology in the file: particle topologies and those built in the World Topology graph. While a topology is picked, the **Points** input is hidden; choose **(none)** to wire points again. A Draw cannot have both a topology and a Points wire.

Each point's width and color come from the topology (for particles, from their size and color); **Width multiplier** and **Tint** multiply them.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| Topology | (none) | A ◆ topology to draw instead of the Points wire. |
| Texture | empty | The ribbon's texture. You can connect a Procedural Material instead. With neither, the build stops with "Ribbon Draw requires a texture" (GPU particle ribbons use white). |
| Width multiplier | 1 | Multiplies every point's width. Can also be wired. |
| Tint | `[1,1,1,1]` | Multiplies every point's color (RGBA). Can also be wired. |
| Camera facing | on | The ribbon turns to face the camera. Turn it off to use **Fixed up**. |
| Cross ribbon (2 planes) | off | Adds a second plane at right angles, so the ribbon looks solid from the side. |
| Fixed up | `[0,1,0]` | The direction the ribbon's width follows when Camera facing is off. |
| UV mode | Stretch | How the texture runs along the ribbon. See [UV modes](#uv-modes). |
| Repeat length | 1 | Tile: length of one texture repeat, in scene units. |
| Head length / Tail length | 1 / 1 | 3-Slice (Length): length of the head and the tail, in scene units. |
| Head ratio / Tail ratio | 0.25 / 0.25 | 3-Slice (Ratio): the head and the tail as a fraction of the ribbon's length (0–1 each, 1 or less together). |
| Head U end (3-Slice) | 0.25 | 3-Slice: the head uses the texture from U 0 to this value. |
| Tail U width (3-Slice) | 0.25 | 3-Slice: the tail uses the last part of the texture, from U 1 − this value to 1. Head U end and Tail U width add up to 1 or less. |
| Additive (GPU particles) | off | Blends a GPU particle's ribbon additively. |

Width is the full width, in the same units as the positions. Colors are linear RGBA.

The **Draw Matrix** input places a ribbon wired to a Point List or History (its points are in the matrix's space), moves a ◆ topology ribbon on top of its particle system's own Draw Matrix, and is the context of a Direct Ribbon Renderer's Render Graph. Unconnected, it is the world origin; see [Place the effect in the world](authoring.md#world-placement).

## Ribbons of GPU particles

A GPU particle's ribbon is built and drawn by the GPU program with a fixed shader: a texture (white when empty) blended as alpha, or additively with **Additive (GPU particles)**. Width multiplier and Tint are constants there: do not wire them, and do not connect a Procedural Material or set an engine material. The build reports these cases. Its Render Graph (for example an **Orientation** preset or **Ribbon Facing**) runs on the GPU for each strip point ([Ribbon contract](render-graph.md#ribbon-contract-direct-draw)).

## UV modes

U runs along the ribbon, from its start (the oldest point, or the tail of a topology strip) to its end. V runs across it, 0 to 1.

| UV mode | U along the ribbon |
|---|---|
| Stretch | 0 to 1 over the whole length. The texture stretches as the ribbon grows. |
| Tile | Distance / **Repeat length**. The texture repeats at a fixed size. |
| 3-Slice (Length) | The head (**Head length**) shows U 0 to **Head U end**, the tail (**Tail length**) shows 1 − **Tail U width** to 1, and the body between them stretches over the rest. The head and tail keep their size while the ribbon grows. |
| 3-Slice (Ratio) | Like 3-Slice (Length), but the head and the tail are **Head ratio** and **Tail ratio** of the ribbon's length. |

In 3-Slice (Length), when the head and the tail together are longer than the ribbon, both shrink in proportion. Use 3-Slice for a texture with a distinct start and end, such as a slash with a sharp tip and a soft tail.

Only the settings of the chosen mode can be edited; the Inspector greys out the others.

## Lifetime

A ribbon alone does not keep an effect alive. If the effect ends when it becomes idle (**End automatically when idle**), turn that off and stop the effect yourself, or give it a duration.

## Engine setup

Bind the ribbon's texture in the engine. Unity and Unreal also need a ribbon material; see [engine materials](engine-integration.md#engine-materials). Use an editor and engine SDK from the same release.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
