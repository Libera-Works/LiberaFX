# Bounds per renderer (#133, part of #85)

Status: decided 2026-12-10 (before RC). The package shape is frozen with the RC; chunking and culling checks stay in #85
(after RC).

Done in the editor, compiler and package (2026-12-11): `Editor/Models/Graph/RendererBounds.cs` (parameters, resolve,
validation, payload), `Editor/Models/Graph/RendererParameters.cs` (the four parameters on every renderer definition; GPU-only
definitions — every renderer card `gpuParticle` — offer Fixed only), `bounds` written next to `target` by every
renderer entry (CPU particle and Direct Draw entries, Ribbon draws, GPU renderer bindings, GPU topology draws), docs
`draw-order.md#bounds`, tests `--bounds`. A Ribbon renderer (CPU, GPU and Direct cards) defaults to Auto; drawing GPU
particles it must be Fixed (compile error otherwise); one added to a GPU particle in the editor starts Fixed with no
padding.

Godot (2026-12-11): `Render/LiberaFxGodotBounds.{h,cpp}` takes Core's `bounds` (`bounds::fromCore`; since #139 a CPU
renderer or ribbon without them is Auto with 0.5 padding, a GPU renderer without them keeps the engine's own box)
and resolves it into the instance's space (the draw basis at the sort anchor): Fixed = the 8 corners of centre ±
half size, converted with the coordinate basis and placed by the owner Node3D's global transform; Auto = the measured
box; both grown by the padding along the instance axes. CPU sprites, models and Direct Draw (MultiMesh custom AABB,
mirrored batches too), CPU metaballs and ribbons (mesh custom AABB; `RibbonRenderer::bounds()` keeps the measured box)
and GPU sprite / model / metaball renderers and GPU topology draws (MultiMesh custom AABB, set in
`placeSortedDraws`; culling is no longer ignored once the package box replaces `gpuDrawBounds`). Render stats list
`draw_bounds`; `Tests/Engines/bounds.py` checks, in every engine, Fixed boxes (CPU, Direct, GPU) and Auto padding.

Unity (2026-12-11, `Render/LiberaFxDrawOrder.cs`): Auto grows the measured box by the padding, Fixed maps the box
with the owner's transform over the coordinate basis; sorted draws get the box around the anchor of §3.

