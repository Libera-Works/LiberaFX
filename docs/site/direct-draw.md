---
title: Direct Draw
---

[Home](index.md) · [Render Graph](render-graph.md) · [Procedural resources](procedural-resources.md)

# Direct Draw

> **Audience:** Effect Artists & Designers — place a single item at a **Draw Matrix** without a particle emitter.

Not everything in an effect is a swarm of particles. A shockwave ring, a beam, a slash mesh, a glowing core or a planet is **one** thing placed somewhere. **Direct Draw** draws exactly that: one item at its **Draw Matrix**, with no emission and no simulation. You will place one, choose what it draws, move it with a matrix and animate it in its Render Graph.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## What Direct Draw is

A Direct Draw holds **renderer cards**, the same renderers a **Particle** card uses:

| Card | Draws | Pins it adds to the Direct Draw |
| --- | --- | --- |
| **Direct Sprite Renderer** | A flat quad (camera-facing by default) | **Material** |
| **Direct Model Renderer** | A model: an **Engine Model** or a **Procedural Model** | **Model**, **Material** |
| **Direct Metaball Renderer** | A fused 3D Marching Cubes metaball surface | **Material** |
| **Direct Decal Renderer** | A decal projected onto the ground and walls in a box ([Decal renderer](decal-renderer.md)) | **Material** |
| **Direct Light Renderer** | A light on the scene around it, without shadows ([Light renderer](light-renderer.md)) | — |
| **Direct Radial Blur Renderer** | A radial blur of the view around it ([Radial Blur](draw.md#radial-blur)) | — |
| **Direct Ribbon Renderer** | A ribbon through a list of points, or along a ◆ topology ([Ribbon renderer](ribbon-renderer.md)) | **Points**, **Material** |

Each pin is named after its card (*card name: Material*). Every Material pin takes an **Engine Material** or a **Procedural Material** (a Decal card only an Engine Material made for decals), and the Model pin an **Engine Model** or a **Procedural Model**. Both kinds of material go on both kinds of model. A Procedural Material draws every slot of an Engine Model; a Procedural Model has one slot, 0. Cards have no texture pins or texture settings: a texture reaches a renderer only through its material. A card with nothing on its Material pin draws the engine's built-in look (a plain square, the model's own materials, a vertex-colour surface, the default decal, or a white ribbon).

Every card has its own [Render Graph](render-graph.md), which decides where, how big and in what colour the item is drawn. One Direct Draw can hold several cards, for example a model and a glow sprite at the same place.

A Direct Draw has no lifetime of its own: it lasts as long as its scope, and can also be published to a [World Field](fields.md).

## 1. Draw a model (5 minutes)

The bundled `ProceduralShockwave.lfxproj` is a finished example: a **Procedural Model**, a **Procedural Texture** and a **Procedural Material** wired into one Direct Draw, with a **Transform** on its Draw Matrix that makes the ring grow; **Owner Matrix** is the Transform's Parent. To build one yourself:

1. Right-click the Effect Graph and choose **New Direct Draw**. It starts with a **Direct Sprite Renderer** card.
2. Double-click the Direct Draw to open its cards. Use **+ Add Renderer** to add a **Direct Model Renderer**, and **Remove** on the sprite card if you do not need it.
3. Back in the Effect Graph the Direct Draw now has a **Model** and a **Material** pin. Connect a model:
   * a **Procedural Model** (no engine asset needed; see [Procedural resources](procedural-resources.md)), or
   * an **Engine Model**: select it, then drag a model from **Window → Content** (*Connected engine assets*) onto it or assign it in the Inspector. Its material slots and their parameters then show in the Inspector. Listing engine assets needs a connected engine.
4. Connect a material to **Material**: a **Procedural Material** or an **Engine Material** (assigned the same way). Renderers take textures only through a material.
5. Connect **Owner Matrix** to **Draw Matrix** so the model follows the object that plays the effect. Unconnected, the Draw Matrix is the world origin.
6. Play the preview in a connected engine viewer.

## 2. Place and move it

![Direct Draw overview: Draw Matrix, Direct Draw node, Renderer Cards, and Parent x Local matrix multiply](images/diagrams/direct-draw-overview.png)

The item sits at the origin of the **Draw Matrix**. Build that matrix with the matrix nodes (**Transform**, **Matrix Multiply**, **Owner Matrix**, …) and drive them with **Time** or other values to move it.

<a id="between-two-points"></a>**Between two points** (beams, lasers, lightning): **Transform Between Points** turns **Start** and **End** into a Draw Matrix at the midpoint (or at Start), with its **Length axis** (Y by default) along End − Start and scaled to the distance, and the other two axes scaled by **Width**. A mesh 1 m long along that axis, such as a procedural Cylinder with a centre pivot, then always reaches from one point to the other. For a beam of light, take a ribbon from (0, 0, 0) to (1, 0, 0) with the material [Glowing Line](procedural-resources.md#glowing-line), Length axis X and Pivot Start. The axis after the Length axis (Z for Y) leans toward **Up**; when Up is parallel to the beam, +Z (then +X) is used. When Start and End are the same point it has no rotation and Length 0. It also outputs **Length** and **Direction**. `ReferenceBeam.lfxproj` draws a beam between two moving points built with **Compose Vector3**, with particles at both ends.

Because LIBERA FX separates calculation/scope from rendering, parent-child motion is built explicitly by wiring matrices, not by nesting nodes in a hierarchy. The easiest way is a chain of **Transform** nodes: wire the parent's matrix into a Transform's **Parent** pin and type the child's **Position**, **Rotation** (degrees) and **Scale**; the result is `Parent × Local`. The bundled `SolarSystem.lfxproj` is made this way: Sun → each planet's orbit (rotation driven by **Time**) → its frame (moved out by the radius) → its body (spin and size). The Moon's orbit hangs off Earth's frame. So does the night side of each planet: a frame turns with its orbit but does not spin, so the dark side stays away from the Sun. The node menu also finds Transform by **Make Transform**, **TRS** or **SRT**.

* **Order matters:** `Parent × Local` moves and rotates the child inside the parent's space (a moon orbiting a moving planet). Swapping them (`Local × Parent` with **Matrix Multiply**) gives a completely different result. Use **Matrix Multiply** when both sides are already matrices (for example two Owner Matrices).
* On a **Transform** node, the **Order** dropdown (default `TRS = T * R * S`) also specifies matrix multiplication order, applied right-to-left (Scale, then Rotation, then Translation).
* **Compose Matrix** sets all four rows by hand; it is for values that already come as rows, not for placing things.

* A **model** turns and scales with the Draw Matrix: its default Render Graph takes the model axes from the Draw Matrix (**Render Context → Orient Axes → X/Y/Z Axis**, with the identity Orientation). A scale of 0 makes it disappear, so it can shrink away.
* A **sprite** faces the camera and is 1 × 1 m by default (times **Draw scale**). Change **Size**, **Right** and **Up** in its Render Graph for another size or a fixed orientation. The scale of the Draw Matrix multiplies that size, whichever way the sprite faces: the X axis its width, the Y axis its height; Z has no effect. A scale of 0 makes it disappear.
* A **metaball** takes the **Radius** of its Render Graph times the longest of the three axes of the Draw Matrix: it has one radius, so it disappears when all three are 0. A [box, capsule or ring](render-graph.md#metaball-shapes) takes its **Size** times the lengths of its axes, as a model, and its **Melt Width** as a Radius. A metaball smaller than its **Voxel Size** may not be drawn.
* For sprites and metaballs a negative scale gives the same size as the positive one and does not mirror the picture. The owner's scale counts too when an **Owner Matrix** is wired into the Draw Matrix. In a **Particle** card the Draw Matrix instead spaces the particles and leaves the size of sprites and metaballs alone ([Units](engine-differences.md#units)).
* A **ribbon** runs through the points wired to **Points** (a **Ribbon Point List** or **Ribbon Point History**); see [Ribbon](ribbon-renderer.md). Its Render Graph places each point ([Ribbon contract](render-graph.md#ribbon-contract-direct-draw)), and the Direct Draw's Draw Matrix applies to it once. It is the only Draw Matrix on those points: a ◆ topology of a particle system arrives without that system's Draw Matrix ([Ribbon](ribbon-renderer.md)).

## 3. Animate it in the Render Graph

Open a card's Render Graph with **Edit Graph** on the card. **Render Particle → Age** is the time since the Direct Draw started (the effect, or the Spawnable instance it is in). Use it for fades, pulses and growth, for example:

`Age → Divide (by the fade time) → Clamp → 1 − x → Color alpha`

Do not use **Normalized Age** or **Life** here: the item's life is practically endless, so Normalized Age stays at 0.

A Render Graph has no inputs from the Effect Graph. To drive the item from graph values, animate its Draw Matrix (position, rotation, scale); inside the Render Graph use **Age** or **Time**. Both are the seconds since the effect, or the Spawnable instance the Direct Draw is in, started.

## Settings and connections

* **Target**: the Direct Draw's cards sit under Target cards like a particle's. Put a **Direct Sprite Renderer** under a Render Texture slot with **+ Add Target** to write its material's RGBA there, for example the **Distortion Ring (built-in)** material for one shock wave. See [Render Target](render-targets.md).
* **Write to World Field**: publish the item to the World Field when the effect is tagged (off by default). See [World Fields](fields.md).
* **Sprite animation**: apply a cell animation from the **Sprite Animation** editor to the Direct Draw; with nothing selected, the editor adds a new Direct Draw. See [Sprite Animation](sprite-animation.md).
* **Ribbon of a Point Set**: a **Direct Ribbon Renderer** can draw a World Topology built from a [Point Set](point-sets.md#rings-without-particles) with no particle system beside it. The topology is built once while the set does not change; the Draw Matrix places it, so several Direct Draws can draw the same ◆ name at different sizes and speeds (`DirectPointSetRings.lfxproj`).
* **Model colour**: the Render Graph's Color reaches the model's material as per-instance custom data; a material that does not read it ignores it ([Model contract](render-graph.md#model-contract)).
* **Engine assets in a game**: the engine must have the model, material and texture bound under the names the effect uses; a missing or incompatible material stops the draw with an error instead of showing a placeholder. See [Engine materials](engine-integration.md#engine-materials) and [Connect and deliver](production-workflow.md).

## Limits

* A Direct Draw holds only renderer cards, their Material/Model inputs and comments. It has no Emission, Spawn or Update; use a **Particle** card ([CPU](cpu-particles.md) or [GPU](gpu-particles.md)) for many items.
* The item has no lifetime of its own; it is drawn while its scope runs and follows that scope's end. A Spawnable instance ends at its **Life Time** and takes its Direct Draws with it. At the root, Direct Draws never keep the effect alive: with **End automatically when idle** the effect ends once its particles and Spawnables are done, and Finish (once nothing else is left) or Stop removes the items ([How an effect ends](signals-and-lifecycle.md#how-an-effect-ends)). An effect whose root holds only Direct Draws has nothing that ends by itself, so it has no end of its own: it stays until the game stops it, even with **End automatically when idle** on. To make an item vanish earlier, fade it out in its Render Graph or put it in a Spawnable Group with a **Life Time**.
* It can sit at the root, in Graph Groups and in Spawnable Groups, but not inside a particle stage.
* For binding meshes and textures via game code, see [SDK and runtime reference](engine-integration.md).

## Next steps

* [Render Graph](render-graph.md): every context node and renderer contract.
* [Procedural resources](procedural-resources.md): make the model, texture and material in the editor.
* [Graph Groups and Spawnable Groups](groups.md): spawn a Direct Draw per hit.
