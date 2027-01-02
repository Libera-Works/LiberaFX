---
title: Render Target
---

[Home](index.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Direct Draw](direct-draw.md) · [Procedural resources](procedural-resources.md)

# Render Target

> **Audience:** Effect Artists & Designers — draw particles into a screen buffer that a post-process reads, such as heat haze and shock-wave distortion.

Bend what is behind an effect: air that shimmers over a fire, or a ring that runs through the picture after a blast. The particles themselves are not seen; you see how they shift the background.

You choose this with the **Target** above a renderer. Under **Framebuffer**, the usual one, the renderer draws to the screen. Under **Distortion** it shifts the picture: the red of its material moves it sideways, and the green up and down. Motion, shape and Material pin of the renderer stay the same.

The picture moves only when a [Post Process Controller](engine-integration.md#post-process-controller) stands in the scene.

**Distortion** is the first of the project's **slots**. A slot keeps the four numbers of a material (R, G, B, A) for an effect on the whole screen. A project can have [slots of its own](#render-target-slots-project-settings).

## Target cards in the Flow

The Flow of a **Particle** card (CPU or GPU) and a **Direct Draw** shows the
renderers under their Target cards. A new particle starts with
**Target: Framebuffer**. The `DistortionShockwave` sample's *Shock wave*
particle has only **Target: Render Texture “Distortion”**, so its sprite draws
into the slot and not on screen:

[![The Flow of the Shock wave particle: Emission, Spawn, Update and Connect, then Target: Render Texture “Distortion” with a Sprite Renderer, + Add Renderer and + Add Target](images/editor/render-targets-flow-en.png)](images/editor/render-targets-flow-en.png)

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
2. In a **Particle** card's Flow, choose **+ Add Target** ▸ **Render Texture:
   Distortion** ▸ **Sprite Renderer**.
3. Connect the Distortion Ring material to that renderer's Material pin.
4. Wire values into the material's **Radius**, **Width** and **Strength**
   pins to animate the ring, for example a curve on Radius over the particle's
   age. Lower the particle colour's alpha to fade the offset.

The ring pushes the image outwards from each quad's centre, with a smooth bump
at **Radius** (0.65 of the quad's half size) and half width **Width** (0.25).
**Strength** is the largest offset in screen UV units (0.03 = 3% of the
screen). The material writes the offset times the particle colour's alpha into
R and G; B and A are 0.

A material of your own can write offsets too. **R** moves what is behind to the
right and **G** moves it down, in every engine; negative values move it to the
left and up. A slot with the blend **Add** takes R and G as they are and does
not multiply them by the alpha, so multiply them by your fade in the material.

The same steps work whether **Runs on** is **CPU** or **GPU**, and on a
**Direct Draw** (**Direct Sprite Renderer**). A Direct Draw with one sprite and the
ring material is a single shock wave placed by its Draw Matrix.

### Keep what is in front as it is {#in-front}

The slot is read after everything is drawn, so a distortion also bends the text or the sparks in front of it. To keep them as they are, let them say
"in front" in the slot's **B**:

1. Under **Settings** ▸ **Project** ▸ **Render Targets**, give **B** of the Distortion slot a label, for example `In front`, and save the slots. The buffer
   then keeps four channels instead of two. Give the engine the [same list](#engine-setup).
2. On the particle in front, keep the renderer under **Framebuffer** and add the same renderer under **Render Texture: Distortion**.
3. Connect a Procedural Material with **Map R, G, B, A separately** on: **R** and **G** are the constant 0, **B** is the alpha of what the other renderer
   shows, and **A** is 0.

Where B is 1, the picture stays as it is; 0.5 is half bent. Nothing in front is pulled into the bent picture beside it either. B spares from every distortion
in the picture, so draw it only on things that are in front of all of them. Without a label on B nothing changes, and the buffer stays as small as before.

Solid things of the scene that hide the distortion need none of this: with **Depth test** on, it is not drawn over them. A thin edge of them can still show
in the bent picture beside them.

## Samples

Two bundled samples in `Assets/Samples` draw into the default Distortion slot.
Open them with **File → Open**, or ask an AI client for
`libera_create_particle_sample` with the style name.

| Sample | What it shows |
| --- | --- |
| `DistortionShockwave.lfxproj` | A **Particle** card spawns one quad every two seconds under **Render Texture: Distortion**, with the Distortion Ring material. Its Render Graph grows the quad from 0.5 m to 6.5 m and lowers the colour's alpha from 1 to 0 over the 1.2 s life, so the ring widens and fades. |
| `DistortionTrailFade.lfxproj` | A Direct Draw quad moves on an upright circle in front of the owner (its Draw Matrix) and draws the ring into the slot every frame. A second Direct Draw, **Fade quad**, covers the view and draws first in the slot with **Slot blend: Multiply**; its Procedural Material outputs `exp(−1.5 × Δt)` in R, G, B and A, from Delta Time through the material's pins. The trail's Strength pin gets `0.16 × (1 − factor)`. |

The trail needs the Distortion slot's **Clear** set to **InUse**. A sample
cannot change the project's slots, so do it yourself: in the editor
**Settings** ▸ **Project** ▸ **Render Targets**, and in the engine the slot list it reads
(Unreal **Project Asset**, Unity `project.lfxsettings` in `Resources`, Godot
the same file under **Project Settings File**), with `"clearMode": "InUse"` on the Distortion slot.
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
- **Engine Material:** whatever the material outputs. See [Engine differences](engine-differences.md) for how each engine handles Engine Materials in slots.
- **No material:** the particle's colour (RGBA).

## Render target slots (project settings)

Open **Settings** ▸ **Project** ▸ **Render Targets**. The list belongs to the active team
project and holds at most 8 slots. **Restore defaults** brings back the
Distortion slot; **Save slots** applies the list.

The list is saved in the project's **Project settings file** (**Settings** ▸
**Project** ▸ **Projects and Folders**): the full path of a file, usually named `project.lfxsettings`. Put
it wherever the team can reach it, such as a team share or a folder in your
repository; the editor only needs the path. Everyone who points at the same file
sees the same slots, and the editor reads the file again when a document opens,
is saved or becomes active, and when you change the path. While the setting is
empty, the editor uses one default file in its local settings folder: **nobody
else sees those slots until you point at a shared path**. The same file holds
the [shared names](point-sets.md#shared-points). Project archives carry the file
in use.

| Setting | Meaning |
| --- | --- |
| Name | Shown on Target cards and in + Add Target. Starts with a letter; letters, digits and `_`. |
| R, G, B, A | A label and **signed** (on) or 0..1 for each channel. This is guidance for material authors. |
| Blend | **Add**, **Max**, **Alpha** or **Multiply** (destination × source). Add and Max do not depend on draw order; Alpha and Multiply do. A renderer may override it (Slot blend). |
| Clear RGBA | The value the slot is cleared to (`r, g, b, a`). |
| Clear | **EveryFrame** (default): cleared at the start of every view. **InUse**: kept between frames while any effect draws into the slot; when none does, it is cleared. |
| Depth test | Fragments behind the scene are discarded, so the effect sits in the world. |

The game owns the textures, not the effect: it registers one texture per slot
name and picks the format and size (RG8, RG16F, half size). A slot without a
texture is skipped: its renderers do nothing in that view.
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

## Engine setup

See [Engine differences](engine-differences.md) for what differs between engines.

Every engine starts with the slot **Distortion**, as the editor does. A project
that has slots of its own gives its list to the engine, as below. If the file has
no list, because nobody changed the slots, the engine uses Distortion. If the list has a
mistake, the engine's log names the slot and the wrong value.

### Slots in Unity

Put the editor's `project.lfxsettings` into a folder named `Resources`, as for the
globals. Its slots are then used without a call, also in a build:
the import makes a small binary list of them, so the game reads no JSON.

`LiberaFxRenderTargetSlots` holds the runtime API:
`SetSlotDefinitions` takes a list that comes another way: an imported
`project.lfxsettings` (from an AssetBundle, for example) or the bytes that
`LiberaFxRenderTargetSlotList.Convert(json)` in the editor assembly or
`LiberaFxConverter slots` makes. `ResetSlotDefinitions()` goes back to the project's list.
`AutoCreateDefaultSlots` (on by default) binds every slot to a runtime-owned
texture (RG16F up to two used channels, else RGBA16F),
`RegisterRenderTargetFormat(slot, format, scale)` picks a format and
resolution scale, `RegisterRenderTarget(slot, texture)` copies the slot into
your texture each frame, `UnregisterRenderTarget(slot)` stops drawing it,
`GetSlotTexture(camera, slot)` returns a camera's slot texture, and
`GetUnboundSlotsInUse()` lists slots that renderers use but nothing binds.

### Slots in Unreal

**Project Settings** ▸ **Plugins** ▸
**Libera Render Targets** has two settings:

- **Project Asset:** your project's slots, when they differ from the
  defaults, and its [globals](game-io.md#globals-in-the-game). Import the editor's `project.lfxsettings` into the Content Browser
  and choose the asset here. Reimport it after a change. The plugin adds it to
  a packaged game and loads it when the game starts; the game reads no JSON.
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
- In C++, `SetLiberaRenderTargetSlots` takes a list that comes another way:
  `ReadLiberaRenderTargetSlots` reads the bytes that `LiberaFxConverter slots`
  makes.
- `IsRenderTargetBound`, `GetSlotNames`, and `GetUnboundSlotsInUse` (slots
  that playing effects draw into but nothing is bound to).

### Slots in Godot

Name the editor's `project.lfxsettings` in **Project Settings** ▸ **Libera Fx** ▸
**Runtime** ▸ **Project Settings File**. Its slots are then used without a call. An exported
game gets them as a small binary list from the export plugin and reads no JSON.

A player whose renderers draw into a slot puts the Libera post
process effect on the compositor of the camera that draws it, so you need no
setup for samples. Bind slots with the static methods of
**LiberaRenderTargets** (from GDScript:
`ClassDB.class_call_static("LiberaRenderTargets", ...)`):

- `set_slot_definitions(block)`: a slot list that comes another way than the
  project file. `convert_slot_definitions(json)` or `LiberaFxConverter slots`
  makes the block from a `project.lfxsettings`, a `RenderTargets.json` or a slot
  array. Convert when you build the game, with the same version of LIBERA FX.
- `reset_slot_definitions()`: back to the list of the project file.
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
