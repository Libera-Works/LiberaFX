# Opaque and masked Procedural Materials (#343)

Status: built for Unreal, Unity and Godot (2026-12-20). Ribbons in Unreal follow with #341.

A Procedural Material's `blend` is `alpha`, `additive`, `opaque` or `masked`. What an author sees is in the user docs
([Blending](../site/procedural-resources.md#blending)); this page is about how it is done.

## Rules

- **Stored:** the project keeps `blend` as a name and `cutoff` as a number (0 to 1, default 0.5; saved for a masked material or when it
  is not the default). The material block (PFX1) has the number 0 to 3 in header word 4 and the cutoff in word 7, which must be 0
  for the other blends. Core refuses anything else (`LbDrawDescription`).
- **One number to the shaders:** `procedural_adapter::surfaceValue`: -2 blended, -1 opaque, else the cutoff.
  `LiberaSurfaceCut` and `LiberaSurfaceOpacity` (`Core/Shared/Shaders/Procedural/Surface.lsl`) are the one place that says what it means:
  a pixel is dropped when opacity < cutoff and kept when it is equal or more; what is drawn has alpha 1.
- **Opacity outside 0 to 1 is kept (#548)** for Alpha and Additive, also without a material: no shader of ours cuts it, and the fades multiply it
  afterwards. Masked compares the opacity from 0 to 1 with its cutoff. Unreal cuts the opacity in the engine (`GetMaterialOpacity`), so
  `LiberaMaterialPixel` (`unreal-material-after.ush`) moves the part above 1 into the colour. The blend state is the engine's, so what is
  behind keeps its factor of 0 to 1 there. Checked by `surface-*-over`, `-under`, `-overadd`, `-underadd` and `-plain*`.
- **Pass:** `writesDepth(blend)` picks the engine's opaque pass: no Draw Stack or Global Order priority, no blending, depth written. A
  renderer that sorts its particles still sorts; skipping it would need another rule in each engine's batches and GPU passes, for a setting an
  author can simply leave off.
- **No scene depth** in that pass: Depth Fade is 1. Camera Fade and LOD Fade work, and have an effect on Masked only.
- **Render Texture slots:** alpha 1 goes in, cut pixels leave the slot as it is; the slot's blend applies.
- **Shadows:** none until the RC (default accepted by the coordinator; a follow-up if wanted).

## Each engine

| Engine | How |
| --- | --- |
| Unreal | Eight more masters, `M_Procedural_{Mesh,Sprite}_{Opaque,Masked}_{Single,Double}`, saved by 5.8 by the generating code. They have no Scene Depth node. A masked one has the scalar parameter `Cutoff` and writes 0 or 1 to Opacity Mask, so the engine's own clip value does not matter. The `Particle` masters have no such variants: no renderer uses them, and #341 replaces them by ribbon ones. |
| Unity | The same shaders with other states (`_ZWrite`, blend, queue 2000 or 2450) and `_LiberaSurface`; `DepthOnly` and `DepthNormalsOnly` passes. The colour pass is `UniversalForwardOnly`: URP's Deferred path draws no opaque object that has only a `UniversalForward` pass. |
| Godot | `LiberaFxGodotSurface.h` gives the generated shaders the render mode (`depth_draw_opaque`) and no `ALPHA`, so Godot puts the draw into its opaque pass; a cut pixel is discarded. |

## Tests

`Tests/MaterialParameterFixtures.Surfaces.cs` writes packages of every renderer for `opaque`, `masked` and, for the sprites, `cut`; the three
engines' surface tests (`LiberaMaterialParameterTests`, `LiberaMaterialSurfaceCases`, `material_parameter_smoke`) draw them between two
planes.

- Opaque at opacity 0.5 and Masked at opacity = cutoff = 0.5 show the colour alone and hide a plane drawn later behind them.
- `cut` has the opacity U and the cutoff 0.25. In every engine the first pixel drawn is the first one whose centre is at U >= 0.25.
