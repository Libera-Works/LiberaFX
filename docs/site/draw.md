---
title: Renderer
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [GPU particles](gpu-particles.md) · [Direct Draw](direct-draw.md)

# Renderer

> **Audience:** Effect Artists & Designers — choose how an effect appears on screen: sprites, models, metaballs, ribbons and decals, their materials, placement, targets and order.

Everything an effect shows is drawn by a **renderer card**. The same renderers exist in three places:

| Place | Draws | Cards |
| --- | --- | --- |
| [CPU Particle](cpu-particles.md#5-renderers-choose-how-particles-look) | One item per live particle | CPU Sprite / Model / Metaball / Ribbon / Decal Renderer |
| [GPU Particle](gpu-particles.md#gpu-renderers-and-materials) | One item per live particle, simulated on the GPU | GPU Sprite / Model / Metaball / Ribbon / Decal Renderer |
| [Direct Draw](direct-draw.md) | One item, without particles | Direct Sprite / Model / Metaball / Ribbon / Decal Renderer |

Add a card with **+ Add Renderer** on the particle's Flow or the Direct Draw. One node can hold several cards, for example a model and a glow sprite at the same place.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Renderers

| Renderer | Draws | More |
| --- | --- | --- |
| **Sprite** | A flat quad, camera-facing by default | [Sprite](#sprite), [Sprite Animation](sprite-animation.md) |
| **Model** | A model: an Engine Model or a Procedural Model | [Model](#model) |
| **Metaball** | A fused surface around the particles or points | [Metaball](#metaball) |
| **Ribbon** | A strip along an ordered line of points: a trail, a rope, a beam | [Ribbon](ribbon-renderer.md) |
| **Decal** | A decal projected onto the ground and walls in a box | [Decal](decal-renderer.md) |
| **Light** | Light on the scene around each particle | [Light](light-renderer.md) |

### Sprite

A quad per particle (or one quad for a Direct Draw), drawn with the material on its Material pin. With no material, it draws a plain square in the particle's colour, blended as alpha. For a glow, wire a Procedural Material with **Additive** blending. Set **Draw scale** and **Frame blending** in the Inspector. With no material connected, **Soft distance** and **Camera fade** soften the sprite where it meets the scene or nears the camera ([soft particles](procedural-resources.md#soft-particles)).

To play a flipbook or an animation made in the Sprite editor, see [Sprite Animation](sprite-animation.md). The material plays it.

### Model

A model per particle (or one model for a Direct Draw). Wire an **Engine Model** or a **Procedural Model** to the card's Model pin. A material on its Material pin replaces the model's own materials. The Render Graph color reaches the material as per-instance custom data, so a material that reads it can tint each model.

### Metaball

Surfaces the live particles as one fused mesh built with Marching Cubes, with blended vertex colors; a Direct Draw draws one metaball. Set **Iso Level**, **Voxel Size** and **Max Grid Resolution** in the Inspector, and optionally wire a material to its Material pin.

### Ribbon and Decal

A **Ribbon** draws a ◆ topology, or the points of a Ribbon Point List or Ribbon Point History; see [Ribbon](ribbon-renderer.md). Which points join into lines is decided by the [Topology](particle-topology.md).

A **Decal** projects one decal per particle (or one for a Direct Draw) onto the surfaces in its box; it draws only under the Framebuffer. See [Decal](decal-renderer.md).

A **Light** lights the ground and walls around each particle (or one place for a Direct Draw), without shadows. See [Light](light-renderer.md).

## Materials and textures

Every card takes its material (and a Model card its model) through pins named after the card: *card name: Material* and *card name: Model*.

* A Material pin takes an **Engine Material** or a **Procedural Material**. A Decal card takes only an Engine Material made for the engine's decals.
* A Model pin takes an **Engine Model** or a **Procedural Model**.
* A card has no texture pin or texture setting: a texture reaches it only through its material.
* With a Procedural Material on a particle's card, the card's Inspector shows **Particle values → Material**, which feeds particle attributes to the material's **ParticleParam** inputs (not on Metaball cards). A Model card takes up to 12 custom values (a Float3 is three). On GPU particles you choose your attributes by name; a GPU Model card cannot take Int and UInt ones, and a GPU Ribbon card takes only `Custom0`, `Custom1` and `Custom2`.

A card with nothing on its Material pin draws the engine's built-in look: a plain square, the model's own materials, a vertex-colour surface, the default decal, or a white ribbon.

## Place each item: Render Graph

**Edit Graph** on a renderer card opens its [Render Graph](render-graph.md). It runs for each particle (or each ribbon point) and decides where, how big, in which direction and in what colour it is drawn: the default Sprite graph faces the camera, the default Model graph follows the Draw Matrix. It changes only the drawing, not the particle values.

## Where it draws: Targets

Renderer cards sit under **Target** cards. **Target: Framebuffer** draws to the screen. A Render Texture slot such as **Distortion** collects what its renderers draw for a post-process (heat haze, shock waves). See [Render Target](render-targets.md).

## Which draws first: Draw Order

Inside an effect, renderers draw in the order of the **Draw Stack**; between effects, **Sort Groups** decide. See [Draw Order](draw-order.md).

## Next steps

- [Direct Draw](direct-draw.md): draw one item without particles.
- [Render Graph](render-graph.md): per-item position, facing, size and color.
- [Node reference](node-reference.md): every renderer node and its pins.
