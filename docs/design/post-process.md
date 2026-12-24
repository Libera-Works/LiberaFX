# Post Process cards (#112)

Status: contract decided 2026-12-10 (before RC), render targets revised the same day; implementation in phases (§5).

Screen-wide effects driven by an effect's timing: shock-wave distortion, a hit flash, chromatic aberration,
vignette, radial blur, a bloom kick. The contract fixes what the cards output and what the engines receive, so
packages and engine glue do not change shape after RC.

## 1. Building blocks

Revised 2026-12-10 (before RC): the dedicated Distortion Renderer card is replaced by **render targets**. A renderer
card does not know where it draws; a **Target** card above it does. Distortion becomes one render target plus one
post-process material, and later screen effects reuse the same pieces.

| Piece | Where | Role |
| --- | --- | --- |
| **Post Process Screen** (`PostProcessScreen`) | Effect Graph, top level | Effect-wide screen values (§1.1) |
| **Target** card | Above renderer cards (CPU Particle, GPU Particle, Direct Draw) | Chooses the buffer its renderers draw into (§1.2) |
| **Render target slot** | Project settings | A named screen buffer and what its channels mean (§1.3) |
| **Material RGBA output** | Engine Material / Procedural Material | The values written into the target (§1.4) |
| **Post-process material** | Project settings + Shader SDK | Reads slots and the Screen block, changes the scene colour (§1.5) |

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

### 1.2 Target cards

```
CPU Particle / GPU Particle / Direct Draw
 ├ Target: Framebuffer          (the default target of a new node)
 │   └ Sprite / Model / Metaball / Ribbon renderers
 └ Target: Render Texture "Distortion"
     └ Sprite / Model / Ribbon renderers (unchanged cards)
```

- Every renderer card sits under exactly one Target. A new CPU Particle, GPU Particle or Direct Draw starts with a
  Framebuffer target (the default behaviour); existing renderers sit under **Framebuffer**; prerelease packages are
  rewritten to that shape (no old-format reader, version policy).
- The Framebuffer target is not mandatory: it can be removed like any other Target (a shock-wave particle with only
  a Distortion target, for example). + Add Target offers Framebuffer when the node has none; at most one Framebuffer
  per node. A node with no targets or no renderers draws nothing, which is not an error (such a particle may exist
  only to write Fields, for example).
- **Render Texture** targets pick a slot by name from the project's slot list (§1.3). A node may hold several Render
  Texture targets, at most one per slot.
- A renderer card is the same card under any Target: the Render Graph, the geometry and the material pin do not
  change. Only the buffer and the blend come from the Target (its slot).
