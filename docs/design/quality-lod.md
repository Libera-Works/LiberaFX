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

### 3.2 LOD levels (per scope, per quality)

A scope is the effect root or a Spawnable Group (each instance has its own origin, like Sort Groups, #130).

For each quality tier a scope has an ordered list of **LOD bands**: `{ id, maxDistance (m), }`, strictly increasing.
A band covers `[previous maxDistance, maxDistance)`; the first starts at 0. Distances beyond the last band are covered
by no band.

Membership of a draw node, per quality tier:

- **All LODs** (default): draws at every distance.
- **Bands**: draws only while the instance is inside one of the listed bands.
- **Not listed** under a tier: never draws at that tier.

So "the bonfire draws its distortion only within 20 m on High and never on Low" is: Distortion card in High's band
`~20 m`, removed from Low.

### 3.3 Hysteresis

One value per scope, **`lodHysteresis` (fraction, default 0.1)**: an instance moves to a farther band when its
distance reaches `maxDistance × (1 + h)` and back to the nearer one when it falls below `maxDistance × (1 − h)`.
The current band is per instance; a new instance takes the band of its first distance without hysteresis.

### 3.4 Distance

- `d = min over LOD views of |viewPosition − instance origin|`, in metres of the effect's coordinate basis (#204).
- **LOD views** are set by the engine glue each frame: by default the engine's active rendering cameras (Unreal: the
  player camera managers' view locations; Unity: `Camera.main` plus cameras tagged by the component's list; Godot: the
  viewport's current 3D camera). The game may replace them with its own points (`SetLiberaLodViews`, etc.).
  *(Q3: nearest camera wins.)*
- No view set → distance 0 (the nearest band).

## 4. Runtime

### 4.1 Package (format version stays 1)

The scope's render configuration (`render_config` JSON, read by `libera_render_describe`) gains:

```json
"drawLevels": {
  "hysteresis": 0.1,
  "tiers": [ { "bands": [20, 60] }, … five entries … ],
  "draws": { "<draw node id>": [ { "all": true } | { "bands": [0, 1] } | null, … five entries … ] }
}
```

- Absent `drawLevels`, or a draw absent from `draws`: draws at every tier and distance (rule 7).
- `null` for a tier: never at that tier.
- Validation (Core): ≤ 8 bands per tier, distances finite, > 0, increasing; band indices in range; hysteresis 0–0.5.
  Anything else is `InvalidBinary` at load.

### 4.2 Core

- `liberafx::lod::DrawLevels` (parsed from the description) and `liberafx::lod::LevelTracker` (per scope instance:
  current band per tier, hysteresis). `bool drawEnabled(draw, tier, band)`.
- `LiberaDrawInfo` is not changed; a new C call `libera_render_description_draw_levels(desc, draw, tier, …)` and
  `libera_lod_*` tracker calls give C engines the same rule (#139 custom engines).
- Engines call it next to the visibility tracker: a draw that is disabled at this frame's (tier, band) **draws
  nothing** (zero instances, engine object hidden) — unlike the unseen skip, which keeps stale data visible.
- The simulation, events, signals, Fields and readbacks are untouched: a disabled draw still has its particles.
  Render Graphs of a disabled draw are not evaluated.

### 4.3 Engines

| | Quality tier from the game | LOD views |
|---|---|---|
| Unreal | `ULiberaQualityLibrary::SetLiberaQualityTier(int32)` (Blueprint; −1 = not provided) and console variable `libera.QualityTier`; no `sg.EffectsQuality` read | player camera view locations, or `SetLiberaLodViews` |
| Unity | `LiberaFxQuality.Tier` (static, −1 = not provided); the component's quality mapping is removed | `Camera.main`, or `LiberaFxQuality.SetLodViews` |
| Godot | `LiberaFx` singleton `quality_tier` (−1 = not provided); the per-player `quality_tier` stays as an override | the viewport camera, or `set_lod_views` |

Not provided → the profile's `defaultTier` → High (unchanged rule).

## 5. Editor (#185)

- **Root card "Quality and LOD"** under the Draw Stack card (Effect → Draw Stack → Quality and LOD). Summary: tiers in
  use, LOD bands, draws hidden somewhere. The screen and list parts do not depend on the root card (a future Draw card
  can host them, #185 comment).
- **The screen**: one column per scope (like the Draw Stack). Under each quality tier: **All LODs**, then the bands
  (`+ LOD` adds one; each band shows "up to N m" and can be edited or removed). Entries are the scope's draw nodes in
  Draw Stack order (no reordering here), shared list parts with the Draw Stack (name, kind icon, owner). Dragging an
  entry between All LODs and a band, or removing it from a tier, edits membership; one undo step per action. Selection
  follows the Draw Stack and the graph.
- **Preview**: the timeline's Quality selector lists the project's tier names (the "Engine" entry is removed: no
  engine setting is read any more) and gets an **LOD distance** override (Auto = from the engine camera, or a fixed
  distance) sent to connected engines.
- **MCP**: `libera_quality_lod` (read; set bands, hysteresis, membership). Operator skill section.

## 6. Determinism

- Drawing is not part of the deterministic state. Quality/LOD here change only what is drawn; simulated values do not
  depend on the camera. Rule 1 holds trivially.
- Scalability nodes keep their meaning (tier is an input).

## 7. Tests

- Core: parse/validate `drawLevels`; band selection with hysteresis (approach, retreat, jitter at the border); tier
  removal; defaults when absent.
- .NET: authoring model (new draw → all tiers' All LODs; delete → removed everywhere; move; serialize), package
  writer, MCP, the screen (UI test), preview override.
- Engines (Unreal, Unity, Godot): one fixture effect with three cards: A (all), B (High only, All LODs), C (High, band
  `~20 m`). At High and 5 m: A, B, C drawn; at High and 30 m: A, B; at Low: A only. Plus hysteresis at 20 m ± 1.
  Plus: the engine's own quality setting is not read.

## 8. Stages

1. Design (this file).
2. Explicit quality API in the three engines; drop engine-setting reads; editor Quality selector names from the
   project; docs.
3. Data model + package + Core selector + C ABI; .NET and native tests.
4. Engine glue (LOD views, disabled draws) + engine tests.
5. Editor screen + root card + preview distance + MCP + docs.

## 9. Not in this stage (follow-ups)

From the #146 draft: per-tier/LOD **Stop/Hide of children** (simulation LOD), spawn-rate scale per level, material swap
per level, budgets by category with significance, importance/priority inputs, update-rate LOD. Each changes the
simulation or needs a priority model; they become their own issues on top of this one.

## 10. Choices for the user

- **Q1 tiers:** (a) fixed five slots, renamable, project picks which are used and the default *(recommended: Core,
  packages and Scalability stay as they are)*; (b) any number of tiers (Scalability would need a variable value list).
- **Q2 scope of #146 now:** (a) ship the quality API + draw quality/LOD (#185), file §9 as follow-ups *(recommended)*;
  (b) also do Stop/Hide of children now.
- **Q3 several cameras:** (a) nearest LOD view wins *(recommended)*; (b) per-view LOD (a draw may differ per view; needs
  per-view engine objects).