Unreal applies them (2026-12-11, `Render/LiberaDrawPlacement.cpp`): Auto = the measured box grown by the
padding (metres × the owner's effect-to-world scale), Fixed = the box transformed from the owner's effect space
(effect basis × the owner's root transform) plus padding, re-resolved every frame for GPU draws; a sorted Framebuffer
draw then gets the anchor-centred box around it (§3). Older packages without `bounds` keep the measured box (GPU draws:
the whole world).

Engines cull and sort with a draw's bounds. Today every engine glue computes them on its own (Unreal CalcBounds, Unity
`RenderParams.worldBounds`, Godot custom AABB) and the package says nothing. The author needs one place to say "this
draw stays inside this box" (GPU particles, whose positions the CPU never sees) or "grow the measured box by this much"
(sprites and Render Graph offsets).

## 1. Settings (on every renderer card)

| Field | Meaning |
| --- | --- |
| `boundsMode` | `Auto` (measured each frame where the engine has positions) or `Fixed` (the authored box) |
| `boundsPadding` | metres added on every side (sprite size, Render Graph offsets, wobble) |
| `boundsCenter`, `boundsExtent` | the Fixed box: centre and half size, metres, in the **scope owner's space** (the effect or Spawnable instance; the same point as the draw-order anchor, sort-order.md §3) |

- Defaults: CPU and Direct renderers `Auto`, padding 0.5 m. GPU renderers `Fixed`, centre 0, extent 5 m, padding 0.
  A GPU renderer cannot be `Auto` (no positions on the CPU without readback); the Inspector does not offer it.
- They are renderer parameters like `renderTarget` and `sortGroup`: copy, paste and undo work as usual. Shown in the
  Inspector under **Bounds** (Advanced).
- Draw Matrix: the box is in the scope owner's space, not the draw matrix's. A renderer whose Draw Matrix moves far from
  the owner needs a larger box (or `Auto`). This keeps one space for sorting and culling.

## 2. Who computes the box

Core, once for all engines (user, 2026-12-26; [culling-in-core.md](culling-in-core.md)): the box of every draw and the test against the views. The
plugin gives the views and draws. Not built yet: today the engine glue computes Auto from the instances that it uploads, as the box of their positions grown
by the padding.

## 3. With draw order (#130)

The engine bounds of a sorted Framebuffer draw follow sort-order.md §2:

- **Unreal, Unity:** a box centred on the sort anchor (Unity: shifted i×ε toward the camera, per camera) whose extent
  contains the renderer's bounds above. Culling stays correct but is looser when the bounds are far from the owner.
- **Godot:** the true box (the sort point is the instance origin, separate from the AABB).

Render Texture draws are drawn by Libera's own pass; their bounds are used only to skip work (#135).

## 4. Package

Every renderer entry gets `bounds`, next to `target`:

```json
"bounds": { "mode": "auto", "padding": 0.5 }
"bounds": { "mode": "fixed", "center": [0, 0, 0], "extent": [5, 5, 5], "padding": 0 }
"bounds": { "mode": "camera", "center": [0, 0, 0], "extent": [12, 7, 12], "padding": 0.5 }
```

Metres in the scope owner's effect space; engines convert with the coordinate basis. **Camera** (#128, any renderer,
GPU included): the box is centred at the drawing camera's position + `center`, world (effect) axes, never rotated,
re-placed every frame; for renderers whose Render Graph draws around the camera (Camera Wrap). One draw for several views (split
screen, a scene capture) gets one box around the places of all their cameras: Core's `resolveBounds` takes them all (#571). Fixed together with a
Camera Wrap is a compile error (camera-views.md "Rain and snow").

## 5. What the preview measures (#413)

A GPU draw that leaves its box vanishes without a word when only the outside part is in view. Decided 2026-12-24:

- **Who measures.** Only the editor's preview, and only when it asks (Godot `LiberaFxEffect._set_measure_draw_boxes`, Unity
  `LiberaFxEffect.DrawBoxes`, Unreal `ULiberaEffectComponent::DrawBoxes`); a game runs no kernel,
  makes no buffer and reads nothing back. The kernels `gpu-draw-box` (sprites, models: the rows that the draw reads) and `gpu-strip-box`
  (ribbons: the strips that the draw reads) reduce to six words, read back late, with one read-back per draw at a time.
- **One formula for the size.** `GpuShared/InstanceSpan.lsl` gives the box of one instance, for these kernels and for `gpu-instance-reach`
  (the Auto bounds of CPU sprites drawn by the GPU).
- **Which space.** That of the Bounds: metres on effect axes around the owner (Fixed) or the camera (Camera). `drawnBoxRows`
  (`LbDrawnBox.h`) is the inverse of what `resolveBounds` does with the box; both use one frame.
- **What is kept.** The union since the program came, over its replays, in the player; also the same union around the place of the camera at
  each time, which stays small when the draw follows the camera (the text then names the mode Camera). A new program starts from nothing.
- **How the editor hears it.** `"boxes"` in the preview's `statistics` message, at most 64. The editor joins the engines' boxes, compares
  them with the Bounds of the graph as it is now (`RendererBoxCheck`), and tells a distance above 1 cm on the renderer's card, in the
  Inspector and in Problems.
- **The button** sets centre and half size to everything seen plus 10 %, in one undo step; the padding stays. Nothing changes a box by
  itself.
