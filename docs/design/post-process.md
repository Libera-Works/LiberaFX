# Post Process cards (#112)

Status: contract decided 2026-12-10 (before RC); implementation later.

Screen-wide effects driven by an effect's timing: shock-wave distortion, a hit flash, chromatic aberration,
vignette, radial blur, a bloom kick. The contract fixes what the cards output and what the engines receive, so
packages and engine glue do not change shape after RC.

## 1. Two cards

The Distortion card is a Render Graph renderer card (node JSON `rendererCards`). The Screen is effect-wide, so it is
an Effect Graph node, **Post Process Screen** (`PostProcessScreen`), at the top of the Effect Graph only (revised
2026-12-10; a Direct Draw card would have needed a particle to carry it).

### 1.1 Screen node (effect-wide, at most 16 per effect)

Effect-wide values, evaluated on the CPU each frame from the card's inputs (signals, curves, Scalability):

| Index | Parameter | Neutral | Combines by |
| --- | --- | --- | --- |
| 0 | exposure (EV) | 0 | sum |
| 1 | saturation (delta, applied as 1 + x) | 0 | sum |
| 2 | contrast (delta, 1 + x) | 0 | sum |
| 3–5 | tint RGB (delta, multiplies by 1 + x) | 0 | sum |
| 6 | vignette (0–1) | 0 | max |
| 7 | chromatic aberration (fraction of screen width) | 0 | max |
| 8–10 | flash RGB (added, linear HDR) | 0 | sum |
| 11 | radial blur strength (0–1) | 0 | max |
| 12–13 | radial blur centre (screen UV) | 0.5 | weighted by blur strength |
| 14 | bloom intensity (delta) | 0 | sum |
| 15 | distortion scale (delta on 1) | 0 | sum |

Every parameter is a delta from neutral, so "nothing" is all zeros and weights scale linearly.

- **Weight** (0–1) multiplies every delta. **Distance falloff** (start, end metres from the effect origin to the
  drawing view) and **screen falloff** (origin outside the view frustum → 0) multiply the weight.
- The radial blur centre defaults to the effect origin projected into the drawing view.
- **Priority** (int, default 0) and **Mode** (Blend, Override): see §3.

### 1.2 Distortion card (per particle / ribbon draw)

Particles and ribbons draw into a screen **distortion buffer** instead of colour:

- Format: two channels, 16-bit float (RG16F), screen size (the engine may use half size), cleared to 0 each view.
- Value: the screen offset to sample from, in UV units (fraction of width, height), signed.
- Each fragment adds `(normal.rg × 2 − 1) × strength × alpha`, where `normal` is the card material's distortion
  texture (a tangent-space normal map; flat = no offset) and `strength` is in UV units. Blending is additive.
- Composite: after translucency, before tone mapping and bloom, the scene colour is resampled at
  `uv − offset × distortionScale` (clamped to the screen). `distortionScale` is the combined Screen parameter 15 + 1.
- Depth: fragments behind the scene depth are discarded (the distortion sits in the world).

## 2. Engine ABI

Engines usually play many effect hosts, so the runtime gives each host's Screens for one camera and merges
everything once per view (§3):

```
libera_spawnable_host_post_process_entries(host, const double cameraToWorld[16], double fovY, double aspect,
                                           LiberaPostProcessEntry* entries, uint32_t capacity, uint32_t* count)
libera_post_process_merge(const LiberaPostProcessEntry* entries, uint32_t count, float out[16], uint32_t* active)
```

- The view is the camera the engine draws with, in the same layout as `libera_render_graph_set_view` (the runtime
  has no view names; one call per drawing camera). With the host's Owner Matrix it gives the distance falloff, the
  screen falloff (frustum from `fovY`, `aspect`) and the projected radial blur centre.
- `LiberaPostProcessEntry` = 16 floats (values), weight (falloffs applied), priority, mode, reserved (80 bytes).
- How the values travel (implemented 2026-12-10): the compiler lowers each Screen to eight FloatX4 rows and two
  Game I/O ports of kind 5 **PostProcess** (`__LFX_POST_PROCESS.<n>.values`, `.control`; the prefix is reserved).
  control = (weight, falloff start, falloff end, screen falloff) (priority, mode, blur centre at effect, 0) (0) (0).
  The root program evaluates them every step like any value; PostProcess ports never raise Game I/O events.

