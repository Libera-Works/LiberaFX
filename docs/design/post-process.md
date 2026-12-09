# Post Process cards (#112)

Status: contract decided 2026-12-10 (before RC); implementation later.

Screen-wide effects driven by an effect's timing: shock-wave distortion, a hit flash, chromatic aberration,
vignette, radial blur, a bloom kick. The contract fixes what the cards output and what the engines receive, so
packages and engine glue do not change shape after RC.

## 1. Two cards

Both are Render Graph renderer cards (node JSON `rendererCards`), so they come from the definitions like every
other card.

### 1.1 Screen card (one per effect place, not per particle)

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

The runtime merges every Screen card that draws in a view into **one block per view per frame** (§3). The engine
reads it after the effects step, alongside the view's camera:

```
libera_effect_world_post_process(world, const float cameraToWorld[16], float fovY, float aspect,
                                 float out[16], uint32_t* activeCount)
libera_spawnable_host_post_process(host, const float cameraToWorld[16], float fovY, float aspect,
                                   float out[16], uint32_t* activeCount)
```

- The view is the camera the engine draws with, passed in the same layout as `libera_render_graph_set_view`
  (the runtime has no view names; one call per drawing camera). The camera gives the distance falloff, the
  screen falloff (frustum from `fovY`, `aspect`) and the projected radial blur centre.
- The Screen card's 16 parameters, weight, falloffs, priority and mode are effect-graph values, evaluated by the
  host step like the Direct Draw matrix rows; the call only merges them (§3).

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

Card definitions and compiler; core merge and C ABI; distortion `.lsl` module; Unreal → Godot → Unity glue;
samples (shock wave, hit flash); docs EN/JA, MCP, tests.
