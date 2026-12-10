---
title: Render targets
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [GPU particles](gpu-particles.md) · [Direct Draw](direct-draw.md) · [Procedural resources](procedural-resources.md)

# Render targets

> **Audience:** Effect Artists & Designers — draw particles into a screen buffer that a post-process reads, such as heat haze and shock-wave distortion.

Every renderer draws into a **Target**. The **Framebuffer** target is the
screen you see: that is where renderers draw by default. A **Render Texture**
target is a named screen buffer of the project, a **slot**. Renderers under a
Render Texture target write their material's four numbers (R, G, B, A) into the
slot, and a post-process reads the slot and changes the picture. The default
project has one slot, **Distortion**: red and green are a screen offset, and
the distortion composite bends the image behind the particles by that offset.

The renderer itself does not change under another Target. Its Render Graph,
its geometry and its Material pin are the same; only where it draws and how it
blends come from the Target's slot.

## Target cards in the Flow

The Flow of a CPU Particle, a GPU Particle and a Direct Draw shows the
renderers under their Target cards:

```
Target: Framebuffer              (a new particle starts with this one)
  1. CPU Sprite Renderer
Target: Render Texture “Distortion”
  2. CPU Sprite Renderer
```

- Each Target card has its own **+ Add Renderer**. It offers only the
  renderers that Target can take: Sprite, Model and Ribbon under any Target,
  Metaball under the Framebuffer only.
- **+ Add Target** at the bottom adds a target: pick **Framebuffer** or a
  Render Texture slot, then the first renderer under it. A particle or Direct
  Draw has at most one Framebuffer target and one target per slot, so the menu
  lists only targets that are not there yet.
- **Remove target** removes a target with all its renderers, the Framebuffer
  included: a shock-wave particle can have only a Distortion target. A target
  also goes away when you remove its last renderer.
- A particle or Direct Draw with no targets (no renderers) draws nothing. That
  is not an error: a particle may exist only to write Fields, for example.
- The card shows the slot's blend and channel labels, so you know what each
  of R, G, B and A means there.

## Make a shock-wave distortion

1. Open **Add Node** and add **Distortion Ring (built-in)**
   (`builtin:distortion-ring`). It is a normal Procedural Material that you
   can open and edit.
2. In a CPU Particle's Flow, choose **+ Add Target** ▸ **Render Texture:
   Distortion** ▸ **CPU Sprite Renderer**.
3. Connect the Distortion Ring material to that renderer's Material pin.
4. Wire values into the material's **Radius**, **Width** and **Strength**
   pins to animate the ring, for example a curve on Radius over the particle's
   age. Lower the particle colour's alpha to fade the offset.

The ring pushes the image outwards from each quad's centre, with a smooth bump
at **Radius** (0.65 of the quad's half size) and half width **Width** (0.25).
**Strength** is the largest offset in screen UV units (0.03 = 3% of the
screen). The material writes the offset times the particle colour's alpha into
R and G; B and A are 0.

The same steps work under a GPU Particle (**GPU Sprite Renderer**) and a
Direct Draw (**Direct Sprite Renderer**). A Direct Draw with one sprite and the
ring material is a single shock wave placed by its Draw Matrix.

## Material output under a Render Texture

Whatever the Target, a renderer writes its material's RGBA. Nothing on the
renderer card sets a strength.

- **Procedural Material:** open it and select the **Result** card. Turn on
  **Map R, G, B, A separately (render targets)** and pick a source for each
  channel: an operation's X, Y, Z or W value, or a **Constant**. Values may be
  negative; a signed slot such as Distortion stores them as they are. With the
  option off, the material writes its colour (the Framebuffer behaviour). See
  [Procedural resources](procedural-resources.md#map-the-rgba-output).
- **Engine Material:** whatever the material outputs. Engines start drawing
  Engine Materials into Render Texture targets in a later phase (see below).

## Render target slots (project settings)

Open **Settings** ▸ **Render Targets**. The list belongs to the active team
project and holds at most 8 slots. **Restore defaults** brings back the
Distortion slot; **Save slots** applies the list.

| Setting | Meaning |
| --- | --- |
| Name | Shown on Target cards and in + Add Target. Starts with a letter; letters, digits and `_`. |
| R, G, B, A | A label and **signed** (on) or 0..1 for each channel. This is guidance for material authors. |
| Blend | **Add**, **Max** or **Alpha**. Add and Max do not depend on draw order; Alpha does. |
| Clear | The value each view starts from (`r, g, b, a`). |
| Depth test | Fragments behind the scene are discarded, so the effect sits in the world. |
| Consumer | The post-process that reads the slot, for example `builtin:distortion-composite`, or none. |

The game owns the textures, not the effect: it registers one texture per slot
name and picks the format and size (RG8, RG16F, half size). A slot without a
texture is skipped: its renderers and its consumer do nothing in that view.
This is not an error.

If a renderer names a slot that the project does not define (for example after
you rename or remove the slot), the effect does not compile until you fix the
renderer or add the slot back.

## In packages

Every renderer entry in a compiled package carries its target:
`{"kind": "framebuffer"}` or `{"kind": "renderTexture", "slot": "Distortion"}`
(CPU particle draws, Direct Draw items and GPU renderer bindings). The package
also lists the slot names its renderers use (`renderTargetSlots`). See
[SDK and runtime reference](engine-integration.md#post-process).

## Engine support

The editor, the compiler and the packages support render targets now. The
engines do not draw into slots yet. Until they do, Unreal ignores the Target
and draws renderers under a Render Texture target into the screen like any
other. Godot and Unity skip those renderers: they are not drawn, and the log
names the slot once per package. Unreal comes first, then Godot and Unity. See
[Engine differences](engine-differences.md).

## Next steps

- [Procedural resources](procedural-resources.md): edit the Distortion Ring
  material and map its output.
- [Render Graph](render-graph.md): place and size the quads that draw the
  ring.