- `out` = the 16 parameters of §1.1 after merging (neutral when `activeCount` is 0, so the engine can skip the pass).
- The block layout is version 1 of the post-process contract; new parameters go after index 15 in a larger block
  with the same first 16 floats.
- Distortion draws are ordinary renderer draws with a target of `distortion` instead of colour; the engine owns the
  buffer and the composite.

| Engine | Screen block | Distortion buffer and composite |
| --- | --- | --- |
| Unreal | SceneViewExtension (post-process settings blended per view) | SceneViewExtension pass after translucency |
| Unity | URP Renderer Feature / HDRP Custom Pass (volume weights) | the same feature, RG16F render texture |
| Godot | CompositorEffect | CompositorEffect, RG16F image |

All three apply the same shader module (Shader SDK `.lsl`) for the composite, so the result matches.

## 3. Several effects at once

Merging is in the runtime core (one function), deterministic, independent of draw order:

1. Cards with Mode **Override** take part only at the highest priority that has any Override card; the
   Override cards there are blended by weight (normalized when weights sum over 1) and **replace** everything of
   lower priority.
2. Then every **Blend** card at that priority or above adds its weighted deltas by the rule in the table (sum or
   max; the blur centre is averaged by blur strength).
3. Each result is clamped to its range (exposure ±8 EV, saturation and contrast −1…4, tint −1…4, vignette and blur
   0–1, aberration 0–0.05, flash 0–64, bloom −1…16, distortion scale −1…4).

## 4. Decisions (RC gate)

- [x] Card kinds and outputs: Screen (16 delta parameters, weight, falloffs, priority, mode) and Distortion
  (RG16F UV offsets, additive, normal-map texture through the material).
- [x] Engine ABI: one merged 16-float block per view per frame; distortion as a renderer target.
  (Revised 2026-12-10: the view is the engine camera matrix, not a view name.)
- [x] Combining several effects: priority + Override / Blend, sum or max per parameter, clamped.

## 5. Later (implementation)

- [x] Core merge (`LbPostProcess.cpp`), Screen node, compiler lowering, host entries and C ABI, tests (2026-12-10).
- [ ] Distortion card and the `.lsl` composite module.
- [x] Unreal Screen block: `ULiberaPostProcessSubsystem` + `FWorldSceneViewExtension::SetupView` change
  `FinalPostProcessSettings` (exposure bias, saturation, contrast, tint, vignette, fringe, colour offset, bloom);
  `Libera.Runtime.PostProcess` (2026-12-10).
- [x] Composite module `Runtime/Shared/Shaders/PostProcess` (distortion, radial blur, aberration, colour;
  Options.x = 0 skips the colour part for Unreal, which applies it natively) (2026-12-10).
- [x] Unreal radial blur: `AddLiberaPostProcessPass` in LiberaGpuRuntime from `PrePostProcessPass_RenderThread`;
  blocks reach the render thread per `FSceneView::GetViewKey()` (`FLiberaPostProcessViewBlocks`).
- [x] Godot: `LiberaPostProcessEffect` (CompositorEffect, POST_TRANSPARENT, RGBA16F colour), players publish entries
  per camera after each advance; bloom not applied yet.
- [x] Unity: built-in command buffer (`CameraEvent.BeforeImageEffects`) and URP 17 `LiberaFxPostProcessFeature`
  (Render Graph compute pass, bloom delta on the volume stack); HDRP not covered.
- [x] HitFlash sample (flash, radial blur, aberration, vignette); MCP sample list and operator skill.
- [ ] Distortion card, the per-view RG16F buffer in each engine (seams: Unreal `FindDistortion`, Godot
  `ensurePipeline`, Unity `TryGetDistortion`), shock-wave sample.
- [ ] Engine acceptance of the passes (Unreal `Libera.Runtime.PostProcess` and `Libera.Runtime.PostProcessViewBlocks`, Godot `post_process_smoke.gd`
  Forward+, Unity `LiberaPostProcessVerification.Run`).
