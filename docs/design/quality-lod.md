# Quality and LOD (#146, #185)

Status: design, 2026-12-15. It replaces the open questions of `effect-lod.md` (#109 draft) for what ships before RC;
the parts of that draft not taken here stay ideas (§9).

## 1. What exists today

| Part | Where | What it does |
|---|---|---|
| Quality tier | `HostQualityTier` Low, Medium, High, Ultra, Cinematic (Core `LbHostSignalContext.h`); C ABI `libera_instance_set_quality`, `libera_spawnable_host_set_quality`, `libera_render_graph_set_quality` | one tier per world, live; "not provided" reads High (or the profile's `defaultTier`) |
| Scalability node / Quality Tier node | CPU graphs, GPU Spawn/Update, Render Graphs (`scalability.md`) | five values, one per tier; changes **values**, never structure |
| Platform profile | `.lfxprofile`, Core parser | hard caps per platform, optional per-tier caps |
| Unseen draws | `LbDrawVisibility.h` (#135) | a card nobody saw for 2 frames stops building render data; simulation runs |
| Where the tier comes from | Unreal `LiberaQualityContext.cpp` reads `sg.EffectsQuality`; Unity `UnityHostQuality.Read` maps `QualitySettings.GetQualityLevel()`; Godot player `quality_tier` | Unreal and Unity read the engine's own setting (against the 2026-12-12 decision) |
| Editor preview | timeline **Quality** selector: Engine, Low … Cinematic | "Engine" means the engine's own setting |
| LOD | — | none: no distance, no per-instance level, no budget |

## 2. Decisions this design builds on

From #146 (2026-12-12) and #185 (2026-12-14):

1. **Same level = bit-identical.** The quality tier, the LOD level and the times they change are *inputs*. Within one
   level, CPU results are identical across platforms (#144).
2. **LIBERA's own quality setting.** The game passes the tier; no engine reads its engine's quality setting. A game
   that wants to follow `sg.EffectsQuality` or Unity's quality level maps it itself, in a few lines of glue.
3. **Quality and LOD act on drawing only** (this stage). Which draw nodes draw is chosen per quality and per distance;
   the simulation is not changed, so rule 1 holds without any new determinism work.
4. **LOD = distance only**: from the camera to the instance origin (Owner Matrix), with hysteresis. Not screen area,
   not per particle.
5. **One project-wide list of quality tiers** (project settings); the game passes the tier number.
6. **Draw order stays in the Draw Stack.** The quality/LOD screen only says *whether* a draw node draws.
7. **Nothing set = today's behaviour.** A new draw node is in every quality's "All LODs".

## 3. The model

```
effective draw set of a scope instance =
    the draw nodes listed for (quality tier q, LOD level of this instance under q)
```

### 3.1 Quality tiers

- Five tier slots, as today (index 0–4, Core enum unchanged, Scalability keeps five values).
- The project settings file (`project.lfxsettings`, #216) gives each slot its **display name** and marks which slots the
  project uses and its **default tier** (used by the editor preview and as the recommended value for the game).
  Shipped default: Low, Medium, High, Ultra, Cinematic; default High. *(Product choice Q1, §10.)*
- The runtime only sees the index. Names never enter packages.

### 3.2 LOD levels (per effect, per quality)

A scope is the effect root or a Spawnable Group (each instance has its own origin, like Sort Groups, #130).

Decided 2026-12-16 (#247): the effect has **one** set of bands per tier; every scope compiles with it and each scope
instance still measures its distance from its own origin. (Before #247 each Spawnable Group had its own bands.) Only an
Effect node copy keeps its own effect's bands, because the memberships inside the copy count them.

For each quality tier the effect has an ordered list of **LOD bands** (`maxDistance` in metres, strictly increasing).
There is **no design limit on the number of bands**; Core only rejects more than 64 per tier (a documented validation
limit against corrupt data, `kLbMaxLodBands`).
A band covers `[previous maxDistance, maxDistance)`; the first starts at 0. Distances beyond the last band are covered
by no band.

Membership of a row of the Quality and LOD table (a renderer card, a draw holding cards, a Spawnable Group), per
quality tier:

- **All LODs** (default): draws at every distance.
- **Bands**: draws only while the instance is inside one of the listed bands.
- **Not listed** under a tier: never draws at that tier.

A card draws where it **and every row above it** draw (the parent rule, #247): the compiler meets the memberships of
the card, its draw and its Spawnable Groups. Rows above an Effect node copy (and the copy's own row) count only as on or
off at a tier, because the rows inside count the copy's own bands.

So "the bonfire draws its distortion only within 20 m on High and never on Low" is: Distortion card in High's band
`~20 m`, removed from Low.

### 3.2.1 LOD presets (project)

Decided 2026-12-15: the project settings file (`project.lfxsettings`, #216) holds **named LOD band presets**, for
example "Small hit FX: 10 / 30 / 60 m" and "Big explosion: 50 / 150 / 400 m":

```json
"lodPresets": [ { "id": "<guid>", "name": "Small hit FX", "bands": [10, 30, 60] } ]
```

- Per tier, the effect's bands are either **a preset** (`{ "preset": "<id>", "bands": [copy] }`) or **custom**
  (`{ "bands": [...] }`). The editor offers the preset picker plus "Custom".
- Like a linked Graph Group: the effect keeps the preset's id **and a copy of its bands**. Compiling (editor, live
  preview, converter) uses the preset's **current** bands from the project settings, so an effect picks up a changed
  preset on its next compile; without the project file (a teammate without the shared path, samples, `--embedded-groups`)
  the copy is used and the compiler warns once. Saving the effect refreshes the copy.
- The package holds only the resolved distances (**baked**): the runtime never reads the project file.
- Membership refers to bands by index. When a preset change removes bands, memberships in removed bands are dropped
  at compile with a warning ("C was only drawn in band 4 of tier High; that band no longer exists"); added bands start
  empty.
- A deleted preset: the copy is used and the scope turns "Custom" with a warning, like a missing library asset.

### 3.3 Hysteresis

One value per effect (written into every scope; #247), **`lodHysteresis` (fraction, default 0.1)**: an instance moves to a farther band when its
distance reaches `maxDistance × (1 + h)` and back to the nearer one when it falls below `maxDistance × (1 − h)`.
The current band is per instance; a new instance takes the band of its first distance without hysteresis.

### 3.4 Distance and views (LOD per view)

Decided 2026-12-15 (Q3 b): **each view draws with its own LOD band.** In split screen the near player's view shows the
near band and the far player's view the far band of the same instance. The simulation is shared and untouched; only
which draw nodes are *submitted to which view* differs.

- `d(view) = |viewPosition − instance origin|`, in metres of the effect's coordinate basis (#204).
- A **view** is whatever the engine renders a scene view for: a player camera, a split-screen view, a scene capture
  or a render-texture camera. Each has a stable **view key** from the engine.
- **Band per (instance, view)**: the hysteresis state is kept per view key. A view seen for the first time takes the
  band of its distance without hysteresis; a view not rendered for 60 frames is forgotten.
- The result per draw node is a **view mask**: the draw is submitted to view v when it is enabled at (tier,
  band(instance, v)). The tier is the same for every view.
- Cost: the per-view decision is a distance, a compare and a small map lookup per (instance × view × scope) per frame,
  not per particle. Render data (instances, Render Graph results) are built **once** and shared by every view that
  draws the card; a card enabled in no view is still built and only hidden; skipping its build is #236.

### 3.5 How each engine filters per view

| Engine | Mechanism | Engine objects |
|---|---|---|
| Unreal | Per-view hiding tokens, like the Render View tokens (#128): each definition with `drawLevels` gets one token per entry (`LiberaLodViews::Register`). The view extension's `SetupView` computes the band of the view's distance to the owner anchor at the current tier (hysteresis per (scope, view key)) and adds the tokens of disabled entries to `FSceneView::HiddenPrimitives`; the proxies (`GetViewRelevance`) and the GPU ribbon passes check their token as they check the Render View token. Scene captures and split-screen views are just views. | Decals and render-target slot submits draw while some view drew the entry in the last two frames (`DrawnAnywhere`) |
| Unity | Draws are already submitted per camera. `LiberaFxLodViews.Draws(camera, sort, owner)` runs in the per-camera visibility check of CPU submissions (`LiberaFxRenderSubmission.IsVisibleTo`), the GPU billboard draw and each GPU topology draw: band of the camera's distance to the scope owner (Core's `libera_lod_band_for`, hysteresis keyed by (owner, scope, camera)). Draws whose entry is not limited at the current tier skip the check. | Decals: placed while some camera's band drew them in the last two frames (`DrawnAnywhere`) |
| Godot | Render layers. LIBERA reserves a range of visual layers (project settings `libera_fx/lod/first_view_layer`, default 13, and `libera_fx/lod/view_layer_count`, default 8: layers 13–20; the range must stay in layers 1–20 because LIBERA's render-target layers (21–28) and Render View layers (29–32) use the rest of the 32 bits). Once per process frame the current 3D camera of the root viewport and of every SubViewport gets one bit of the range; its cull mask keeps only that bit of the range. A Framebuffer draw limited at the current tier gets as layer mask the bits of the cameras whose band includes it (a non-Game Render View draw: only cameras that draw that view); other draws keep their layers. A camera beyond the range's size sees no limited draw (logged once). | CPU sprites/models/metaballs, CPU ribbons, CPU and GPU decals and GPU nodes update their mask every frame (decals are per camera here, since Godot culls them by layer). Render Texture draws: a layered slot draw sits on the slot's layer while any camera's band draws it, else on no layer; sprite slot submits are skipped then (`lod_renderers_smoke`) |

The engine's rendered cameras are the views (Unreal: all scene views; Unity: every camera that renders the scope's
layer; Godot: the 3D cameras of active viewports). An explicit view list for games that render through their own
pipeline is not built; it would be a follow-up.

Known limit, the same in every engine: a Render Texture slot is a scene-wide texture, not per camera, so a limited
draw under a slot draws into it while any camera's band draws it (and Unreal and Unity place decals the same way).
## 4. Runtime

### 4.1 Package (format version stays 1)

The scope's render configuration (`render_config` JSON, read by `libera_render_describe`) gains:

```json
"drawLevels": {
  "hysteresis": 0.1,
  "tiers": [ [], [], [20, 60], [], [] ],
  "entries": [ [false, false, true, true, true], [false, false, [0], true, true] ]
}
```

and every renderer's `target` payload (CPU, Ribbon, Direct and GPU renderer bindings alike) may name its entry:
`"target": { "kind": "framebuffer", "group": 0, "order": 2, "levels": 1 }`.

- `tiers`: per tier slot the resolved band distances (presets are baked, §3.2.1).
- `entries`: distinct memberships; per tier `true` (every distance), `false` (never) or a list of band indices.
  Renderers with equal memberships share one entry.
- Absent `drawLevels`, or a target without `levels`: draws at every tier and distance (rule 7). The compiler writes
  `drawLevels` only when at least one renderer of the scope is limited.
- Why an entry index on the target and not a node id: CPU draws are identified by their particle system and GPU
  renderers by their GPU system; the target is the one payload every renderer kind already writes per card.
- Validation (Core): ≤ 64 bands per tier (`kLbMaxLodBands`, a corrupt-data limit, not a design limit), distances finite,
  > 0, increasing, ≤ 1e9 m; band indices in range; ≤ 4096 entries; a target's `levels` names an existing entry;
  hysteresis 0–0.5. Anything else is `InvalidBinary` at load.

### 4.2 Core

- `liberafx/LbDrawLevels.h` (`liberafx::levels`): `DrawLevels` (parsed into `RenderDescription::levels`; each
  `Draw::target.levels` is its entry), `bandFor(bands, distance, previousBand, hysteresis)`, `enabled(levels, entry,
  tier, band)`, `limited(levels, entry, tier)` (only limited draws need a band per view) and `ViewBandTracker` (the
  hysteresis state per (instance key, view key); views not asked about for 60 frames are forgotten).
- `LiberaDrawInfo` is not changed. C calls: `libera_render_description_lod_bands` (a tier's bands and the
  hysteresis), `libera_render_description_draw_levels_entry` (a described draw's entry),
  `libera_render_description_level` (enabled / limited for an entry, tier and band) and `libera_lod_band_for`
  (the band with hysteresis; the C host keeps the previous band per view) — the same rule for #139 custom engines.
- The engines apply it per view (§3.5). A draw disabled in a view **draws nothing in that view** — unlike the unseen
  skip, which keeps stale data visible. A draw disabled in every view is not built.
- The simulation, events, signals, Fields and readbacks are untouched: a disabled draw still has its particles.
  Render Graphs of a disabled draw are not evaluated.

### 4.2.1 Editor data (as stored)

- Rows: hidden parameter `drawLevels` (`""` = every tier and distance, else the five-entry JSON array as in
  `entries`) on renderer cards, on Spawnable Groups (declared) and on draws (CPU Particle, GPU Particle, Direct Draw:
  written by the screen when first changed). The compiler's LOD pass (`DrawLevelsLowering`, after the draw order pass)
  meets each card with the rows above it (`DrawLevelsTree.Effective`) and rewrites the card's parameter into the entry
  index the target writes.
- Bands: `LodLevels` on the effect root (`{hysteresis, tiers: [{preset?, bands}] × 5}`), written into every scope at
  compile. An Effect node's copy carries its effect's root settings in the derived hidden `lodLevels` (refreshed with
  the copy, like its Sort Groups); a `lodLevels` stored on an authored Spawnable Group before #247 is ignored (format
  version 1, changed in place).
- `DrawLevelsLowering.Notes` lists what a compile would note (a preset missing from the project, a membership in a
  removed band); the converter prints them, the editor screen shows them.

## 5. Editor (#185, #247)

- **Root card "Quality and LOD"** under the Draw Stack card (Effect → Draw Stack → Quality and LOD). Summary: tiers in
  use, LOD bands, rows limited somewhere. The screen and list parts do not depend on the root card (a future Draw card
  can host them, #185 comment).
- **The screen (#247, decided 2026-12-16)**: one table for the whole effect, two parts.
  - **Quality Profiles**: rows = draws (CPU Particle, GPU Particle, Direct Draw) with their renderer cards below, and
    Spawnable Groups with their own rows below (Group ▶ draw ▶ card); one check per used tier (on = every distance,
    off = never). The **parent rule**: a row off at a tier greys out the checks below it there. No "not drawn" text;
    a small "LOD" mark shows a row limited to some LODs. Rows fold with ▼ / ▶.
  - **LOD**: one card per used tier, side by side, with "+ LOD" (20 m first, then twice the last border). **No LOD by
    default**: a tier without bands draws its checked rows at every distance. Selecting a card puts its editor in the
    **Inspector** (the main window's Inspector through `ActiveGraphProvider.ActiveGpuInspector` with a heading; inline
    under the cards without a main window): preset picker or Custom, each LOD's range with its far distance (edit,
    remove), "+ LOD", hysteresis, then per LOD and "beyond the last LOD" the rows on at that tier with a check. The
    parent rule holds per LOD; beyond the last LOD a row draws only while it is on in every LOD (stored as "every
    distance"); a row keeps at least one LOD (turning it off entirely is the Quality Profiles check).
  - Rows inside an Effect node copy are shown read-only; the copy's own row is on / off per tier.
  - One undo step per action. Band edits keep rows on their distances; a tier left without bands turns limited rows
    back to every distance.
- **Bands per tier**: a picker with the project's LOD presets and "Custom". Custom bands are edited in place (add,
  remove, distance); choosing a preset shows its distances read-only (choose Custom to copy them).
- **Project settings**: a "LOD presets" list (name, distances) next to the render target slots and shared point names.
- **Preview**: the timeline's Quality selector lists the project's tier names (the "Engine" entry is removed: no
  engine setting is read any more) and gets an **LOD distance** override (Auto = from the engine camera, or a fixed
  distance) sent to connected engines.
- **MCP**: `libera_quality_lod` (read the bands and the table's rows; set bands or a preset per tier, hysteresis, a
  row's membership by `nodeId`, refused under an off parent or inside an Effect node copy) and
  `libera_project_settings` gains the LOD preset list. Operator skill section.

## 6. Determinism

- Drawing is not part of the deterministic state. Quality/LOD here change only what is drawn; simulated values do not
  depend on the camera. Rule 1 holds trivially.
- Scalability nodes keep their meaning (tier is an input).

## 7. Tests

- Core: parse/validate `drawLevels`; band selection with hysteresis (approach, retreat, jitter at the border); tier
  removal; defaults when absent.
- .NET: authoring model (new draw → all tiers' All LODs; delete → removed everywhere; move; serialize), package
  writer, MCP, the screen (UI test), preview override; presets: a reference compiles to the current preset bands, a
  changed preset changes the package on the next compile, a missing project file uses the copy with a warning, a
  shrunk preset drops memberships with a warning, many bands (e.g. 20) work.
- Engines (Unreal, Unity, Godot): one fixture effect with three cards: A (all), B (High only, All LODs), C (High, band
  `~20 m`). At High and 5 m: A, B, C drawn; at High and 30 m: A, B; at Low: A only. Plus hysteresis at 20 m ± 1.
  **Two views** at 5 m and 30 m in the same frame: C is drawn in the near view only, A and B in both.
  Plus: the engine's own quality setting is not read.

## 8. Stages

1. Design (this file).
2. Explicit quality API in the three engines; drop engine-setting reads; editor Quality selector names from the
   project; docs.
3. Data model + package + Core selector + C ABI; .NET and native tests.
4. Engine glue (LOD views, disabled draws) + engine tests.
5. Editor screen + root card + preview distance + MCP + docs.

Progress (2026-12-15): stages 1–3 done (1894aec8/866ee917 design, 4b2f56b5 quality API, 75b41ca5 Core + C ABI,
487ff40e editor data + package). Stage 4 (engines) done in 93733d11: Unreal per-entry hiding tokens
(`Libera.Runtime.LodViews` passes, captures at 5 m / 30 m), Godot reserved LOD view layers (`lod_view_smoke` passes on
forward_plus, mobile, gl_compatibility), Unity per-camera check (`LiberaLodViewVerification`; run pending). Stage 5 in
progress: `DrawLevelsEdits`, the Quality and LOD page of the Draw Stack screen + root card, `--quality-lod` edits and
screen tests pass; MCP `libera_quality_lod` / `libera_quality_settings` written. Left: project settings LOD preset UI,
preview LOD distance override, docs EN/JA, operator skill, final Select-Tests runs.
Coordinator review (2026-12-15): the Godot gaps closed: CPU ribbons, CPU/GPU decals and render-target layers follow
LOD (`lod_renderers_smoke`), the reserved layer count is configurable (`libera_fx/lod/view_layer_count`); Settings ▸
Quality and LOD edits tier slots and presets (771b1682). Preview LOD distance (9f69d108 and after): the timeline's LOD
distance field sends `preview_lod_distance` (metres, −1 = Auto) before each program like the tier; Unreal
(`LiberaLodViews::SetDistanceOverride`), Unity (`LiberaFxLodViews.DistanceOverride`) and Godot's package preview
(`LiberaFxQuality.set_lod_distance`, restored on close; `package_preview_smoke`) use it instead of each camera's
distance.

## 8.1 Simulation Stop and skipped builds (#231, #236; #232 not done)

Status: done 2026-12-16 (batch 5). Rule 3 of §2 ("quality and LOD act on drawing only") gets one opt-in exception:
a row set to **Stop** also stops its simulation where it is off. Rule 1 still holds: the tier is an input applied at frame
boundaries, so the same tier sequence gives bit-identical results.

### 8.1.1 Spawn amount per tier is not a feature (#232, decided by the user 2026-12-16)

No spawn multiplier per tier or LOD. Why: the spawn amount is decided in the Update stage, before the cameras of the
frame are known, and with split screen or VR (two eyes) several views share one simulation, so "which view's level
decides the amount" has no answer the system can give. The intended way is **one draw per tier**: separate Direct
Draw / CPU Particle / GPU Particle nodes (each with its own spawn settings), switched by the Quality Profiles checks,
with **Stop** (§8.1.2) on those rows so the draws off at a tier cost nothing, and #236 (§8.1.5) so no render data is
built for them. Each draw simulates deterministically at its own tier; each view only picks which draw to show.
Scalability nodes remain the way to scale a value inside one draw.

The same rule binds §8.1: **nothing decided per view changes a simulation that views share.**

### 8.1.2 Hide or Stop (#231)

Spawnable Group, CPU Particle and GPU Particle rows get one setting, **When off**: **Hide** (default, today's
behaviour: only drawing stops, the simulation runs) or **Stop**. Cards and Direct Draws only draw, so they have no
setting. A Stop row is stopped where its **effective** membership (the row met with every row above it, §3.2) is never at the
**current tier** (§8.1.3):

- **Spawnable Group, Stop:** at the advance boundary where the group turns off, its running instances end (an ordinary
  forced stop: no Destroy, no Owner Destroy; their particles and their own children go with them). While off, spawn
  requests for the group are dropped. Nothing is replayed when it turns back on: the next spawn request creates an
  instance as usual. (A group spawned once at the start does not come back; use Hide for those, or one draw per tier
  in the root, §8.1.1.)
- **CPU Particle, Stop:** while off the system is not simulated and has no particles (they end at the boundary,
  journalled as deaths; its spawn carry, bursts and pending work restart). Its clock and emission total follow the
  effect while it is off, so when it turns back on it starts empty at the effect's current age and spawns from there
  without a catch-up (a Burst at age 0 does not refire).
- **GPU Particle, Stop:** the same, done by each engine's GPU step: Core answers whether the system is stopped
  (`SpawnableHost::gpuSystemStopped`, C `libera_spawnable_host_gpu_system_stopped`); while it is, the engine does not
  simulate it, drops its bursts and, on the first stopped frame, clears its particles, spawn carry and cursor. Its clock
  keeps following the effect (Unreal `ULiberaGpuEffectRuntime::HoldStopped`, Unity `LiberaFxRenderScope.HoldStopped`,
  Godot `PackageGpuRenderer::advance`, which uses the host's time).
- Signals, Fields, topology and readbacks that read a stopped row see it empty. A row set to Stop only makes sense when
  nothing relies on its simulation while it is off; the default stays Hide.

### 8.1.3 Stop follows the tier only

- Stop is decided by the host's **quality tier** (the game's, else the project default; the same tier the Scalability
  nodes read), which is one value per world. A Stop row is stopped while its effective membership is **never** at that
  tier (its check off in Quality Profiles, or a row above it off).
- **LOD bands never stop a simulation** (§8.1.1): bands are decided per view, and views share the simulation. A row
  limited to some bands at the current tier keeps simulating and is only hidden per view (and not built where no view
  draws it, §8.1.5).
- A tier change applies at the next advance (the frame boundary), like the Scalability nodes, so the same tier
  sequence gives bit-identical results.

### 8.1.4 Package and Core

- The root render configuration gains `"simulationStops"` (written only when a row set to Stop is off at some tier):
  `{ "kind": "spawnable", "container": "<group id>", "tiers": 2 }` and
  `{ "kind": "cpu", "container": "<group id>" (absent: the root), "system": "<CPU Particle id>", "tiers": 3 }`,
  `{ "kind": "gpu", ... }` likewise for a GPU Particle;
  `tiers` has bit t set where the row is off at tier t. A system inside an Effect node's shared body (#180) is named by
  the shared copy's id. Compiler: `DrawLevelsLowering` (`Stops`, `AddStops`).
- Core (`LbSpawnableHostQualityStops.cpp`) reads it when the host is created (malformed data or an unknown group:
  `InvalidBinary`). At the start of each advance step `applyQualityStops` takes the host's tier (the game's, else the
  package default, else High): a group turning off ends its instances (`forceTerminate`), and its spawn callbacks and
  destroy routes drop spawns while it is off. CPU worlds get each system's stopped tiers (`CpuParticleWorld::
  setQualityStops`) and stop the system inside `advance` from the same quality snapshot the Scalability nodes read.
- Groups and CPU systems need no engine code: Stop runs in Core, so Unreal, Unity, Godot and custom engines (#139)
  behave the same. GPU systems are the engines' (above); a custom engine with its own GPU step asks the same query.
- Editor: the **When off** column (Hide / Stop) at the end of Quality Profiles for Spawnable Group, CPU and GPU Particle rows
  (hidden parameter `whenOff`, "stop" or ""), one undo step; MCP `libera_quality_lod` action `whenOff`. The editor's
  native preview plays at a tier with `EditorNativeHostSession.SetQualityTier`.
- Tests: `--quality-lod` (stored setting, package, screen, MCP), `--quality-stop` (native: a stopped CPU system has no
  particles, stops again at once, resumes empty without a burst, the same tier sequence gives the same frames; a
  stopped group drops spawns, replays nothing and ends its instances when it turns off).

### 8.1.5 Skipping builds of draws no view draws (#236)

- A draw whose entry is **never** drawn at the current tier builds nothing (no Render Graph evaluation, no instance
  writes, no uploads) from the same frame.
- A draw limited to bands builds only while some view's band draws it; otherwise nothing is built and it draws in no
  view (never with stale data). Unity and Godot decide with this frame's bands; Unreal with the last two frames' views,
  so there it comes back one frame after a view's band includes it (the band border has hysteresis: no flicker).
- It covers the cards the visibility skip (#135) covers: CPU and GPU sprites, models and metaballs. Decals (scene
  objects that follow LOD themselves), Render Texture slot draws, ribbons and topologies (which keep history) build as
  before.
- The engines report these frames to the visibility tracker as a new state, **Off (quality/LOD)** (Core
  `DrawVisibilityTracker::markOff`, C `libera_draw_visibility_mark_off`), separate from "skipped (not visible)", so
  the debugger shows why nothing was built. Off skips whatever the per-card "Always build" switch says.
- Per engine: Unity decides with this frame's camera bands (`LiberaFxLodViews.Builds`, the band is kept for the frame
  so the per-camera check agrees), Godot with this frame's camera bands (`lod_views::drawnAnywhere`, the same key and
  anchor as the layer mask), Unreal with the views of the last two frames (`LiberaLodViews::Builds`): a draw not built
  stays hidden in every view until it is built again (`FScope::Off`), so it comes back one frame after a view's band includes it.
- Where it lives: the per-view band state and the "builds / comes back / goes away" decision stay in one place per
  engine, next to the per-view filter (Unreal `LiberaLodViews::Builds` and `Apply`, Unity `LiberaFxLodViews.Builds` and
  `Draws`, Godot `lod_views::drawnAnywhere` and `layerMask`). #249 (an LOD transition window: at a band border the
  outgoing and incoming draws both draw for a time, with a signal and a 0→1 progress the Render Graph can fade with;
  per view and draw-only) builds on this and replaces the hysteresis step with the timed overlap there; a draw inside
  its window counts as drawn, so it keeps building.

## 8.2 LOD transition window (#249)

**LOD Fade moves to the material (#285, user decision 2026-12-18; design below, not built yet).** The window, its state
per (scope, view) and its rules (§8.2.1) stay. What changes is who reads the value: the **material**, as a constant of
the (scope, view), instead of the Render Graph. §8.2.2 to §8.2.8 describe what is built today, with the Render Graph
node; §8.2.9 replaces their Render Graph and per-group evaluation parts.

Status: design 2026-12-16 (batch 6). At a band border a draw that turns off keeps drawing for a short **time** while the
draw that turns on starts, and the Render Graph reads how far the switch has gone, so an artist can fade one, the other,
both or neither. It replaces the instant switch at the border (the hysteresis of §3.3 stays: it decides *when* the band
changes; the window decides *how* the draws hand over).

### 8.2.1 Rules

- **Time, not distance.** The window is a duration in seconds of the effect's time (`lodTransition`, default 0.5 s,
  0 = instant). A camera parked on the border still finishes the switch.
- **Only draws that change at that border take part.** A draw on in both bands (or off in both) is untouched.
- **Per view, draw only.** The state is kept per (scope instance, view) next to the band (§3.4). Nothing here touches the
  simulation (§8.1.1 rule): LOD-limited rows keep simulating (§8.1.3), so the incoming draw already has live particles
  and needs no warm-up.
- **One mechanism, both directions.** The Render Graph node **LOD Fade** gives, for the draw being evaluated:
  **Fade** (0..1: 1 = fully shown; rises 0→1 while coming in, falls 1→0 while going out), **Progress** (0→1 through the
  window, 1 outside one) and **Direction** (+1 coming in, −1 going out, 0 not switching).
- **Opt-in by connection.** A draw whose Render Graph does not read LOD Fade switches instantly as before (no overlap,
  no extra cost). A draw whose Render Graph reads it gets the window: going out it keeps drawing (and building, an
  exception to §8.1.5's skip) until the window ends; coming in it starts at the border as before and only gets the value.
- **Back and forth.** A band change back to the band the window came from, before the window ends, reverses it from the
  current progress (no jump): the new window starts at `window − elapsed`.
- **Tier changes are instant** (one value per world, decided by the game's menu); a tier change ends any window.
- A view seen for the first time starts with no window (its draws appear as they are).

### 8.2.2 Core and C ABI

- `liberafx::levels::LodViewState { band, fromBand, elapsed }` and `stepView(state, bands, distance, hysteresis, dt,
  window)`: the band with hysteresis (`bandFor`), plus the window bookkeeping above. `ViewBandTracker` keeps a state per
  (instance, view) and gains `step(...)`.
- `transition(levels, entry, tier, state, window) -> LodTransition { drawn, fade, progress, direction }`: drawn = on in
  the current band, or going out inside the window; fade/progress/direction as in §8.2.1.
- `LbDrawLevels` JSON: `"transition": 0.5` (seconds; absent = 0.5; 0..10).
- C: `libera_render_description_lod_transition` (the scope's window), `libera_lod_view_step` (the struct
  `LiberaLodViewState`), `libera_render_description_level_transition` (entry, tier, state → drawn + Float4 fade,
  progress, direction, 0) — the same rule for #139 custom engines.
- Render Graph: input source **LodFade** (one Float4: fade, progress, direction, 0); `RenderGraphProgram::readsLodFade()`
  tells the host whether the draw takes part; `RenderGraphEvaluator::setLodFade(const double[4])` (default 1, 1, 0, 0:
  fully shown, not switching). GPU render kernels read it as the render-graph constant `LodFade` (render uniform slot 25).

### 8.2.3 One value per draw, several views

Superseded by §8.2.8 (user decision 2026-12-16): each view reads its own LOD Fade. What stays: draws built once for
every view (ribbons, see §8.2.8) read the value of the view that shows them most.

### 8.2.4 Editor and MCP

- The LOD card's inspector gets **Transition (s)** next to Hysteresis (one value per effect, written into every scope
  like the hysteresis). MCP `libera_quality_lod` gains `transition`.
- Render Graph node **LOD Fade** (group Render Graph, CPU and GPU render places), EN/JA, node reference.

### 8.2.5 Tests

- Core: window step (in, out, reverse mid-window, first view, tier change, window 0), transition per entry.
- .NET: package JSON, the node lowering (CPU and GPU programs read the input), MCP, the inspector field.
- Engines: the LOD fixture gains a card whose Render Graph multiplies its alpha by LOD Fade; crossing the border:
  during the window both the outgoing and incoming cards draw (pixel counts), after it only the incoming one; a card
  without LOD Fade switches instantly.

### 8.2.6 What landed (2026-12-16)

- Core: `LodViewState`, `stepView`, `transition`, `ViewBandTracker::band(..., seconds, window)` / `state`, drawLevels
  `transition` (written only when not 0.5), the C ABI above and `libera_render_graph_reads_lod_fade`.
- The GPU constant `LodFade` (gpu-render-graph and gpu-topology-render, render uniform 25) is stored as
  (1 − fade, 1 − progress, direction, 0), so an engine that sets nothing reads "fully shown, not switching". The GPU
  payload (`RenderProgram::readsLodFade`) says whether a GPU Render Graph reads it.
- Unreal: `LiberaLodViews::Apply` runs the window on the world's real time; an entry takes part once a draw that reads
  LOD Fade marks it (`MarkFades`); the value is the maximum Fade over the frame's views (`LodFade`), fed to CPU
  evaluators, CPU sprites on the GPU, GPU steps (by flow id) and ribbons (by topology index).
- Godot: per camera windows (`lod_views`), fed to CPU Render Graphs, CPU sprites on the GPU and GPU particles (not CPU
  decals or GPU ribbons yet).
- Unity: per camera windows (`LiberaFxLodViews`, Core's `libera_lod_view_step`), fed to CPU Render Graphs and CPU sprites
  on the GPU; GPU Render Graphs and ribbons read 1 (their dispatches reset `_LodFade` to zero every time, as the compute
  shader object is shared).

### 8.2.7 Decisions of 2026-12-16 (built; see §8.2.8 for the per-view part)

1. **Window length: project preset + per-effect override.** Add a project default `lodTransition` (seconds, default 0.5)
   to the project settings (`ProjectSettingsFile`, Settings ▸ Quality and LOD, `libera_quality_settings`), set into
   `QualityLevels` like `CurrentDefaultTier`. `ScopeLodLevels.Transition` becomes optional: absent = the project's
   value, baked into drawLevels `transition` at compile; the LOD inspector shows "project (x s)" with an override box.
   Today only the per-effect value exists (§8.2.4).
2. **Split screen: each view gets its own LOD Fade (the max-Fade limit of §8.2.3 is not accepted).** The extra cost is
   accepted and documented. Keep it cheap: while every view that draws a draw agrees on its LOD Fade (the normal case:
   no window running, or one view only) the render data stays shared. When views disagree:
   - GPU Render Graphs: the fade is a per-dispatch constant, so dispatch per view where the engine already evaluates
     per view (Unreal GPU ribbons, topology surfaces, model instances per camera) and give each its view's value.
   - CPU Render Graphs and shared instance buffers: evaluate and build once per disagreeing view (the cost: one more
     Render Graph evaluation and instance upload per such view while the window runs, at most `transition` seconds per
     border crossing), each copy hidden from the other views (Unreal view tokens, Godot LOD layers, Unity per-camera
     submission).
   - The engines keep per-view values already (`ViewBandTracker` state per view; Unreal `FScope::LodFade` is the max
     today), so the change is in what is built per view, not in the window rule.
   - Tests: two views, one fading out while the other shows the draw fully; each view's pixels match its own Fade, in
     all three engines (standard runners).

### 8.2.8 Per-view LOD Fade (built 2026-12-16)

- Project transition: `ProjectSettings.LodTransition` (null = 0.5 s), Settings ▸ Quality and LOD, MCP
  `libera_quality_settings` action `transition`; `ScopeLodLevels.Transition` is optional (null = the project's value,
  baked at compile); `libera_quality_lod` transition < 0 clears the effect's own value.
- Core `levels::LodFadeVariants` groups the views that draw an entry by the LOD Fade they see (`kLbMaxLodFadeVariants`
  = 4; a fifth value joins the nearest by Fade); C ABI `libera_lod_fade_group`.
- While the views agree nothing extra is built. While they disagree, each extra group gets its own render data built
  with its value and shown only to its views; group 0 is the draw's own.
  - Unreal: per update `BeginBuild` snapshots each entry's groups (per-view last values, forgotten after 60 builds);
    each group has a view token, each view hides the other groups' tokens. CPU batches are spawned per group
    (`FBatch::FadeVariants`, built under `FScopedVariant`); GPU models, sprites, procedural models, metaballs and ribbon
    surfaces get one primitive per group, written with `LodFadeOfVariant`. Topology passes drawn per view use
    `FLiberaGpuLodFades::For(viewKey)`. View key: view state, else ViewActor, else player/stereo index; an on-demand
    Scene Capture needs `bAlwaysPersistRenderingState` to be its own view.
  - Godot: `lod_views` keeps per draw the camera groups and each group's layer bits; a draw that splits
    (`splitsByFade`) shows group 0 on its own instance and gets a copy per other group (CPU sprites, models, metaballs,
    decals; GPU sprites, models, metaballs: an extra node + MultiMesh / surface, present runs the Render Graph and
    instance pass once more per group, group 0 last). Draws that do not split read the strongest camera's value.
  - Unity: GPU Render Graphs run per camera already and read `FadeFor(camera)`; CPU sprites, models and metaballs build
    one copy per camera group (`LiberaFxLodViews.FadeGroups`), each submission filtered by `fadeGroup`.
  - CPU ribbons (#258, every engine): the ribbon adapter (`ribbon_adapter::Geometry`) evaluates the strip's Render Graph
    with group 0's value (`setLodFade`) and builds each further group's strip from the same points
    (`buildVariant(fade, mesh)`: the cached render particles are evaluated once more, no Trail history or topology
    step); C ABI `libera_ribbon_adapter_set_lod_fade` / `reads_lod_fade` / `build_variant` (slot 0..2, the adapter's
    own buffer per slot) / `set_build_mesh`. Unreal: one more ribbon primitive per group with that group's token
    (`FLiberaRibbonRenderer::UpdateVariants`); Godot: one more RenderingServer instance per group on that group's
    layers (`LiberaFxGodotRibbonFade.cpp`); Unity: one more mesh + submission per group (`LiberaFxRibbon.Fade.cs`).
  - GPU ribbons (#258): the Trail history and the topology build run once; the Ribbon renderer's Render Graph rewrites
    the built points in place, so each further group gets a copy of the built points made before that rewrite and
    evaluated with its own value. Unreal's built-in strip already runs its Render Graph per view
    (`FLiberaGpuLodFades::For(viewKey)`). Godot (`LiberaFxGodotGpuTopologyFade.cpp`): per further group a points copy,
    its own Render Graph registers and outputs, its own published image and a node (own MultiMesh and material) on
    that group's layers; while split the ribbon's nodes are culled by their MultiMesh box, not `ignore_culling`
    (Godot's ignore_culling also skips the cameras' layer test). Unity (`LiberaGpuTopology.Fade.cs`): per further group
    a points copy evaluated with its value; each camera's draw binds its group's copy (`GroupOf`).
  - Godot GPU decals (#258, `LiberaFxGodotGpuDecals.cpp`): one decal set per group of cameras; present runs the decal
    Render Graph once more per further group with its value and reads its rows back into that group's ring; its
    decals sit on that group's layers.
- Not per view, by decision: decals in Unreal and Unity (engine decal components / URP projectors are not per view):
  they read 1 (fully shown) and switch at once — user decision 2026-12-16 (option b). Godot decals are instances with
  layers: per camera group (CPU and GPU).
- #254 build skip: decals (Unreal CPU/GPU, Godot CPU, Unity) and Unreal GPU ribbon surfaces build nothing while no view
  draws them. CPU ribbons (#258, every engine): `Geometry::setBuildMesh(false)` keeps the Trail history, the topology
  and its Point Set publish running and builds no strip (counts 0) while no view draws the ribbon (Unreal
  `ShouldBuildDraw`, Godot: its LOD layer mask is 0, Unity `DrawnAnywhere`). GPU ribbons (#258, Godot and Unity): the
  Trail history and the topology build keep running; the draw arguments, the published image and the per-group copies
  are not made, and the Render Graph runs only while a link (constraints) reads the built points (Point Sets read
  their own publish-only topologies). Unreal's built-in strip renders per view, so a view that does not draw it runs
  none of its draw passes. Every engine lists ribbons with the other cards' draw visibility (Unreal `ribbon` in
  `GetNativePrimitiveSortInfo`, Unity and Godot `cpuRibbon` / `gpuRibbon`): `off (quality/LOD)` while skipped, built
  frames otherwise. Unity's CPU ribbon asks the rendering cameras (`LiberaFxLodViews.Builds`): `DrawnAnywhere` only
  knows cameras that checked a submission, and a ribbon with no strip submits nothing. Tests: the skip fixtures
  `quality-lod-skip-cpu-trail.lfxp` / `quality-lod-skip-gpu-trail.lfxp` in `Libera.Runtime.LodViews`,
  `LiberaLodViewVerification` and `lod_view_smoke` (off while no view is near, built frames still, the first frame
  back shows the whole trail).
- Unreal GPU quality Stop (#231, #258): the first stopped frame clears the particle buffer in place
  (`AddClearUAVPass`) and restarts the spawn cursor, carry and bursts; buffers, materials and view hooks stay (a fluid
  still restarts from a fresh state).
- Tests: Unreal `Libera.Runtime.LodViews` (two scene captures: one fading yellow, one red), Godot `lod_view_smoke`
  (CPU and GPU fixtures, two SubViewport cameras), Unity `LiberaLodViewVerification` (two cameras); fixtures
  `quality-lod-fade.lfxp`, `quality-lod-fade-gpu.lfxp` and (#258) `quality-lod-fade-ribbon.lfxp` (a camera-facing list
  ribbon) (`--draw-order-fixtures`). Native: `liberafx_interop_adapters_tests` checks the ribbon C ABI with
  `quality-lod-fade-ribbon.lfxp` and `quality-lod-fade-chain-ribbon.lfxp` (a particle topology): group 0's colour, a
  variant's colour, the shared strip untouched, and a skipped build.

### 8.2.9 LOD Fade as a per-view material constant (#285, design 2026-12-18)

**Why.** The value is the same for every particle of a draw. Through the Render Graph it is written into each particle's
colour, so every group of views needs its own evaluation, sort and instance data. Read by the material it is one float4
per (scope, view), and the particle data is shared.

**Value.** As the GPU constant today: (1 - fade, 1 - progress, direction, 0). An engine that sets nothing gives zeros,
which read "fully shown, not switching". Helpers return fade, progress and direction.

**Who takes part.** A draw with a quality / LOD row whose material reads the value:
- a **Procedural Material** that has the *LOD Fade* operation (pixel operation 50). The compiled program holds only the
  operations the output needs, so the engines look for it there; the package needs no flag;
- an **engine material**: the draw takes part when the material reads the helper. Unity: the shader has the
  `_LiberaLodFade` property. Godot: the shader's code declares the `libera_lod_fade`
  instance uniform or includes the helper (uniform lists leave instance uniforms out). Unreal: a scalar or vector
  parameter of the material is on the helper's Custom Primitive Data lanes; the parameter's lane is in the material's
  cached data, which is kept when cooking (from the engine source; a cooked game was not tried).

**Delivery per engine.**

| | How the value reaches the material | Per view | Particle data |
|---|---|---|---|
| Unity | `_LiberaLodFade` in the draw's property block | one submission per group of cameras that see the same value (submissions are already filtered by `fadeGroup`) | shared |
| Godot | `instance uniform vec4 libera_lod_fade`, set with `instance_geometry_set_shader_parameter` | one more RenderingServer instance per group, on that group's layers, with the **same** MultiMesh or mesh | shared |
| Unreal | Custom Primitive Data, lanes 33 to 35 (the last of 36; `FScene::UpdateCustomPrimitiveData` changes them on a live primitive) | one more primitive per group (the groups and tokens of today) | GPU Scene instance data belongs to a primitive, so the instances are written once per group; the Render Graph and the sort run once and their result is written into each |

As built: while a window runs, Unreal and Godot still give each group a copy of its own through the code of §8.2.8 (the
Render Graph runs per group there); Unity already shares. Sharing the MultiMesh and the evaluated outputs comes with the
removal of the node. Godot, tried 2026-12-18: two instances of one MultiMesh with their own layers and uniform value
drew correctly in Forward+, Mobile and Compatibility. An instance uniform takes every instance 16 slots of the global
uniform buffer, so only Procedural Materials with the operation get a shader that declares it.

**Reads 1 (fully shown):** decals, slots (one texture for every view) and ribbons with a Procedural Material (they draw
its baked texture).

Unreal alternatives that were looked at and dropped:
- A constant in the View uniform buffer. The engine offers no plugin-owned member; the candidates
  (`GeneralPurposeTweak`, `PostVolumeUserFlags`) belong to the user, and one value per view cannot tell scopes apart.
- A material parameter or parameter collection: one value for all views. A material instance per scope also breaks the
  merged draws of #300.
- Per-instance custom data: 4 more floats per instance for a value that is the same for all of them, and #300 uses
  those channels.

**Views that already have their own copy** (view-dependent draws, render-graph-compute.md §6) set the value on that copy:
no further groups.

**Merged draws (#265, #300).** A group of views with a running window is one value per primitive / submission. A draw
whose window runs leaves its batch for that time, as LOD-limited draws do today.

**Removed.** The Render Graph node *LOD Fade* (`RenderLodFade`), input source `LodFade`, `setLodFade`,
`libera_render_graph_reads_lod_fade`, the render uniform slot 25, `ViewDependence` bit 4, and the per-group evaluation
(Unreal `LodFadeOfVariant`, Unity `FadeFor` in the compute dispatch, Godot's copies of registers and outputs,
`ribbon_adapter` `buildVariant`). Format versions stay 1; no reader for the old node. The LOD samples and fixtures
(`quality-lod-fade*.lfxp`) move the value into a Procedural Material.

**Procedural Material module** *LOD Fade*: outputs Fade, Progress, Direction. One more pixel operation in
`PixelInterpreter.lsl` reading a `LodFade` constant beside `LocalTime`; the Unreal masters
(`LiberaProceduralMaterial.cpp`) feed it from the Custom Primitive Data lanes, so they are generated again.

**Engine-material helper** (the folders of #300's shared-materials.md §5): Unreal the material function
`MF_LiberaLodFade` (three scalar parameters on the lanes, which is also how a draw is found to read it) and
`Shaders/Public/LiberaParams/LodFade.ush` for Custom nodes; Unity `Runtime/LiberaParams/LodFade.hlsl` and
`LodFade.shadersubgraph` (its body is in the graph: the package's files have no fixed GUIDs to refer to); Godot
`shaders/params/lodfade.gdshaderinc`. Each only turns the stored value around, so they are written by hand, not by the
Shader SDK.

**Ribbons** take the value the same way, but their per-group geometry goes with the ribbon stage of #285.

## 8.3 Budget and significance (#233)

Status: design, 2026-12-16 (batch 6). Builds on §8.1: a budget only ever turns a **whole effect instance** to one of the
states §8.1 already knows (draw nothing, or stop its simulation), never a part of it and never a spawn amount (§8.1.1).

### 8.3.0 Opt-in: unlimited by default

Decided 2026-12-16: B1 (a), B2 (a), B3 (a), plus **unlimited, and it is the default**. A budget is an opt-in Core
service for projects that want the library to keep effects within limits; the classic behaviour — every effect runs
and draws — is what a project gets without one. Every limit can be **unlimited** explicitly (the profile value
`unlimited`, not a huge number), per limit (effects limited, particles unlimited), per group, tier and platform; a key
left out is unlimited and a group with no numbers is unlimited. With every limit unlimited the world does **no ranking
work at all** (it reads no host, assigns no serial) and nothing is ever hidden or stopped: results are bit for bit
those without the feature. 0 is a real limit (with `budgetEffects = 0` only Never effects run).

### 8.3.1 Where it runs

Every engine already advances all effects of a world in **one** `EffectWorld::advance` (Unreal `LiberaSharedEffectWorld`,
Unity `LiberaFxSharedSimulation`, Godot `LiberaSharedEffectWorld`). The world is therefore the registry: before it
starts the frames (after preflight, reservation, Field capture and shared points; before the execution, which #251 owns)
it ranks the hosts it was given and sets each one's **budget state** for this advance (`LbEffectWorldBudget.cpp`).
Effects not advanced through a shared world (a standalone preview) have no budget. Every host still runs through the
normal execution; the state is an input of its advance.

### 8.3.2 The states

| State | Simulation | Drawing | Comes back |
|---|---|---|---|
| **Run** | as authored | as authored (quality / LOD apply) | — |
| **Hidden** | runs | nothing in any view (the engines hide it like a hidden owner) | at once, with its live particles |
| **Stopped** | every CPU / GPU Particle system and Spawnable Group of the instance is stopped exactly like a §8.1.2 Stop row: particles and child instances end at the boundary, spawns are dropped, the clock keeps following | nothing | empty, nothing replayed (§8.1.2): looping emission restarts from the current age, a one-shot start burst does not come back |

The effect chooses what the budget may do with it, **When over budget** (effect setting): **Hide** (default), **Stop**,
or **Never** (never reduced: the hero / gameplay-readable effect; it still counts against the budget, and is counted
first, so the others share what it leaves).

### 8.3.3 Significance (decided per instance, the same for every view)

`significance = (priority, distance, age, stable id)`, compared in that order (Never instances are walked first):

1. **Priority** (effect setting, integer -1,000,000..1,000,000, default 0; the game may override it per instance,
   `SpawnableHost::setBudgetPriority`). Higher wins.
2. **Nearest view distance**: the smallest distance from any view the engine passed this frame to the instance's
   position (`SpawnableHost::budgetPosition`: the Owner Matrix translation — the world origin for an effect that does
   not follow its owner, which is where it draws). Nearer wins. This is a property of the instance, not of a view: an
   instance is reduced only if it is insignificant in **every** view, so §8.1.1's rule (no per-view decision changes a
   shared simulation) holds.
3. **Age**: older wins (higher effect time; an effect already on screen keeps its place against one that starts now).
4. **Stable id**: the order the world first ranked the host (a world serial), smaller wins. Never a pointer.

No view passed (a server, a test, an editor without game cameras): every distance is 0 and priority / age / id decide.

### 8.3.4 Budgets and costs

- **Budget groups** (project settings, `project.lfxsettings` `budgetGroups`): named groups ("Ambient", "Combat", ...);
  an effect names one (default: none = only the world totals apply). The package holds the group's **name**, its
  priority and its When over budget (render configuration `"budget": {"group": "Ambient", "priority": 0, "whenOver":
  "hide"}`; left out for the defaults, so packages without budget settings are unchanged).
- **Numbers per platform and tier** live in the platform profile (`.lfxprofile`, scalability.md), where the platform
  differences already are; the runtime never reads the project file. Each value is a whole number or `unlimited`:
  ```ini
  [limits]
  budgetEffects = 200          ; live instances that may Run (Hidden / Stopped ones do not count)
  maxCpuParticles = 20000      ; world totals
  maxGpuParticles = unlimited
  [budget.Ambient]             ; per group: effects, cpuParticles, gpuParticles
  effects = 40
  cpuParticles = 4000
  [tier.Low]
  budgetEffects = 80
  [tier.Low.budget.Ambient]
  effects = 10
  [tier.Cinematic]
  budgetEffects = unlimited
  ```
  The world uses the tier of the first host it advances (the game's tier, else High).
- **Costs** are deterministic counts only: 1 per Run instance, live CPU particles (Core's count after the last advance,
  every scope) and GPU particle slots (the engine's reported `gpuCapacity`). A new instance counts from its first
  advance. Measured CPU / GPU time is shown, never used to decide (it would make the choice differ between two runs of
  the same input).

### 8.3.5 The decision (one place, owner thread, before the frames run)

1. Sort the world's hosts by significance (most significant first, Never first).
2. Walk the list, adding each admitted host's costs to its group's and the world's totals. A host that would push a
   total over its limit is **reduced**: Hidden or Stopped by its When over budget; Never hosts are always admitted.
3. **Hysteresis**: a reduced instance returns only when it has been reduced for 0.5 s of its own effect time and fits:
   under the effect-count limits, and under 90 % of the particle limits (counts that move every frame). A Stopped
   instance has no particles, so it is judged by what it counted when it last ran. A running one is reduced at once
   (the budget is a hard ceiling).
4. The states are inputs of the advance, applied at its boundary. The same inputs (hosts in the same order, the same
   views, priorities, counts, times) give the same states, and so the same results.

A Stopped Never-host cannot exist; a Hidden host still simulates and so still costs CPU / GPU simulation: Hide saves
drawing only, Stop saves both.

### 8.3.6 API, engines, editor

- Core (`LbEffectBudget.h`): `EffectWorld::setViews(positions, count)` (once a frame, host coordinates),
  `EffectWorld::setBudget(tables, 5)` (one `BudgetTable` per tier; `profile::budget(profile, tier)` builds them),
  `EffectWorld::budgetUsage()`, `EffectWorld::budgetGroupUsage(index)`; `SpawnableHost::setBudgetPriority`, `budget()` (state, reason, priority, distance,
  serial, costs), `budgetHidden()`. `gpuSystemStopped` answers true for every GPU system of a Stopped host, so the
  engines' GPU Stop path (§8.1.2) needs no new code. C ABI `LbInteropBudget.h`: `libera_effect_world_set_views`,
  `libera_effect_world_set_profile_budget`, `libera_effect_world_budget_usage`, `libera_spawnable_host_budget`,
  `libera_spawnable_host_set_budget_priority`, `libera_effect_world_budget_groups`,
  `libera_effect_world_budget_group_usage`. Removing the budget (`setBudget(nullptr, 0)`, or tables without numbers)
  advances the world's `BudgetEpoch`: every decision applied under the old value ends, so hosts the world does not
  advance again soon run (and draw) at once too.
- Engines (small): pass the game cameras each frame (Unreal player camera managers, Unity game cameras, Godot the
  viewport camera), give the world the profile's budget, and draw nothing for a Hidden host (Unreal: the presentation's
  visibility, like a hidden actor; Unity: `LiberaFxLodViews.Draws/Builds/DrawnAnywhere` answer no for its owner;
  Godot: the player's own render roots are hidden). A Hidden host also **builds** nothing: it goes through the #236 Off
  path (§8.1.5; Unreal `ShouldBuildDraw`, Godot `cpuDrawOff` / GPU `decideVisibility`, Unity `Builds`), listed as
  `off (quality/LOD)`, and builds again in its first frame back. Views are game cameras only; editor viewports are not
  views (in the editor every distance is 0).
- Editor: Quality and LOD screen, **Budget** section: **Budget group**, **Priority**, **When over budget**. Settings ▸
  Quality and LOD: the budget group names. MCP: `libera_quality_lod` action `budget`, `libera_quality_settings` action
  `budgetGroups`. Statistics card **Budget profile** (an optional `.lfxprofile`) and `libera_statistics`
  `profilePath` / `tier`: the effect plays in a one-host effect world under that budget and the report gives the
  frames it ran, was hidden or stopped, the first reduced time, the reason with the count against the limit, and the
  world's and its group's usage (`EditorNativeHostSession.Budget.cs`, `EffectStatisticsBudget.cs`).

### 8.3.7 Choices (decided 2026-12-16)

- **B1** (a) per effect Hide (default) / Stop / Never.
- **B2** (a) priority, then nearest view distance, then age, then a stable id; the engines pass the views.
- **B3** (a) groups named in project settings, numbers per platform and tier in `.lfxprofile`; plus unlimited as the
  default (§8.3.0).

## 9. Not in this stage (follow-ups)

From the #146 draft, filed as their own issues on top of this one (each changes the simulation or needs a priority
model):

- #231 per-tier/LOD **Stop/Hide of children** (simulation LOD): §8.1;
- #232 spawn-rate scale per level: not a feature (§8.1.1);
- #233 budgets by category with significance: §8.3;
- #234 material swap per level;
- #235 update-rate LOD;
- #236 skip building cards that no view draws: §8.1.5;
- #249 LOD transition window: §8.2.

## 10. Choices for the user

- **Q1 tiers:** (a) fixed five slots, renamable, project picks which are used and the default *(recommended: Core,
  packages and Scalability stay as they are)*; (b) any number of tiers (Scalability would need a variable value list).
- **Q2 scope of #146 now:** (a) ship the quality API + draw quality/LOD (#185), file §9 as follow-ups *(recommended)*;
  (b) also do Stop/Hide of children now.
- Decided 2026-12-15 by the user: Q1 (a) fixed five slots, renamable, used/default in the project; Q2 (a) quality
  API + draw quality/LOD now, §9 as follow-up issues; Q3 **(b) LOD per view** (§3.4, §3.5).
