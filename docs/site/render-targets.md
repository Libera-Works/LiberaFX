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
  renderers that Target can take. Sprite, Model, Metaball and Ribbon cards go
  under any Target.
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
- A renderer under a Render Texture target can override the slot's blend:
  **Slot blend** in the Inspector (Advanced) is **Slot's blend** by default,
  or Add, Max, Alpha or Multiply. Under the Framebuffer the setting is
  disabled and the renderer's own blend applies.

## Fade a slot over time

A slot cleared every frame shows only this frame's draws. To leave fading
trails, set the slot's **Clear** to **InUse** and draw a quad that covers the
view first, with **Slot blend: Multiply**. Its material outputs the factor
`exp(−rate × Δt)`, computed in the Effect Graph from Delta Time and fed through
a Material pin, so the fade does not depend on the frame rate. Put the factor
in every channel for premultiplied colour, or in alpha only.

The [DistortionTrailFade sample](#samples) is this recipe on the Distortion
slot. Its fade quad is a Direct Draw whose Render Graph puts the sprite just
past the camera's near plane (Render View: Forward × twice the near distance)
and makes it large enough to cover the view. It also shows how to keep the
trail's strength independent of the frame rate: what draws into the slot
every frame adds its value times `1 − factor`.

**Clear** belongs to the slot, not to the effect: while the slot is InUse,
every effect that draws into it keeps its old content too. Without a fade
quad, Add draws pile up frame after frame. Keep fading effects in a slot of
their own, or make sure a fade quad draws whenever the slot is in use.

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

## Samples

Two bundled samples in `Assets/Samples` draw into the default Distortion slot.
Open them with **File → Open**, or ask an AI client for
`libera_create_particle_sample` with the style name.

| Sample | What it shows |
| --- | --- |
| `DistortionShockwave.lfxproj` | A CPU Particle spawns one quad every two seconds under **Render Texture: Distortion**, with the Distortion Ring material. Its Render Graph grows the quad from 0.5 m to 6.5 m and lowers the colour's alpha from 1 to 0 over the 1.2 s life, so the ring widens and fades. |
| `DistortionTrailFade.lfxproj` | A Direct Draw quad orbits the owner and draws the ring into the slot every frame. A second Direct Draw, **Fade quad**, covers the view and draws first in the slot with **Slot blend: Multiply**; its Procedural Material outputs `exp(−1.5 × Δt)` in R, G, B and A, from Delta Time through the material's pins. The trail's Strength pin gets `0.05 × (1 − factor)`. |

The trail needs the Distortion slot's **Clear** set to **InUse**. A sample
cannot change the project's slots, so do it yourself: in the editor
**Settings** ▸ **Render Targets**, and in the engine the slot list it reads
(Unreal **Slot Definitions**, Unity `SetSlotDefinitions`, Godot
`set_slot_definitions`), with `"clearMode": "InUse"` on the Distortion slot.
With the default **EveryFrame**, the slot is cleared every frame and only a
faint haze follows the quad. See the warning about InUse
[above](#fade-a-slot-over-time).

## Material output under a Render Texture

Whatever the Target, a renderer writes its material's RGBA. Nothing on the
renderer card sets a strength.

- **Procedural Material:** open it and select the **Result** card. Turn on
  **Map R, G, B, A separately (render targets)** and pick a source for each
  channel: an operation's X, Y, Z or W value, or a **Constant**. Values may be
  negative; a signed slot such as Distortion stores them as they are. With the
  option off, the material writes its colour (the Framebuffer behaviour). See
  [Procedural resources](procedural-resources.md#map-the-rgba-output).
- **Engine Material:** whatever the material outputs. Godot and Unreal draw
  Engine Materials into Render Texture targets (in Unreal: emissive to R, G, B,
  opacity to A, unlit or translucent materials only); Unity does so as
  described below.
- **Default sprite material:** the particle's colour (RGBA).

## Render target slots (project settings)

Open **Settings** ▸ **Render Targets**. The list belongs to the active team
project and holds at most 8 slots. **Restore defaults** brings back the
Distortion slot; **Save slots** applies the list.

| Setting | Meaning |
| --- | --- |
| Name | Shown on Target cards and in + Add Target. Starts with a letter; letters, digits and `_`. |
| R, G, B, A | A label and **signed** (on) or 0..1 for each channel. This is guidance for material authors. |
| Blend | **Add**, **Max**, **Alpha** or **Multiply** (destination × source). Add and Max do not depend on draw order; Alpha and Multiply do. A renderer may override it (Slot blend). |
| Clear RGBA | The value the slot is cleared to (`r, g, b, a`). |
| Clear | **EveryFrame** (default): cleared at the start of every view. **InUse**: kept between frames while any effect draws into the slot; when none does, cleared and its consumer stopped. |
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
`{"kind": "framebuffer"}` or `{"kind": "renderTexture", "slot": "Distortion"}`,
plus `"blend"` when the renderer overrides the slot's blend
(CPU particle draws, Direct Draw items and GPU renderer bindings). The package
also lists the slot names its renderers use (`renderTargetSlots`). See
[SDK and runtime reference](engine-integration.md#post-process).

## Engine support

**Unreal** draws into slots: CPU, GPU and Direct Sprite Renderers with a
Procedural Material or the default sprite material, Model and Metaball
Renderers (CPU, GPU, Direct), CPU and Direct Ribbons, and sprites with an
Engine Material.
Each view clears the slot, draws its renderers in `target.order` with the
slot's blend (or each renderer's override, Multiply included) and depth test
after translucency, then runs the slot's consumer (the Distortion composite
bends the image). A renderer under a Render Texture target never draws into
the screen, shadows or reflections. Meshes write their material's emissive
colour to R, G, B and its opacity to A, so the material must be **unlit or
translucent**; a lit opaque material (an engine mesh's default material, for
example) draws nothing into the slot and the log says so once. The built-in
metaball surface is unlit, so it draws its colour. Ribbons of a
GPU particle are skipped under a Render Texture target for now (logged once).
**InUse** slots keep each view's content while any renderer draws into them;
when none does, the slot is cleared once and its consumer stops.

**Godot** draws the same sprites into slots (CPU, GPU and Direct, Procedural
Material or default sprite material) after transparency, with the slot's
blend or the renderer's override, the depth test, and the renderers' order
within the slot. **InUse** slots keep their content while any effect draws
into them and are cleared once when none does. The Distortion composite needs
the Forward+ renderer; on Mobile the slots are drawn but the composite is
skipped with a warning.

Godot also draws **Model**, **Metaball** and **Ribbon** renderers (CPU, GPU
and Direct) and sprites with an **Engine Material** into slots. They draw with their own
Godot materials through a *layer view*: for each camera and slot, Godot renders
them on the slot's visibility layer, with the camera's view, on a black,
transparent background, before the main view. The slot then gets that layer
with the slot's blend (or the override of the first such renderer), at that
renderer's place in the slot's order. Limits:

- The renderers' own material blend combines them within the layer; the slot's
  blend applies once, to the whole layer. Texels the layer does not touch
  leave the slot as it is.
- Use unshaded materials for slot data. Lit materials get the scene's lights
  but no ambient light. The built-in metaball surface is lit, so without a
  light it writes black (zero) into the slot: give a Metaball card a
  material for slot data.
- The depth test uses the main view's depth of the previous frame and needs
  Forward+. Materials that turn off the depth test ignore it. Signed values
  (a negative R or G) also need Forward+.
- The slots use visibility layers 21 to 28 (layer 21 is the first slot). Keep
  those layers out of your cameras' cull masks; Godot's default mask (layers
  1 to 20) already does.
- Each camera and slot with such renderers costs one more scene pass.

**Unity** draws the same sprites into slots in the built-in pipeline and in
URP (add `LiberaFxPostProcessFeature` to the URP renderer). Each camera gets
its own slot textures; sprites draw after the transparents in `target.order`,
with the slot's blend or the renderer's override, depth-tested against the
camera depth texture, and the Distortion composite reads the camera's
Distortion slot. **InUse** slots keep their content while something draws
into them and start cleared after a frame without draws. Model, Ribbon and
Metaball renderers and Engine Material sprites draw into the slot too, with
their own material: the slot's blend is set on a copy of the material (the
game's material is never changed) through its blend properties
(`_BlendOp`, `_SrcBlend`, `_DstBlend` and their `_Libera`/alpha variants), so
a shader with a fixed blend keeps its own, and Max needs a `_BlendOp`
property. These draws test against a slot depth buffer filled from the camera
depth (cleared when the slot does not depth-test) using the shader's own
ZTest.

See [Engine differences](engine-differences.md).

### Slots in Unity

The package ships the default slot list (`Runtime/Resources/LiberaRenderTargets.json`).
`LiberaFxRenderTargetSlots` holds the runtime API:
`SetSlotDefinitions(json)` replaces the slot list,
`AutoCreateDefaultSlots` (on by default) binds every slot to a runtime-owned
texture (RG16F up to two used channels, else RGBA16F),
`RegisterRenderTargetFormat(slot, format, scale)` picks a format and
resolution scale, `RegisterRenderTarget(slot, texture)` copies the slot into
your texture each frame, `UnregisterRenderTarget(slot)` stops drawing it,
`GetSlotTexture(camera, slot)` returns a camera's slot texture, and
`GetUnboundSlotsInUse()` lists slots that renderers use but nothing binds.

### Slots in Unreal

The plugin ships the default slot list (`Resources/RenderTargets.json`, the
same Distortion slot as the editor). **Project Settings** ▸ **Plugins** ▸
**Libera Render Targets** has two settings:

- **Slot Definitions:** your project's slot list, when it differs from the
  defaults. Point it at a `RenderTargets.json` or at a slot array as the
  editor's team project stores it.
- **Auto Create Default Slots** (on by default): each world binds every slot
  to a texture of the view's size (RG16F when the slot uses only R and G,
  otherwise RGBA16F). This suits samples and prototypes. Turn it off to bind
  slots yourself.

Bind slots with the world subsystem **Libera Render Target Subsystem**
(Blueprint or C++):

- `RegisterRenderTargetFormat(Slot, Format, ResolutionScale)`: a texture per
  view from the render target pool (RG16F, RGBA16F or RGBA8; 0.0625 to 1 of
  the view's size).
- `RegisterRenderTarget(Slot, Texture)`: your own `TextureRenderTarget2D`.
  Each view draws the slot at the view's size and copies it into the texture,
  so your materials can read it. With several views it holds the last one.
- `UnregisterRenderTarget(Slot)`: the slot is skipped.
- `IsRenderTargetBound`, `GetSlotNames`, and `GetUnboundSlotsInUse` (slots
  that playing effects draw into but nothing is bound to).

### Slots in Godot

The GDExtension carries the default slot list (the same Distortion slot as
the editor). A player whose renderers draw into a slot puts the Libera post
process effect on the compositor of the camera that draws it, so you need no
setup for samples. Bind slots with the static methods of
**LiberaRenderTargets** (from GDScript:
`ClassDB.class_call_static("LiberaRenderTargets", ...)`):

- `set_slot_definitions(json)`: your project's slot list (a
  `RenderTargets.json` or the team project's slot array).
- `set_auto_create_default_slots(enabled)` (on by default): every slot is
  bound to a texture of each view's size (RG16F when the slot uses only R and
  G, otherwise RGBA16F).
- `register_render_target_format(slot, format, resolution_scale)`: a texture
  per view, `FORMAT_RG16F`, `FORMAT_RGBA16F` or `FORMAT_RGBA8`, 0.0625 to 1 of
  the view's size.
- `register_render_target(slot, rid)`: your own RenderingDevice texture
  (sampling and colour attachment usage). It is drawn at its own size; with
  several cameras it holds the last view.
- `unregister_render_target(slot)`: the slot is skipped.
- `is_render_target_bound`, `get_slot_names`, and `get_unbound_slots_in_use`.

## Next steps

- [Procedural resources](procedural-resources.md): edit the Distortion Ring
  material and map its output.
- [Render Graph](render-graph.md): place and size the quads that draw the
  ring.
