# Sprites through materials

Status: design, approved 2026-12-08 (quad model instances; cell rects plus time values). Implementation order: editor and package, then Unreal, Godot, Unity.

## Goals

- A renderer never takes a texture directly. A sprite's look is its **material**: a procedural material (ProceduralMaterial) or an engine content material (EngineMaterial). Textures are only material texture parameters.
- The flipbook (sprite editor timeline) is applied by the material. Users do not wire normalized age or frame numbers by hand.
- Renderer-to-material data uses **system custom-data channels** with a fixed meaning, read through named helper functions.

## Finding that shapes the design

Today, GPU sprites in Unreal are a post-process raster pass with Libera's own vertex and pixel shaders. Godot and Unity GPU sprites, and every CPU sprite, also use a Libera billboard shader. None of these paths can run an arbitrary engine material.

The GPU Model Renderer, by contrast, already draws engine-native instances with user materials and no readback (Unreal GPU Scene, Godot MultiMesh buffer, Unity procedural instancing).

**So a sprite becomes a model renderer drawing a built-in quad mesh.** The quad's instance transform comes from the sprite contract:

    M = [right * size.x, up * size.y, normalize(cross(right, up)), position]

The quad's normal points at the viewer, so a lit material is lit from the viewer's side, as on a quad of the engine (#344). `cross(right, up)` alone gives that only in a right-handed space: in Unreal and Unity, which are left-handed, the built-in quad's own normal is therefore -Z; in Godot, where the effect's coordinate basis mirrors, the third axis is turned back when the instance is written. A CPU sprite's instances in Godot are host-space rows, as the GPU's are: the instance carries no mirroring basis, which would cull one-sided quads in Compatibility. Tests: `Libera.Render.LitSprites` (Unreal), `lit_sprite_smoke` (Godot), `LiberaLitSpriteVerification` (Unity).

This uses the same instance kernel, the same engine paths and the same material helpers as models. Sprites then sort, light and composite as engine translucency or opaque geometry, rather than drawing after tonemapping.

## Custom-data channels

| Channels | Meaning | Written by |
|---|---|---|
| 0-3 | color (RGBA) | every particle renderer |
| 4-7 | current cell UV rect (u, v, width, height) | sprite with a flipbook |
| 8-11 | next cell UV rect | sprite with a flipbook |
| 12 | blend 0..1 (current → next) | sprite with a flipbook |
| 13 | frame position (current frame index + fraction) | sprite with a flipbook |
| 14 | frame count | sprite with a flipbook |
| 15 | animation phase 0..1 (time in the timeline / duration, after looping) | sprite with a flipbook |
| 16 | particle age in seconds | sprite |
| 17 | normalized age 0..1 | sprite |
| 18 | particle lifetime in seconds | sprite |
| 19 | particle random 0..1 (the seed procedural materials read) | sprite |
| 20 | particle index (a procedural material's particle data row; Unreal and Unity, Godot uses the instance id) | sprite with a procedural material |
| 20+ | raw words of the particle's attributes: Custom 0 to 2, then the named ones | Unreal, a GPU sprite whose Procedural Material reads them (#340) |
| 21-31 | otherwise reserved for the system | — |
| 32+ | user channels (the existing particle material links) | user |

- Only the channels a renderer uses are allocated: 4 for a model, 20 for a sprite (a sprite without a flipbook writes a full-texture rect, blend 0, phase 0).
- **Attribute words (Unreal GPU sprites, #340).** Unreal materials cannot read the particle buffers, so the scene write copies
  the words into the instance, only up to the last one the material reads (`LiberaProcedural::AttributeWords`) and only for a
  material that reads any. The pixel loads them from the instance itself, as the 16 interpolated floats Unreal allows are
  used up. Unity and Godot read the particle buffers in the pixel.
- Cell **rects**, not cell indexes and a grid. Sprite editor cells are arbitrary rectangles, so the material needs no cell table and no rows or columns parameters.
- **Time values (13-17)** let a user material drive the engine's own flipbook instead of Libera's rects, for example Unreal's `Flipbook` material function (Animation Phase = channel 15, rows and columns as material parameters) for a uniform grid sheet, or any custom time-based effect.
- **Blend:** 0 when the timeline steps between frames. The fractional frame position when frame blending is on (for slow motion), so the material can crossfade two cells.
- **Composition (multi-part sprites):** each visible part is drawn as its own quad instance, with its own part transform and its own cell rects.
- **Engine storage:**
  - Unreal: PerInstanceCustomData 0..N.
  - Unity: the instance buffer, read by `LiberaGpuModel.hlsl`.
  - Godot: channels 0-3 go to INSTANCE_CUSTOM. Channels 4 and up go to a per-instance data texture, read by the Libera include. This is a known Godot limitation, accepted for now.

## Material helpers (one per engine, same names)

- `LiberaColor()`: channels 0-3.
- `LiberaFlipbookUV(quadUV, out uvA, out uvB, out blend)`: computes UVs from the two cell rects. The material samples its texture twice and blends.
- `LiberaFlipbookSample(texture, quadUV)`: a convenience that does both samples and the blend.
- `LiberaFlipbookPhase()`, `LiberaFramePosition()`, `LiberaAge()`, `LiberaNormalizedAge()`: the time values, for engine flipbook nodes and custom effects.
- Unreal provides these as material functions (`MF_LiberaColor`, `MF_LiberaFlipbook`) reading PerInstanceCustomData. Godot provides a shader include and Unity an hlsl include.
- The built-in Libera materials (the default sprite material and the procedural material) use the same helpers.
- **No wire from the renderer to the material** (approved 2026-12-08). The Sprite renderer keeps one Material port; its sprite data is a renderer parameter edited by the Sprite editor. The renderer writes the channels; a material chooses to read them:
  - Procedural Material gets reading operations, not input ports (done 2026-12-09, pixel kinds 43-45): **Sprite Flipbook** (a texture slot sampled at the current cell, crossfaded with the next when Frame blending is on), **Sprite Flipbook UV** (the current or next cell's UV) and **Sprite Time** (phase, frame position, frame count or blend; age and normalized age are the existing Particle Age operations). The existing grid FlipbookUV operation stays as a separate, renderer-independent operation.
    - Engine check: the `SpriteFlipbook.lfxp` fixture (ParticleMaterialTests) plays one CPU sprite whose color is the current cell u and the frame count; Godot `sprite_flipbook_material_smoke.gd`, Unity `LiberaParticleMaterialVerification` with `LIBERAFX_PARTICLE_MATERIAL_SPRITE=1`, and the sprite case of Unreal `Libera.Runtime.ParticleMaterial.RealRhi`.
    - Unreal keeps the procedural masters as assets (`Content/Materials/M_Procedural_*`): after changing the generator, delete them so the editor regenerates them.
  - Lanes (decided 2026-12-09): the Procedural Material keeps its own value layout (standard 0-3, color 4-7, user 8+). The sprite values are three more fields of its particle values (`spriteCurrent`, `spriteNext`, `spriteTime` = channels 4-7, 8-11, 12-15), which each engine fills from the channels it already has; elsewhere they are zero and a cell is the whole texture. The C ABI `LiberaParticleMaterialValues` is unchanged; the CPU reference evaluates without sprite data. A fourth field, `view` (scene depth behind the pixel, camera distance), feeds Depth Fade / Camera Fade (soft-particles.md, #169).
  - Every engine evaluates a sprite's procedural material at the quad UV (Unity no longer applies the flipbook outside the program). The quad UV has V = 0 at the top in every engine, as the cell rects have; Unity's sprite shaders flip their own V once, before the program.
  - Engine materials use the material functions above.
  - A material that reads nothing shows its whole texture.
- **Sprite editor Apply:** the sprite data goes on the renderer. The texture goes into the material: the first texture parameter of a wired Engine Material, or, with nothing wired, a new Engine Material node using `builtin:default-sprite-alpha` with texture parameter `Texture`. A Procedural Material keeps its own texture.

## Renderer definitions (authoring)

- **One Sprite renderer per place:** CPU Sprite, GPU Sprite and Direct Sprite cards.
  - Its `material` input takes EngineMaterial or ProceduralMaterial.
  - With no material, the built-in default sprite material is used (a plain square in the particle's colour, blended as alpha).
  - Only a material decides blending and sides (#342); no renderer card has a setting for it. For a glow: a Procedural
    Material with blend `additive`; `opaque` and `masked` are in [opaque-masked.md](opaque-masked.md). An Engine Material can also name `builtin:default-sprite-additive`.
  - Decided by the user (2026-12-20): `Tools/Convert-ProceduralGraphs.py` moves the glow of an older project's additive cards
    into their materials, and gives an additive card without a material a plain white additive Procedural Material. The
    bundled samples and, once, the frozen projects ([past-assets.md](past-assets.md)) were converted with it.
  - The same holds for models, ribbons, metaballs and decals, on the CPU and the GPU and in every engine. LIBERA FX never
    changes the blend, queue, depth writing or sides of an Engine Material, except for its draw into a Render Texture slot.
- The sprite editor data (cells, frames, composition, fps, loop, plus a new **frame blending** switch) stays on the Sprite renderer.
  - The separate Sprite Animation renderers merge into Sprite: a Sprite without sprite data is a plain quad.
  - The sprite editor still needs an image to cut cells. It previews the material's texture parameter, named on the renderer.
- **Render Graph sprite contract:** position, right, up, size, color, as today. The flipbook values are computed from the timeline by the renderer (shader SDK code), not by user graphs. A later version may expose them as optional Render Graph outputs.
- **Removed:**
  - GPU flow `resourceId` / the `billboardTexture` resource, including the unused one in model programs.
  - The CPU sprite `assetPath` texture and `builtin:white`.
  - The old authoring nodes SpriteDraw, SpriteAnimation, SpriteComposition and ModelDraw (RibbonDraw stayed until #155 made it the Ribbon renderer cards).
  - Samples move to materials.

## Package and runtime

- The renderer binding becomes `builtin:sprite` with:
  - `material`: an engine material path, a procedural material id, or `builtin:default-sprite-alpha`. A binding from an older export with `builtin:default-sprite-additive` or `blendMode` is refused ("export the effect again")
  - `spriteAnimation`: the prepared timeline, as today
  - `frameBlend`
- **GPU:** the instance kernel (gpu-model-instances) gets a sprite mode.
  - Quad axes come from right, up and size.
  - The timeline is evaluated per particle into channels 4-12.
  - Composition parts expand to `capacity * parts` instances.
- **CPU:** the CPU model path draws the quad and evaluates the timeline per particle.
- The per-engine billboard shaders and the Unreal post-process billboard pass are deleted once nothing uses them.

## Order

1. Editor and package:
   - merged Sprite renderer
   - material input
   - flipbook data and frame blending
   - delivery changes
   - removal of texture slots
   - samples and docs
2. Shader SDK:
   - sprite mode of the instance kernel
   - timeline evaluation
   - material helper sources per engine
3. Unreal: GPU sprites via GPU Scene quads, CPU sprites via the model path, material functions, built-in materials.
4. Godot, then Unity.
5. Delete the old billboard paths and the old authoring nodes.
