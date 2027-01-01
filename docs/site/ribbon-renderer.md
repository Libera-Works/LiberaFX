---
title: Ribbon
---

[Home](index.md) · [Editor reference](editor-reference.md)

# Ribbon

> **Audience:** Effect Artists & Designers — draw ropes, beams, sword arcs, and trails from point lists, histories, or topologies.

A **Ribbon renderer** turns an ordered line of points into a textured ribbon: a rope, a beam, a sword arc or a trail. It is a renderer card, like Sprite and Model, in two places:

* **Ribbon Renderer** in a **Particle** card (CPU or GPU): it draws a ◆ topology, for example the particle's Trail built in its [Topology Graph](particle-topology.md); see [Particles](cpu-particles.md#draw-particles-as-a-ribbon).
* **Direct Ribbon Renderer** in a [Direct Draw](direct-draw.md): it draws the **Ribbon Point List** (points you place) or **Ribbon Point History** (the path of a moving point) wired to the Direct Draw's **Points** pin for the card, or a ◆ topology picked in its **Topology** setting. **Add Node ▸ Topology ▸ ◆ name** adds a Direct Draw whose Direct Ribbon Renderer draws that topology.

Every card has a Render Graph: it runs for each strip point and can change its position, width and color or twist the ribbon with a Normal ([Ribbon contract](render-graph.md#ribbon-contract-direct-draw)). To face the camera, a target point or lie along the ground while following the path, use the **Orientation** presets or a **Ribbon Facing** node in that Render Graph; a connected Normal always wins over Camera facing / Fixed up below ([Ribbon orientation](render-graph.md#ribbon-orientation)). Both cards use the settings below.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Draw a line from points you place

A rope with both ends fixed and a moving middle is a typical example:

1. Add **Ribbon Point List** and a **Direct Draw**, and give the Direct Draw a **Direct Ribbon Renderer** card (+ Add Renderer).
2. Use **+** / **-** on the Point List to set the number of **Position** pins (2–64).
3. Connect a position to each pin. Keep the first and last fixed and animate the ones in between.
4. Connect the Point List's output to the Direct Draw's **Points** pin for the card. Leave the card's **Topology** at **(none)**.
5. Optionally connect an **Engine Material** or a **Procedural Material** to the Direct Draw's **Material** pin for the card. Unconnected, the ribbon draws white, coloured by its points.

[![A rope: three positions into a Ribbon Point List, wired into a Direct Draw's Direct Ribbon Renderer](images/editor/ribbon-point-list-en.png)](images/editor/ribbon-point-list-en.png)

An unconnected Position pin uses its default: `[0,0,0]`, `[1,0,0]`, then `[index,0,0]`, with width 1 and white.

Give the Point List a **Source name** to use it in the World Topology graph instead of a wire; see [World Topology](particle-topology.md#world-topology). Ribbon Point History has the same setting.

## Draw the path of a moving point

1. Add **Ribbon Point History** and a **Direct Draw** with a **Direct Ribbon Renderer**, and wire History into the Direct Draw's **Points** pin for the card.
2. Connect an animated position to History's **Position**. You can also connect **Width** and **Color**.
3. Set **Capacity** (how many samples to keep, 2–4096, default 64) and **Maximum age (seconds)** (how long each sample lives, default 1).
4. To keep the trail at a fixed length whatever the speed, set **Maximum length (0 off)** in scene units. Under **Advanced**, **Point spacing** stores a new point only once the moving point is that far from the last one; the newest point still follows it every frame.

The trail appears once the point has been in at least two different places. It is not replayed when you seek backwards; it starts again.

### Keep a trail at a fixed length

Maximum age, Capacity and Maximum length all limit a trail; whichever is reached first wins. Maximum length cuts the tail between two points, so the end slides smoothly instead of jumping a whole segment. A particle's Trail has the same setting, **Length (distance, 0 off)**; see [Topology](particle-topology.md#rules).

### Thin and fade a trail along its length

In a Ribbon card's Render Graph, the **Render Particle** values Age, Life and Normalized Age run along each strip: Age is the distance from the newest point, Life the strip's length, so Normalized Age is 0 at the head and 1 at the tail end. Multiply Size and Color by 1 − Normalized Age (a **Lerp** from 1 to 0) for a trail that thins and fades toward its tail, on CPU and GPU ribbons alike. For a trail that looks like light, use the material [Glowing Line](procedural-resources.md#glowing-line) and multiply only the alpha. The bundled samples below do this.

## Draw a ◆ topology

Select the card and pick a name under **Topology** in the Inspector, or add a Direct Draw that draws it with **Add Node ▸ Topology ▸ ◆ name**. The list shows every ◆ topology in the file: particle topologies and those built in the World Topology graph. While a topology is picked, the Direct Draw's **Points** pin for the card is hidden; choose **(none)** to wire points again. A card cannot have both a topology and a Points wire. A **Ribbon Renderer** without a topology draws nothing.

Each point's width and color come from the topology (for particles, from their size and color); **Width multiplier** and **Tint** multiply them.

## Tight bends {#tight-bends}

Where a line turns more tightly than half the ribbon's width, the inner edge has no room. The ribbon becomes narrower on that side, so that its pieces do not lie on each other; the outer edge keeps its distance. A picture on the ribbon is cut at the inner edge, not squeezed. Straight and gently bent ribbons keep their full width.

* **A sharp corner between a few far points** can still fold, because only the points next to each other are compared. Give the line more points in the bend: put [Interpolate](particle-topology.md#interpolate) into the topology, or make the ribbon narrower.
* **At the open end of a line**, for example the head of a trail in a tight turn, the last piece can keep a small fold.
* **A ribbon nearly as wide as the way from one sharp bend to the next** can show small nicks in its outline there. Make it narrower.

<a id="loop"></a>
## Close a ring (Loop)

Turn on **Loop** to join each strip's last point back to its first, for a ring, a halo or a closed outline. Without it, a line of points around a circle leaves a gap between the last point and the first.

* The ribbon gets one more segment, from the last point to the first: a closed strip of *n* points has *n* segments.
* Width, color, facing and twist run on across the join; there is no seam in the geometry.
* U runs over the whole loop: Stretch goes 0 to 1 once round; Tile repeats per loop length, so pick a **Repeat length** that divides the loop for a seamless texture.
* A strip with two points or fewer is drawn open. When the last point already sits on the first, it is the join, not an extra segment.
* Loop applies to every strip the card draws: each strip of a topology closes on its own. A strip that **Filter** or **Break longer than** cuts is drawn as its open pieces. When every link is short enough but the way from the last point back to the first is longer than the **Filter** allows, the strip stays open too.

It works the same on **Ribbon Renderer** (CPU or GPU) and **Direct Ribbon Renderer**, and on Point Lists, histories and ◆ topologies. On a trail it joins the head to the tail end, which is rarely what you want. A Render Graph that thins the ribbon by Normalized Age makes the join visible, because Age runs from the last point (0) round to the first (1).

The sample `CpuRibbonFaceCamera` draws a closed curve with Loop on.

## Material {#material}

Like every renderer card, a Ribbon card takes its look from its **Material** pin on its container (the **Particle** card or **Direct Draw**), shown as *card name: Material*. The pin takes either kind of material:

- An **Engine Material** (one material slot, slot 0). Its textures and parameters are set on the Engine Material node; parameters can be wired from the Effect Graph.
- A **Procedural Material**, with its Procedural Textures. See [A Procedural Material on a ribbon](#procedural-material).

With nothing connected, the ribbon draws the engine's built-in vertex-coloured ribbon (white, times the point color and Tint). A card has no texture or material setting of its own: a texture reaches a ribbon only through its material (an **Engine Texture** on an Engine Material's texture pin, or a **Procedural Texture** inside a Procedural Material). A Fluid 2D output can still replace the ribbon's white texture (the Fluid's *Main texture* target).

A ribbon of GPU particles uses the same pin; see [Ribbons of GPU particles](#ribbons-of-gpu-particles) for what each kind of material does there.

### A Procedural Material on a ribbon {#procedural-material}

The material runs in the ribbon's own pixels, as on a sprite or a model, and its result is multiplied by the ribbon's color. Its **Blend**, **Cutoff**, **Double sided** and **Emission** decide how the ribbon is drawn. What its operations read:

| Operation | On a ribbon |
|---|---|
| **UV** | U along the ribbon and V across it, as the [UV mode](#uv-modes) gives them. With Tile and Tile (World), U runs from 0 to 1 in every repeat. |
| **Particle Color** | The ribbon's color at that pixel, after the Render Graph, Tint and the fade to the tail. |
| **Particle Normalized Age**, **Particle Age**, **Particle Life** | The particle's own, changing evenly from one joined particle to the next. |
| **Particle Param** (Custom) | The particle's own, changing evenly from one joined particle to the next. |
| **Particle Seed** (the random value) | One value for each segment: that of its first point, the older of the two particles. Random values are not mixed, so a material that picks one of four looks never shows a look that neither particle has. In a net (Spatial, Surface Edges, Shortest Path, Neighbor Propagation) each link has a value of its own, made from its two particles: the links at one corner all differ, and a link keeps its value. |
| **Depth Fade**, **Camera Fade**, **LOD Fade**, view and **Time** | As on a sprite or a model. |

- **On a trail**, a point keeps the values its particle had when the point was laid, like its color. Particle Normalized Age therefore rises from the tail to the head; Particle Seed is the same along the whole trail.
- **To change the look along the ribbon, use U**, not Particle Normalized Age: with **Stretch**, U goes from 0 at one end to 1 at the other, whatever the particles' ages are.
- The **Normalized Age of the card's Render Graph** is something else: there it is the place along the ribbon ([Ribbon contract](render-graph.md#ribbon-contract-direct-draw)).
- A **Point List** and a **Point History** have no particles: the ages, Particle Life, Particle Seed and Particle Param are 0. A ribbon of a Field has the ages; Particle Seed and Particle Param are 0. A ribbon over a Point Set has none of them either, but in a net each link has its own Particle Seed.
- **Particle values → Material** on the Ribbon card of a **Particle** picks which particle value feeds each **Particle Param**, as on a Sprite card. On the CPU, a Particle Param that is not linked is 0, unless a Set Material node writes its name. On the GPU, it reads the attribute with its own name and number of values, and the export tells you when there is none. The material and the Render Graph of a GPU particle's Ribbon card read at most 16 numbers of your own attributes together.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| Topology | (none) | A ◆ topology to draw instead of the Points wire. |
| Width multiplier | 1 | Multiplies every point's width. On a Direct Ribbon Renderer it can also be wired to the Direct Draw's pin for the card. |
| Tint | `[1,1,1,1]` | Multiplies every point's color (RGBA). On a Direct Ribbon Renderer it can also be wired. |
| Camera facing | on | The ribbon turns to face the camera. Turn it off to use **Fixed up**. |
| Cross ribbon (2 planes) | off | Adds a second plane at right angles, so the ribbon looks solid from the side. |
| Loop | off | Joins each strip's last point to its first, closing a ring. See [Close a ring](#loop). |
| Exposure compensation (no material) | 0 | For a ribbon without a material, in Unreal and in Unity with URP, on the CPU and on the GPU: 0 follows the camera's exposure, 1 looks the same at every exposure. See [Exposure compensation](fluid.md#exposure-compensation). |
| Fixed up | `[0,1,0]` | The direction the ribbon's width follows when Camera facing is off. |
| UV mode | Stretch | How the texture runs along the ribbon. See [UV modes](#uv-modes). |
| Repeat length | 1 | Tile and Tile (World): length of one texture repeat, in scene units. |
| Head length / Tail length | 1 / 1 | 3-Slice (Length): length of the head and the tail, in scene units. |
| Head ratio / Tail ratio | 0.25 / 0.25 | 3-Slice (Ratio): the head and the tail as a fraction of the ribbon's length (0–1 each, 1 or less together). |
| Head U end (3-Slice) | 0.25 | 3-Slice: the head uses the texture from U 0 to this value. |
| Tail U width (3-Slice) | 0.25 | 3-Slice: the tail uses the last part of the texture, from U 1 − this value to 1. Head U end and Tail U width add up to 1 or less. |

Width is the full width, in the same units as the positions. Colors are linear RGBA.

A Direct Ribbon Renderer uses the Direct Draw's **Draw Matrix**, and only that one: **one Draw Matrix per point, the drawer's**. Every point it receives (a Point List, a History, a Point Set, a Field, or a ◆ topology of a particle system) is placed by the Direct Draw's Draw Matrix exactly once, the same rule as particles, whose simulation points are placed by their own system's Draw Matrix. A ◆ topology built from a particle system reaches the Direct ribbon in that system's simulation space, without the system's Draw Matrix: to draw the ribbon where the system's sprites are, wire the same matrix to the Direct Draw. Particles emitted from **Owner Matrix** are already in the world, so a Direct Draw of their ◆ topology leaves its Draw Matrix unconnected. The Draw Matrix is also the context of the card's Render Graph. Unconnected, it is the world origin; see [Place the effect in the world](authoring.md#world-placement).

## Ribbons of GPU particles

A GPU particle's ribbon (a **Ribbon Renderer** on a **Particle** card with **Runs on: GPU**, or a Direct Ribbon Renderer that draws a GPU particle's ◆ topology) is built on the GPU, with no readback. Its Render Graph (for example an **Orientation** preset or **Ribbon Facing**) runs on the GPU for each strip point ([Ribbon contract](render-graph.md#ribbon-contract-direct-draw)). What draws it depends on the card's Material pin:

| Material pin | How the ribbon is drawn |
|---|---|
| Nothing | The built-in strip shader: white, times the point color and Tint, blended as alpha. |
| **Procedural Material** | The material runs in the strip's pixels ([what it reads](#procedural-material)). The material decides the blending (**Additive** for a glow). |
| **Engine Material** (exactly one material) | Every frame the strips are turned into triangles facing the camera (same width, facing, cross plane and UVs) and drawn with the material, like a GPU Metaball surface: each vertex has a position, a normal, the point color times Tint as its vertex color, and the ribbon UV. The material decides the blending. |

A GPU particle ribbon is as wide as its particles' Size says: Size 1 is 1 m across, as for sprites and CPU ribbons. **Up to version 2026.12.583 it was drawn twice as wide, so existing GPU ribbons are now half as wide.** To get the old look back, double the card's **Width multiplier**.

Width multiplier and Tint take wires here too, on a Direct Ribbon Renderer that draws the topology of GPU particles; the value of the frame counts for the whole ribbon. An Engine Material with more than one material slot, or anything other than an Engine or Procedural Material on the pin, stops the build with a message.

In Godot, an Engine Material for a GPU particle ribbon must be a `ShaderMaterial` whose shader includes `libera_metaball.gdshaderinc` and calls `LIBERA_METABALL_VERTEX`, as for a GPU Metaball ([Engine materials](engine-integration.md#engine-materials)); with any other material Godot draws only the color of the ribbon and warns once. Unreal and Unity take any surface material.

## UV modes

U runs along the ribbon, from its start (the oldest point, or the tail of a topology strip) to its end. V runs across it, 0 to 1.

| UV mode | U along the ribbon |
|---|---|
| Stretch | 0 to 1 over the whole length. The texture stretches as the ribbon grows. |
| Tile | Distance / **Repeat length**. The texture repeats at a fixed size. |
| Tile (World) | Like Tile, but the distance counts from where the trail was first emitted, so the texture stays where it was laid down instead of sliding with the head. |
| 3-Slice (Length) | The head (**Head length**) shows U 0 to **Head U end**, the tail (**Tail length**) shows 1 − **Tail U width** to 1, and the body between them stretches over the rest. The head and tail keep their size while the ribbon grows. |
| 3-Slice (Ratio) | Like 3-Slice (Length), but the head and the tail are **Head ratio** and **Tail ratio** of the ribbon's length. |

In 3-Slice (Length), when the head and the tail together are longer than the ribbon, both shrink in proportion. Use 3-Slice for a texture with a distinct start and end, such as a slash with a sharp tip and a soft tail.

Tile (World) is for trails: Ribbon Point History and a particle's Trail. On a line that is not a trail (a Point List or a Chain) it is the same as Tile. Stretch and 3-Slice always follow the current strip: their head and tail belong to its ends, so they slide with the trail.

Only the settings of the chosen mode can be edited; the Inspector greys out the others.

## Samples

* `CpuGlowTrails`: six glowing heads swirl and leave trails 2.5 m long, with Tile (World) UVs and a Render Graph that thins and dims each trail toward its tail; sparks fly from the heads' paths.
* `ReferenceTrail`: the same kind of trail built in the Effect Graph only, from a Ribbon Point History and a Direct Ribbon Renderer.
* `CpuRibbonFaceCamera`: 96 particles on a closed curve, joined by a Chain and drawn by three ribbon cards with **Loop** on, so the rings have no gap. Each ribbon faces another way: a point, the camera, or up.

## Lifetime

A ribbon alone does not keep an effect alive. If the effect ends when it becomes idle (**End automatically when idle**), turn that off and stop the effect yourself, or give it a duration.

## Engine setup

Bind the Engine Material on the ribbon's Material pin (and its textures) in the engine; see [engine materials](engine-integration.md#engine-materials). A Procedural Material needs no binding. Without a material, each engine draws its built-in ribbon. Use an editor and engine SDK from the same release.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
