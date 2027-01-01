# Multiply and Subtract as blends of a Procedural Material (#554)

**Status:** study and design, 2026-12-31. Nothing is built, and no picture was made for this page. The issue asks to look first and then to decide.
**[read]**: read in the source: Unreal 5.9, Unity 6000.3 (its URP package), Godot 4.8-stable (`material_storage.cpp`, `rasterizer_scene_gles3.cpp`, the scene shaders). **[test]**: only a run can settle it.

## In short

| | Recommended | Why |
| --- | --- | --- |
| **Multiply** | **build it** | all three engines have it, with the same formula, and exposure does not matter |
| **Subtract** | **not now** | Unity and Godot have it, Unreal only by a detour, and the result depends on the kind of target and on how bright the scene is |

Multiply covers what is wanted most: shadows, soot, coloured glass, ink, a mask of darkness. Who wants to take away light can do it with a dark Multiply, and unlike Subtract that looks the same at noon and at night.

## 1. What the user sees

A fifth entry under **Blend**: **Multiply**, "the picture times the colour".

- White changes nothing, black makes black, red lets only red through.
- **Opacity** says how much of it: `factor = lerp(1, colour, opacity)`. So Particle alpha, Depth Fade, Camera Fade, LOD Fade and the water in front fade it out as with Alpha, and need no rule of their own.
- A colour above 1 makes the picture brighter. An 8 bit picture and Godot's Mobile renderer stop at 1; the manual says so (rule of #548: we do not cut in silence).
- **Emission** is hidden: a filter has no light of its own.

**Example.** Soot under a fire: colour (0.25, 0.2, 0.18), opacity from a soft disc times the particle's alpha. On a floor of brightness 0.8 the middle becomes 0.2, 0.16, 0.144. On the same floor in the sun, at 8.0, it becomes 2, 1.6, 1.44: soot in both. A Subtract that turns the first floor from 0.8 to 0.2 takes 0.6 away, and leaves 7.4 of the second: no soot at all.

## 2. The engines

`D` is the picture, `C` the colour, `o` the opacity.