- **A Particle card that runs on the GPU (#562)** has the CPU renderer's setting. Automatic is there the box that a GPU renderer has by
  default (5 m around the effect), as nothing knows the places of the particles; this check says when it is too small, and the button
  makes it Fixed.
- **Not measured:** metaballs, decals, World Offset, renderers in a linked Effect (their nodes have other ids). A draw whose box is out of
  view is not written, so it is not measured then either; what was seen before stays.
- Tests: `RendererBoxTests` (`--bounds`), `drawnBox` in `UnitsBasisParityTests`, Godot `draw_box_smoke`, Unity
  `LiberaGpuDrawBoxVerification`, Unreal `Libera.Runtime.GpuDrawBoxes`, all with the fixtures of `--bounds-fixtures`.

All three engines have it. The preview keeps the boxes and the read-backs that are still on their way, not the effect: what a short effect
drew last counts when it is over. An entry that is built once per view (#285) is measured for one of the views in each frame.

## 6. Later (#85, after RC)

Chunking a draw into several boxes, culling checks per engine, occlusion, visibility feedback (#135).

## 7. One setting for the whole effect (#571)

Decided 2026-12-26, not built yet. Until it is, §1 to §4 describe what there is. Culling saves the drawing, never the simulation.

**Where it is set.** Words: Automatic, Fixed, Camera, Never (自動, 固定, カメラの周り, しない), and As the effect (エフェクトに従う).

| Place | Choices | Default |
| --- | --- | --- |
| Effect | Automatic, Fixed (centre, half size), Never | Automatic |
| Particle and Direct cards | As the effect, Automatic, Fixed, Camera, Never; own box and padding | As the effect |
| Renderer cards | none: the four parameters of §1 go away | |

- The converter resolves it to one mode for each draw. The package keeps `bounds`; new are the mode `none`, `auto` for GPU draws, and a word that says
  that a Fixed box is the effect's. The effect's box lies around the effect, also for the instances in it; a card's box stays around its owner.
- Never says on the card that the drawing is always paid for.

**Files of today** (one step of #564). Untouched defaults become As the effect. For GPU cards that replaces the box of 5 m, so they no longer vanish. A
value equal to the default counts as untouched, since #564 writes defaults too. A changed setting moves to the card. Where two renderers of a card differ,
two Fixed boxes become one that holds both, anything else becomes Automatic, and the report names it. 10 of the 103 bundled samples set a box (2 Camera, 8
Fixed), and none has two different ones on a card. The 8 keep theirs until Automatic is proven for GPU particles, then lose it.

**Automatic for GPU particles.** The picture must equal the one with Never:

- Not measured yet, or a burst or a restart since the last measurement: drawn.
- The box holds the measured one where it was in the world, and the same one moved along with the owner.
- Each side grows by its last growth times the age of the measurement, plus the padding.
- Particles that events give birth to also count the box of the card that sends the events.
- **Out of view the particles themselves are measured**, position and size, every frame or every second one: the simulation runs anyway, so only the
  read-back is late. How far the Render Graph moves the sprites from them comes from the last box that was drawn. The build of 1 frame in 8 alone would let
  a fast thing appear about 8 frames late, which no author would understand. Only if the measuring is dear does it stay so, and the manual says it.
- All boxes lie in one shared buffer, with one read-back a frame. A trial in Unreal measures the cost first, on the GPU and of the read-back.
- Metaballs, decals and World Offset of GPU particles are always drawn at first, and measured in a second step.

**Batches and views.**

- The scene gets the box at the game thread's update. A batch takes the union of its members' boxes; each member's own box stays for `visibility-skip.md`.
  A member with Never must not switch off the culling of the others: apart from them, or a box for each effect in the batch (#394 looks at that).
- Camera with several views is the union of the boxes at all of them. Unreal places it at one camera today: test split screen, repair it in the same change.
- A model out of view whose shadow is in view is drawn.

**Order.** The trial, then the engines (they land when all three are green), then the file change after 2026-12-29.

**Tests in each engine.** A GPU effect that goes past 5 m, a fast owner, a burst after a pause, looking away and back, something fast that comes into view,
split screen, the shadow of a model that is out of view.