- Card names and eligibility come from node JSON (`rendererCards`, plus a target-card definition), not editor code.
  Menus offer only renderers that the chosen Target can take (#121).

### 1.3 Render target slots (project settings)

The runtime, not an effect, owns the textures. An effect never allocates a screen buffer, so the first play of an
effect does not stall on texture creation, and the game picks formats freely (RG8, RG16F, half size, none at all).

A slot definition (project data, shipped with the engine plugin like the engine definitions of #97):

| Field | Meaning |
| --- | --- |
| `name` | Unique, shown in the Target menu (for example `Distortion`) |
| `channels` | R, G, B, A: label and value range (signed or 0..1); documentation for material authors |
| `blend` | Default blend: Add, Max, Alpha or Multiply (Alpha and Multiply depend on draw order, see Sort Order in §4); a material may override it per draw |
| `clear` | Value at the start of each view (RGBA) |
| `clearMode` | Every Frame (default) or In Use (§4) |
| `depthTest` | Fragments behind the scene depth are discarded (the target sits in the world) |
| `consumer` | The post-process material that reads it (§1.5), or none |

- At most 8 slots per project. The default project defines one: **Distortion** = RG signed UV offset (fraction of
  width, height), Add, clear 0, depth test on, consumer `builtin:distortion-composite`.
- **Runtime binding.** At initialization the game (or the engine glue's defaults) registers an engine texture per
  slot name, per view when it renders several views. Format and size are the game's choice; a material's RGBA is
  narrowed by the texture format.
- **Unbound slot = skipped.** When a slot has no texture, every renderer under a Target with that slot and the
  slot's consumer are skipped for that view. This is not an error; the debugger lists unbound slots that effects use.
- **Editor preview** allocates preview textures from the slot list at full size, RGBA16F.

### 1.4 Material RGBA output

A renderer writes its material's RGBA output, whatever the Target. Nothing on the renderer card sets a strength:
the value is the material's.

- **Engine Material**: whatever the material outputs (free).
- **Procedural Material**: each of R, G, B and A picks its source: an operation's value channel, or a constant.
  The default mapping is the colour (Framebuffer behaviour). Values may be signed; Framebuffer clamps as today.
- **Built-in distortion material** `builtin:distortion-ring`: a Procedural Material preset that writes the
  shock-wave ring (outward from the quad centre, smooth bump at Radius with Width) into RG, scaled by Strength and
  the particle alpha. Radius, Width and Strength are material parameters, so they can be driven through the
  Material pin inputs like any material (#122). A normal-map distortion is a Procedural Material that samples a
  texture and maps RG × 2 − 1.

### 1.5 Post-process materials

A post-process material reads one or more slots and the merged Screen block (§2) and changes the scene colour once
per view. It is a Shader SDK module, so all three engines run the same code.

- `builtin:distortion-composite` (the existing PostProcess module): after translucency, before tone mapping and
  bloom, the scene colour is resampled at `uv − offset × distortionScale` (clamped to the screen);
  `distortionScale` is Screen parameter 15 + 1. V grows down the screen in every engine; Unity's textures start
  with the bottom row, so its composite turns V (Options.z = 1, #489).
- A new screen effect = a new slot + a new post-process material. Renderer cards, Target cards, the package format
  and the Screen ABI do not change.

## 2. Engine ABI

Engines usually play many effect hosts, so the runtime gives each host's Screens for one camera and merges
everything once per view (§3):

```
libera_spawnable_host_post_process_entries(host, const double cameraToWorld[16], const double projection[4],
                                           LiberaPostProcessEntry* entries, uint32_t capacity, uint32_t* count)
libera_post_process_merge(const LiberaPostProcessEntry* entries, uint32_t count, float out[16], uint32_t* active)
```

- The view is the camera the engine draws with, in the same layout as `libera_render_graph_set_view` (the runtime
  has no view names; one call per drawing camera). With the host's Owner Matrix it gives the distance falloff, the
  screen falloff and the projected radial blur centre. `projection` is the camera's projection in host units
  (mode 0 perspective / 1 orthographic, vertical FOV in radians or orthographic height, aspect, near;
  [camera views](camera-views.md), #124): the frustum for perspective cameras, the orthographic height otherwise.
- `LiberaPostProcessEntry` = 16 floats (values), weight (falloffs applied), priority, mode, reserved (80 bytes).
- How the values travel (implemented 2026-12-10): the compiler lowers each Screen to eight FloatX4 rows and two
  Game I/O ports of kind 5 **PostProcess** (`__LFX_POST_PROCESS.<n>.values`, `.control`; the prefix is reserved).
  control = (weight, falloff start, falloff end, screen falloff) (priority, mode, blur centre at effect, 0) (0) (0).
  The root program evaluates them every step like any value; PostProcess ports never raise Game I/O events.

- `out` = the 16 parameters of §1.1 after merging (neutral when `activeCount` is 0, so the engine can skip the pass).
- The block layout is version 1 of the post-process contract; new parameters go after index 15 in a larger block
  with the same first 16 floats.
### 2.1 Render targets in packages and engines

- Every renderer entry in a package carries `target`: `{ "kind": "framebuffer" }` or
  `{ "kind": "renderTexture", "slot": "<name>" }`. The package lists the slot names it uses; the engine resolves them
  against the project's slot list when it loads the package (an unknown name is a load error; an unbound one is
  skipped at draw time, §1.3).
- The engine glue registers textures by slot name and owns the per-view draw: renderers under a Render Texture
  target draw into the bound texture with the slot's blend and depth test, then the slot's consumer runs.

| Engine | Screen block | Render targets and post-process materials |
| --- | --- | --- |
| Unreal | SceneViewExtension (post-process settings blended per view) | SceneViewExtension passes after translucency; textures registered per view |
| Unity | URP Renderer Feature / HDRP Custom Pass (volume weights) | the same feature; RenderTextures registered by the game |
| Godot | CompositorEffect | CompositorEffect; RD textures registered by the game |

All three apply the same shader modules (Shader SDK `.lsl`) for post-process materials, so the result matches.
How a renderer reaches a non-framebuffer texture differs per engine and per draw path (Unreal Procedural Materials
are generated material assets, for example); that is the engine glue's work, phase by phase (§5).

## 3. Several effects at once

Merging is in the runtime core (one function), deterministic, independent of draw order:

1. Cards with Mode **Override** take part only at the highest priority that has any Override card; the
   Override cards there are blended by weight (normalized when weights sum over 1) and **replace** everything of
   lower priority.
2. Then every **Blend** card at that priority or above adds its weighted deltas by the rule in the table (sum or
   max; the blur centre is averaged by blur strength).
3. Each result is clamped to its range (exposure ±8 EV, saturation and contrast −1…4, tint −1…4, vignette and blur
   0–1, aberration 0–0.05, flash 0–64, bloom −1…16, distortion scale −1…4).

Render targets need no merge step: every effect that uses a slot draws into the same per-view texture, combined
by the slot's blend (Add and Max are order independent; Alpha follows draw order). The consumer runs once per view.

## 4. Decisions (RC gate)

- [x] Screen node: 16 delta parameters, weight, falloffs, priority, mode.
- [x] Engine ABI for the Screen: one merged 16-float block per view per frame.
  (Revised 2026-12-10: the view is the engine camera matrix, not a view name.)
- [x] Combining several effects: priority + Override / Blend, sum or max per parameter, clamped.
- [x] Render targets (revised 2026-12-10): Target cards above unchanged renderer cards; named slots in project
  settings (name, channels, blend, clear, depth test, consumer, at most 8); textures owned and registered by the
  runtime, unbound = skipped; material RGBA is the written value; post-process materials consume slots.
- [x] Distortion = slot `Distortion` (RG signed, Add) + `builtin:distortion-ring` + `builtin:distortion-composite`.

- [x] **When a slot is cleared** (decided 2026-12-10): a slot's `clearMode` is **Every Frame** (default; Libera clears
  to `clear` at the start of each view) or **In Use** (the content is kept while any effect writes the slot; when none
  does, Libera clears it and stops its consumer, so a finished effect leaves no stale image). There is no mode where
  Libera never clears. There is no Fade mode either (decided 2026-12-10): a fade is an ordinary draw, a quad covering the
  view placed through the Render Graph's view rows (#94), drawn first (Sort Order) with a Multiply blend. Its material
  outputs the factor `exp(−rate × Δt)`, computed in the Effect Graph from Delta Time and fed through a Material pin
  input (updated every frame, #122), so it is frame-rate independent. The author picks the channels: all of them for
  premultiplied colour, alpha only for straight colour (decaying RGB under a straight-alpha composite fades to black).
  Still open: reading a slot while drawing it (two textures). R2/R3 implement Every Frame; In Use lands with R4.
- [x] **Blend override and Sort Order** (decided 2026-12-10, for the fade above and in general): a slot's `blend` is
  the default; a draw may override it (Add, Max, Alpha, **Multiply**). Implemented (#129): the override is the
  renderer's **Slot blend** (hidden-ish `targetBlend` parameter next to `renderTarget`, shown in the Inspector and
  enabled only under a Render Texture target), written as `target.blend` in the package. It lives on the renderer, not
  the Procedural Material, so Engine Materials and shared materials work the same way; under the Framebuffer the
  renderer's own blend applies. Every renderer has a **Sort
  Order** (int, default 0); within a target, lower draws first, ties keep the package order. The Framebuffer target
  uses Sort Order for translucent ordering where the engine allows it.

## 5. Later (implementation)

- [x] Core merge (`LbPostProcess.cpp`), Screen node, compiler lowering, host entries and C ABI, tests (2026-12-10).
- [x] ~~Distortion Renderer card~~ (D1, 2026-12-10; replaced by render targets before release). Its Shader SDK
  module `Distortion` becomes the body of `builtin:distortion-ring`.
- [x] Unreal Screen block: `ULiberaPostProcessSubsystem` + `FWorldSceneViewExtension::SetupView` change
  `FinalPostProcessSettings` (exposure bias, saturation, contrast, tint, vignette, fringe, colour offset, bloom);
  `Libera.Runtime.PostProcess` (2026-12-10).
- [x] Composite module `Core/Shared/Shaders/PostProcess` (distortion, radial blur, aberration, colour;
  Options.x = 0 skips the colour part for Unreal, which applies it natively) (2026-12-10).
- [x] Unreal radial blur: `AddLiberaPostProcessPass` in LiberaGpuRuntime from `PrePostProcessPass_RenderThread`;
  blocks reach the render thread per `FSceneView::GetViewKey()` (`FLiberaPostProcessViewBlocks`).
- [x] Godot: `LiberaPostProcessEffect` (CompositorEffect, POST_TRANSPARENT), players publish entries
  per camera after each advance. #387: every drawing camera of the effect's world (`viewports::drawing()`, #386) gets the
  entries of its own place, unless the game names a camera. Bloom (`LiberaFxGodotPostProcessBloom`): Godot's glow runs after
  the composite, from the Environment, so a camera with a bloom change draws with a copy of its Environment
  (`camera_set_environment`), which follows the original every frame; the game's resource is never written. Comparing its 98 properties
  costs at most about 0.01 ms of CPU time for each such camera and frame (11 µs measured from GDScript on a desktop).
  Forward+ computes the composite. Mobile's scene colour cannot be written by a compute shader, so there the same
  arithmetic (`PostProcessColour.lsl`) is drawn as a full-screen triangle into a copy and the copy back
  (`LiberaFxGodotPostProcessDraw`, module `post-process-draw`). Its 10 bit colour stores half the light: Options.w undoes
  that before the maths and does it again after it. Below a light of 2 both renderers give the same picture
  (`post_process_views_smoke`); above it the light is cut. On a desktop GPU the two draws were lost in the noise (about
  0.1 to 0.2 ms at 1920 × 1080); on a phone nothing has been measured. Without a Screen or a Distortion draw no
  compositor effect is added.
- [x] Unity: built-in command buffer (`CameraEvent.BeforeImageEffects`) and URP 17 `LiberaFxPostProcessFeature`
  (Render Graph compute pass, bloom delta on the volume stack); HDRP not covered.
- [x] HitFlash sample (flash, radial blur, aberration, vignette); MCP sample list and operator skill.
- [x] R1 core: slot list in project settings, Target cards, `target` in packages, Procedural Material RGBA output
  mapping, `builtin:distortion-ring`, editor menus (#121 rule), docs EN/JA, MCP, tests and fixtures (2026-12-10).
  As built: slots live in the active team project's file (the user's Project settings file, a full path,
  usually `project.lfxsettings`, `renderTargetSlots`, #216; unset: one local default file; defaults and the two
  target-card definitions in `Editor/Assets/RenderTargets/RenderTargets.json`); a renderer's Target is its hidden
  `renderTarget` string (`""` = Framebuffer, else a slot name), card eligibility is `rendererCards.<place>.targets`
  in node JSON; each scope's render configuration lists `renderTargetSlots`; the RGBA mapping is lowered to pixel
  operation 46 (Output Channels) and the ring is operation 47 (Distortion Ring, `LiberaDistortionRing`). Engines get
  slot names from packages only: shipping the full slot list to engine plugins is R2. `--render-targets`,
  `--render-target-fixtures`.
- [x] R2 Unreal: slot registration API, Render Texture draws for sprites (CPU / GPU / Direct), the consumer pass.
  The plugin ships `Resources/RenderTargets.json` (a copy of the Assets file; `--render-targets` checks it) and reads
  a project override from `ULiberaRenderTargetSettings` (Auto Create Default Slots on by default: RG16F when only R
  and G carry labels, else RGBA16F). `ULiberaRenderTargetSubsystem` (world) binds a slot to a pooled per-view texture
  (format, resolution scale) or a game `UTextureRenderTarget2D` (drawn at view size, resampled into it per view);
  unbound slots skip their renderers and consumer. Drawing is a Libera RDG raster pass from the post-process view
  extension's `PrePostProcessPass` (after translucency, before tone mapping): Shader SDK module `RenderTargetSprite`
  (unreal output only until R3) draws one quad per instance, depth-tests against scene depth in the pixel shader,
  and shades with the Procedural module's material evaluator (`LiberaPixelMaterial.ush`), so Procedural Materials
  need no engine material; a default sprite writes its instance colour. CPU / Direct sprites upload their instance
  rows per frame; GPU sprites build theirs per view on the render thread (`GetRenderTargetSpriteSource`). The
  Distortion slot texture then feeds `AddLiberaPostProcessPass` (resolution scale aware). Models, Ribbons,
  Metaballs and Engine Material sprites under a Render Texture target draw since #132 (R4, below). Test:
  `Libera.Runtime.RenderTargets` (`-LiberaRenderTargetFixtures`).
- [x] R3 Unity (#131): built-in (camera command buffer at `BeforeImageEffects`, `_CameraDepthTexture`) and URP 17
  (`LiberaFxRenderTargetPass`, an unsafe Render Graph pass after the transparents; the composite pass imports the
  Distortion slot). `LiberaFxRenderTargetSlots` mirrors the Unreal registration API and ships
  `Runtime/Resources/LiberaRenderTargets.json`; slot textures are per camera. `RenderTargetSprite` gains a unity
  output (blend state `dynamic`: the slot or override blend is set on each draw's material) and reads the procedural
  sprite pixel interpreter. CPU / Direct sprites reuse their uploaded instance buffers; GPU sprites dispatch their
  per-camera instances when the slot pass is prepared. InUse keeps a camera's slot texture while drawn. Test:
  `LiberaRenderTargetVerification.Run`.
- [x] R3 Godot (#131): `RenderTargetSprite` gains a godot output (`src/Gpu/Shaders/LiberaRenderTargetSprite.h`; the
    pixel interpreter is now `Procedural/PixelInterpreter.lsl`, shared through the new per-backend `imports`).
    The GDExtension embeds `RenderTargets.json` (a copy, checked by `--render-targets`); `LiberaRenderTargets`
    (static methods) binds slots (auto default slots, format + resolution scale, or a game RenderingDevice texture).
    Players submit CPU / Direct sprites (batch rows, channels, material read back from the ShaderMaterial) and GPU
    sprites (the MultiMesh buffer and `spriteCustom`, no copy) to a mutex registry per frame; their scene instances
    are hidden. `LiberaPostProcessEffect` draws every bound slot of its view first (`RenderTargetPass`: one pipeline
    per blend, ordered by `target.order`, depth test against the view's depth texture) and feeds the Distortion slot
    to the composite (a distortion without a Screen runs the composite with a neutral block). In Use
    is implemented here: kept while draws exist, cleared once when none. Test: `render_target_smoke.gd` (game
    texture read back and upright, scene distorted, nothing drawn into the scene).
- [ ] R4 shock-wave sample; Ribbon and Model under Render Texture targets in each engine; Engine Materials into
  Render Texture targets in each engine.
  Godot done (#132): Model and Ribbon renderers (CPU, Direct, GPU, GPU Ribbon Renderers) and Engine Material sprites
  draw through a layer view per camera and slot (`LiberaFxGodotRenderTargetLayers`, main thread;
  `LiberaFxGodotRenderTargetLayerPass`, render thread). Their RenderingServer instances sit on the slot's visibility
  layer (bit 20 + slot index, outside Godot's default 20-layer cull mask); before each frame a RenderingServer
  viewport (child of the camera's viewport, so it renders first) with a camera copying the main camera sees only
  that layer, on a black transparent background without ambient light. `LiberaRenderTargetLayerEffect` on its
  compositor writes the main view's previous-frame depth into the layer depth (reversed z, keep the nearer) before
  the opaque and the transparent pass, and copies the linear pre-tonemap colour after the transparent pass. The
  main slot pass composites the layer once per slot (blend of the first layer renderer, at its order; all-zero
  texels discarded). Lights: the layer camera's cull mask would also cull every scene light (a light shows for the
  cameras whose cull mask holds one of its layers), so each directional, omni and spot light of the world that the
  main camera sees is mirrored onto the slot's layer, one set per scenario and slot: a light base of its own (Godot
  lights one instance per base) whose settings and transform are copied every frame, looked up again when the scene
  tree changes. Limits: in-layer blending is the materials' own, except in a slot that adds, where a Procedural Material adds its RGBA as it is (`surface::kLbSlot`, #489); lit materials get lights but no ambient;
  depth test and signed values need Forward+; materials with the depth test off ignore it. CPU, Direct and GPU
  metaball surfaces take the same layer (their instance / MultiMesh node on the slot's layer).
  Test: `render_target_smoke.gd` with `slot-direct-model`, `slot-direct-ribbon`, `slot-gpu-model`,
  `slot-engine-material`, `direct-metaball-distortion`, `gpu-metaball-distortion` (`--render-target-fixtures`; the
  metaball runs add a directional light, as the built-in surface is lit and the layer view has no ambient light).
  Unity done (#132): `LiberaFxRenderTargetDraw` is the per-slot registry (sprites and the new
  `LiberaFxRenderTargetMeshDraw`). Renderer submissions (CPU / Direct models, ribbons, metaballs, Engine Material
  sprites), GPU models, GPU metaballs, GPU Engine Material sprites and GPU topology ribbons under a Render Texture
  record CommandBuffer draws with their own material into the slot texture plus a slot depth buffer. The depth is
  filled from the camera depth by the Shader SDK module `RenderTargetDepth` (new raster state `depthOutput`: the
  pixel result's x is written as SV_Depth / gl_FragDepth, colour masked), or cleared when the slot does not
  depth-test. The slot or override blend is set on a cached material copy through whichever of `_BlendOp`,
  `_SrcBlend`, `_DstBlend` (and `_Libera*` / alpha variants) exist; a fixed-blend shader keeps its own blend, and
  the shader's own ZTest is used. `LiberaProcedural`, `LiberaMetaball`, `LiberaSprite` and `GpuTopologyDraw`
  (blend `dynamic`) expose these properties. Test: `LiberaRenderTargetVerification.Run` (mesh slot checks with a
  hand-made `Libera/Metaball` submission, plus the model, GPU model, ribbon, Engine Material sprite and Direct / GPU
  metaball fixtures from `--render-target-fixtures`).
  Unreal done (#132): a native primitive whose placement names a slot (`FLiberaDrawPlacement::Slot`) stays in the
  scene (GPU Scene instances, mesh gathering) but out of every scene pass (main, depth, shadows, captures, ray
  tracing) and registers a mesh source with the world's registry (`LiberaNativeRenderTargets`). Static proxies (CPU /
  GPU / Direct models, Engine Material sprites) give their LOD 0 static batches; the dynamic proxy (CPU / Direct
  ribbons, metaball surfaces) gives the batches it added to the view's collector (captured per view render, stamped
  in `PreRenderView`). The slot pass (`LiberaGpuRenderTargetMeshes.cpp`) draws them with a mesh material shader
  (`LiberaRenderTargetMeshes.usf`: emissive → RGB, opacity → A; unlit or translucent Surface materials on the local
  or instanced static mesh vertex factory only, others logged once and skipped) through `AddSimpleMeshPass`, with
  the hardware depth test against scene depth (a point-sampled copy when the slot is scaled), interleaved with sprite
  draws in `target.order`. In Use: each (slot, view key) keeps its pooled texture while draws exist and drops it when
  none, so the slot clears once and the consumer stops (views without a view state behave as Every Frame);
  `SetLiberaRenderTargetSlots` replaces the slot list (tests). A GPU ribbon draws there as a surface;
  without a material, whose strip pass draws into the scene only, with the unlit vertex color (`builtin:slot-ribbon`). Test: `Libera.Runtime.RenderTargets` (the `--render-target-fixtures` mesh
  fixtures, host bindings to an unlit material, the Direct / GPU metaball fixtures with the built-in unlit surface,
  and an In Use run).
  Metaball cards under a Render Texture target (#132, decided 2026-12-11): `CpuParticleMetaballRenderer` (CPU and
  Direct cards) and `GpuParticleMetaballRenderer` declare `targets: [framebuffer, renderTexture]`, so + Add Renderer
  and + Add Target offer them under a slot and `RenderTargets.Resolve` accepts them. The compiler already wrote the
  `target` of CPU metaball payloads and GPU `builtin:metaball` bindings, and all three engines already routed
  them (Unreal: the dynamic proxy's batches; Unity: `LiberaFxRenderTargetMeshDraw`; Godot: the layer view). Fixtures
  `direct-metaball-distortion.lfxp` (the DirectMetaball sample at (1, 2, 3)) and `gpu-metaball-distortion.lfxp`
  (`RenderTargetMeshFixtures`), checked by `--render-targets` and each engine's slot test.
  Samples done (#132, `Editor/Services/Samples/ParticleSamples.RenderTargets.cs`): `DistortionShockwave` (a CPU particle,
  one quad every 2 s, Render Graph grows the quad and fades alpha, `builtin:distortion-ring`) and
  `DistortionTrailFade` (a Direct Draw ring that its Draw Matrix moves on a circle, Strength `0.16 × (1 − f)`, plus a Direct Draw fade
  quad first in the slot with blend override Multiply: Render View places it at twice the near distance and sizes it
  to cover the view; a Constant Procedural Material mapped to RGBA takes `f = exp(−1.5 Δt)` from Delta Time through
  its pins). Samples cannot carry project slots, so the trail needs the user to set the Distortion slot to InUse
  (documented in render-targets.md §Samples); both compile against the default slot list, so the past-asset run
  checks them. Checked by `--particle-samples` and frozen in `Tests/PastAssets`.
- [ ] Engine acceptance of the passes (Unreal `Libera.Runtime.PostProcess` and `Libera.Runtime.PostProcessViewBlocks`, Godot `post_process_smoke.gd`
  Forward+, Unity `LiberaPostProcessVerification.Run`).
