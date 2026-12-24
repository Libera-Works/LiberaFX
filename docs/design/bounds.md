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
`draw_bounds`; `bounds_smoke` checks Fixed boxes (CPU, Direct, GPU) and Auto padding.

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

## 2. Who computes Auto

The engine glue, as today: it has the instance data it uploads, after the Render Graph. The runtime core does not add an
ABI function for it before RC; a core helper (`bounds of these outputs`) is additive later. Auto = the union of the
drawn instances' positions, grown by the padding (the glue may add the instance's own size when it knows it).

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
re-placed every frame; for renderers whose Render Graph draws around the camera (Camera Wrap). Fixed together with a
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
- **Not measured:** metaballs, decals, World Offset, renderers in a linked Effect (their nodes have other ids). A draw whose box is out of
  view is not written, so it is not measured then either; what was seen before stays.
- Tests: `RendererBoxTests` (`--bounds`), `drawnBox` in `UnitsBasisParityTests`, Godot `draw_box_smoke`, Unity
  `LiberaGpuDrawBoxVerification`, Unreal `Libera.Runtime.GpuDrawBoxes`, all with the fixtures of `--bounds-fixtures`.

All three engines have it. The preview keeps the boxes and the read-backs that are still on their way, not the effect: what a short effect
drew last counts when it is over. An entry that is built once per view (#285) is measured for one of the views in each frame.

## 6. Later (#85, after RC)

Chunking a draw into several boxes, culling checks per engine, occlusion, visibility feedback (#135).
