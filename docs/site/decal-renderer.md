---
title: Decal
---

[Home](index.md) · [Editor reference](editor-reference.md)

# Decal

> **Audience:** Effect Artists & Designers — put scorch marks, footprints, magic circles and splats on the ground and walls.

A **Decal renderer** projects a material onto the surfaces inside a box: the ground, walls and props, whatever their shape. It is a renderer card, like Sprite and Model, in two places:

* **Decal Renderer** in a **Particle** card (CPU or GPU): one decal for each live particle, for example a scorch mark where each spark lands. See [Particles](cpu-particles.md) and [GPU particles](#gpu-particles) below.
* **Direct Decal Renderer** in a [Direct Draw](direct-draw.md): one decal, for example the scorch mark under an explosion or the glow under a magic circle.

The engine draws the decal with its own decals: a deferred decal in Unreal Engine, a URP Decal Projector in Unity and a Decal in Godot.

Today the renderer uses each engine's own decal. More methods — a LIBERA FX screen-space decal (also for Unity's built-in pipeline) and mesh decals — are planned (#173).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Put a decal on the ground

1. Add a **Direct Draw** and give it a **Direct Decal Renderer** card (+ Add Renderer).
2. Open the card's Render Graph and set **Size** (metres): width, depth and length of the box. A flat mark on the ground needs a box a little deeper than the bumps it covers, for example `[4, 1, 4]`.
3. Wire a **Draw Matrix** to place it, or leave it unconnected to draw at the effect's origin.
4. Connect an **Engine Material** to the Direct Draw's Material pin for the card, or leave it empty for the engine's default decal look (below).
5. Fade it out with the Render Graph's **Color** alpha, for example by the particle's age.

Without an Engine Material a decal is a plain square. For a mark with a soft or torn edge and no Engine Material, use a flat Procedural Model with a Procedural Material a little above flat ground instead: the scorch mark of the reference sample **ReferenceExplosion** and the glow of **ReferenceMagicCircle** are made this way. It does not follow bumps, as a decal does. **GpuDecalLights** is a bundled sample with real decals.

## The box

The Render Graph ([Decal contract](render-graph.md#decal-contract)) places one box for each particle:

| Output | Type | Default | Meaning |
| --- | --- | --- | --- |
| Position | Position | the particle's position | Centre of the box. |
| X Axis, Y Axis, Z Axis | Direction | X, Y, Z | The box's axes. The decal projects along **−Y Axis**: Y Axis is the normal of the surface it lands on, so the default box lies on the ground. |
| Size | Vector3 | `[1, 0.5, 1]` | Width (X), projection depth (Y) and length (Z) in metres. |
| Color | Color | the particle's color | Tints the decal. Without a material it is the color of a surface, and a value above 1 counts as 1. A material gets the full value, so that an emissive one can glow. Its alpha fades it out. In Unity an Engine Material receives the tint only through a Color property named `_LiberaDecalColor` ([Engine differences](engine-differences.md#notes)). |

The material's picture lies the same way in every engine: its **right side points along X Axis** and its **top along Z Axis**. With the default axes, seen from above, right is +X and top is +Z. An owner or a Draw Matrix with a negative scale mirrors the picture, as it mirrors a model. To turn a mark, turn X Axis and Z Axis together; a Direct Draw can also turn it with its Draw Matrix. A footprint whose toes are at the top of the picture walks along Z Axis. On a box that is not square, the picture's width follows Size X and its height Size Z.

X Axis, Y Axis and Z Axis are directions of the **world**, not of the object that plays the effect. Fixed values therefore stay as they are when that object turns. In the card's default Render Graph the axes come from the **Draw Matrix**, so a matrix with a rotation there turns the box.

<a id="one-camera"></a>

A decal is one object in the scene, and every camera shows the same one. If its Render Graph reads the camera (**Render View**, **Facing** a camera), the decal follows **one camera**: the one that [Render View](render-graph.md#engine-support) uses for decals. With one camera on screen nothing is special. In split screen, or with a second camera that draws the effect, every camera shows the decal as placed for that one camera. The card shows a note about it, and the game logs a warning once when more than one camera draws such a decal.

The [Render View](render-graph.md#render-view) of the effect decides where its decals show in Godot only. In Unity and Unreal Engine a decal belongs to the scene, and no camera can leave it out.

The decal covers every surface inside the box. Make the box only as deep as needed, so it does not reach a floor below or a ceiling above.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| Max angle | 180 | Surfaces whose normal is further than this many degrees from the box's Y Axis get no decal. 180 projects on everything in the box; around 60 keeps a ground decal off walls. Must be more than 0 and at most 180. It works in Godot below 90, and in Unity, where the graph of an Engine Material needs **Angle Fade** on; Unreal Engine has none ([Engine differences](engine-differences.md#notes)). |

## Material

The Material pin takes an **Engine Material** made for the engine's decals: a Deferred Decal material in Unreal Engine, a material with a URP Decal shader (for example **Shader Graphs/Decal**) in Unity, or a StandardMaterial3D whose albedo, normal and emission textures the Godot decal uses. A **Procedural Material** cannot draw a decal; the compiler rejects it, and particle material links too.

A texture of the material can come from a [Fluid 2D](fluid.md), for example for a burning puddle on the ground. Not every engine can show it; see [Engine differences](engine-differences.md#renderers).

Without a material, the whole decal box is filled with the Color; its alpha fades it. In Unity this needs no setup for an exported game: the shader comes with the LIBERA FX package.

A decal is equally strong at every height inside its box, with a material too: Godot's own fade towards the top and bottom of a Decal is off.

A decal draws into the scene only, not into a [Render Texture target](render-targets.md).

## Decals on top of each other {#order}

Where two decals cover one surface, the one with the higher **Global Order** is on top, and with the same Global Order the one that the [Draw Stack](draw-order.md) has last. Unlike for the other renderers, the distance to the camera does not count, and it holds between two effects too. Decals of one card have no fixed order among themselves.

* The engine's own decals have the order 0, which is that of the first place in the Draw Stack with Global Order 0. A negative Global Order puts a decal under them.
* In Unity the order of LIBERA FX is added to the **Draw Order** of the material. A material whose shader has no such property keeps its place. In the first picture that shows a decal, Unity does not know its order yet.
* Godot's **Mobile** and **Compatibility** renderers know no order for decals: they draw the decals of a mesh in the order in which they reached it.

## Engines

Some settings do not exist in every engine; see [Engine differences](engine-differences.md#notes). The Unity built-in render pipeline has no decals: a Decal renderer draws nothing there and logs a warning once.

### Godot: 8 decals on one mesh in Mobile and Compatibility {#eight-decals}

Godot's **Mobile** and **Compatibility** renderers draw at most **8 decals on one mesh**. The others are missing. While that happens, LIBERA FX writes one warning into the log, which names the first such mesh; it looks once a second and counts only meshes that a decal of an effect touches. Forward+ has no such limit for one mesh. This is a [rule of Godot](https://docs.godotengine.org/en/stable/tutorials/3d/using_decals.html#limitations) and counts the decals of all effects and of the scene together.

What helps:

* **Split a large floor** into several meshes. Each piece shows 8 decals of its own. A decal that touches two pieces counts for both, so make the pieces about as large as the area that 4 to 6 decals cover.
* **Use fewer, larger decals**, or a flat Procedural Model a little above the ground.
* In Compatibility one view shows at most 64 decals. The project setting **Rendering → Limits → OpenGL → Max Decals** changes it.

For example the 40 decals of **GpuDecalLights** in the Mobile renderer:

| Floor of 10 × 10 m | Decals that show |
| --- | --- |
| One mesh | 8 |
| 2 × 2 meshes | 32 |
| 4 × 4 meshes | 39, a few of them cut off at the edge of a mesh |
| 8 × 8 meshes | 40 |

## GPU particles

When **Runs on** is **GPU**, the **Decal Renderer** card works like on the CPU: the same box, Max angle and Material rules. The GPU runs its Render Graph, then the engine reads the boxes back to the CPU and places its decals there, because engine decals are CPU objects. So:

* The decals follow the particles **a few frames late** (usually 2–3). The read-back never waits: when the GPU is busy, the decals keep last frame's place for one more frame.
* The readback copies one row of floats per particle slot every frame, so keep the Particle capacity to what you need.
* The sample **GpuDecalLights** makes a floor of 40 lights: each GPU particle is a square on the ground, and rings of light run outward over them. In Godot's Mobile renderer a floor of one mesh shows only 8 of them ([Engines](#eight-decals)).

## Cost

Every decal is one engine decal, so a particle **Decal Renderer** is limited to 65,536 particles, and a few hundred decals is a sensible budget. Godot's Mobile and Compatibility renderers show [8 on one mesh](#eight-decals). Large boxes that overlap a lot of the screen cost the most.