| | Unreal 5.9 | Unity 6.3 URP | Godot 4.8 |
| --- | --- | --- | --- |
| Multiply, state [read] | `BLEND_Modulate`: `D · C`, alpha of the target kept, desktop and mobile | `DstColor, Zero`; URP's own Multiply does this and keeps alpha | `blend_mul`: `D · C`; alpha is multiplied too, so we write alpha 1 |
| Opacity | the state ignores it: `lerp(1, C, o)` in the master | the same lerp in our shader; URP has it as `AlphaModulate` | the same lerp in our shader |
| Pre-exposure | not applied to Modulate [read] | our shader must leave its exposure out (HDRP) | Mobile halves what is written [read]: write 2 · factor, so the factor ends at 1 |
| Fog | fades it towards white, by the square of the fog's transmittance [read] | our shaders have the scene's fog ([opaque-masked.md](opaque-masked.md#fog)): none for a filter | adds the fog's colour to the output [read]: wrong for a filter, so `fog_disabled` |
| 8 bit, without HDR | right up to 1 | right up to 1 | Compatibility multiplies sRGB values: nearly the same picture, as (a·b)^g = a^g · b^g; tone mapping is applied to the factor as well **[test]** |
| Subtract, state | **no such blend mode.** Detour: Additive with negative light, by the material's *Allow Negative Emissive Color* [read] | `RevSub, SrcAlpha, One` | `blend_sub`: `D − C · o` [read] |

One more thing in Unreal: with **Substrate** on, Modulate turns into *Colored Transmittance Only* [read]. Whether the colour of our unlit master still arrives as the factor is the first thing to try **[test]**.

### Why Subtract is not the same picture

- **Below zero.** A target with half floats keeps negative numbers, one with 11/11/10 bits, 10 bits or 8 bits stops at 0. Unity's usual HDR target is 11/11/10 and becomes half float with 64 bit precision or when alpha is needed; Unreal and Godot's Forward+ use half floats by default, their mobile renderers may not. So a glow drawn after a Subtract is swallowed in one engine and not in the next.
- **Exposure.** It takes away an amount of light. The same material is a hole at night and nothing in the sun.
- **Compatibility** in Godot subtracts sRGB values, which is another curve.

Taking away light on purpose is possible today with an opacity below 0 (#548), with the same limits. If Subtract is wanted later, everything below is ready for it: one more name, one more state, and the detour in Unreal.

## 3. Sorting, batching, slots

| | Multiply |
| --- | --- |
| Pass and depth | as Alpha: tests depth, does not write it, drawn after everything solid |
| Order among themselves | does not matter: `a · b = b · a`. Particle sorting changes nothing, and the page says that it can stay off |
| Order with Alpha and Additive | matters, as with Alpha. Draw Stack and Global Order work as they do |
| Unreal's order | in the ordinary translucent pass, sorted with the others. With `r.Translucency.StandardSeparated` on (default off) Modulate goes to a target of its own and the order between the two is lost [read] |
| Batches | the blend is part of the look already. Effects with the same material are joined as before; no new rule |
| Render Texture slots | the slot's blend decides, as today (`drawing.md`). The material writes its colour and opacity as they are, **not** the lerp with 1: a slot has its own Multiply |
| Views besides Game in Godot (`kLbLight`) | alpha 1 leaves the opacity of the layer alone. On a transparent layer there is no picture to multiply, so nothing is seen: goes into Engine differences |
| Post effects, Fake Lights, fluids | no change |

## 4. How it is built

- **Name and number.** Saved as `blend: 'multiply'`; PFX1 has 4 in the word that holds 0 to 3 today. A package with it is refused by an older plugin; format 1 stays until the RC.
- **A trap:** `writesDepth(blend)` is `blend >= Opaque`, so 4 would be drawn as solid. It must name Opaque and Masked. And Godot's `kLbLight` and `kLbSlot` are 4 and 5 in the same enum, so they move, with `kLbBlends`.
- **The rule stands in one place**, beside the others: `LiberaSurfaceFactor(colour, opacity)` in `Core/Shared/Shaders/Procedural/Surface.lsl`; `surfaceValue` gets -3 for it.

| Where | What |
| --- | --- |
| `LbProceduralAdapter.h`, `LbDrawDescription`, `Surface.lsl` | enum, checks, the formula |
| `ProceduralResourceSchema.cs`, `PixelProgram.cs`, inspector | the name, the number, Emission hidden |
| Unreal: `LiberaProceduralMaterial.cpp`, `unreal-material-after.ush`, `LiberaShippedMasterList.cpp` | masters with `BLEND_Modulate` for mesh, sprite, moving sprite and ribbon, single and double sided: 8 more assets, saved by the oldest version we support. The table there has 32 places and an index of 8 for each kind: both grow. No part "above 1 into the colour" |
| Unity: `LiberaFxSharedMaterials.cs`, the Procedural, GPU model and sprite shaders | state `DstColor, Zero`, alpha `Zero, One`; shaders without properties for the blend of alpha get them |
| Godot: `LiberaFxGodotSurface.h` | `blend_mul, fog_disabled`, alpha 1, the factor 2 on Mobile |
| Docs | Blending table, Engine differences (fog, 8 bit, Mobile), `opaque-masked.md`, AI help |

`material-export.md` and #611 (one interface for drawing) see one more kind of blend and nothing else.

| | Piece | Size |
| --- | --- | --- |
| 1 | Trial in each engine with one quad: Unreal with and without Substrate, Godot in its three renderers, Unity with and without HDR | S, ends with go or stop |
| 2 | Core, converter, editor | S |
| 3 | The three engines, CPU and GPU, all renderers | M |
| 4 | Tests, pages EN and JA, a sample with soot or a shadow | S |

**Tests**

- `MaterialParameterFixtures.Surfaces`: `multiply` for every renderer between two planes, as for the other blends. Behind it (0.8, 0.4, 0.2), colour (0.5, 1, 0), opacity 1 and 0.5: expected (0.4, 0.4, 0) and (0.6, 0.4, 0.1), the same in the three engines within the usual tolerance.
- White at any opacity, and opacity 0 with any colour: the picture stays bit for bit.
- Under the slot blends Alpha, Add, Max and Multiply: the slot gets what an Alpha material writes.
- The same picture at two exposures (Unreal).
- `writesDepth` for each name; the Alpha, Additive, Opaque and Masked pictures do not change.

## 5. Decisions

| | Question | Recommended |
| --- | --- | --- |
| 1 | Build Multiply? | yes, after the trial |
| 2 | Build Subtract? | no; say in the manual how to darken with Multiply |
| 3 | The name | **Multiply**, 乗算: the slots of Render Textures have the same word already |
| 4 | Opacity | how much of the filter counts |
| 5 | Fog | Unreal fades the filter, Unity and Godot do not; written down, not imitated |

**Only the user can say:** 2. The idea named both. If the hard look of Subtract is wanted for its own sake, it can be had with the differences of section 2 written in the manual.
**When:** nothing here is urgent for the RC. The saved name is new, so no old file changes later.

## 6. Not in it

Inversion (#555, by a buffer), Screen, Overlay and other blends that have to read the picture, blends of Engine Materials (drawn as they are), and a second blend setting on a renderer card (#342).
