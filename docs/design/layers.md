# Layers: one unit for an effect's clock, views and reference camera (#289)

Status: design, 2026-12-17. Nothing is built yet. Open questions for the user are at the end.

## Why

Games show effects in two worlds at once: the game itself and menus (pause menu, inventory, title screen, photo
mode overlays). When the game pauses, each engine stops game time in its own way, and menu effects must keep
running. Today LIBERA FX has a per-scope Render View (which cameras draw a scope) and a per-instance time scale, but
**no notion of which clock an effect follows**. A paused engine stops every LIBERA FX effect, so a game has to tick
its menu effects itself, per effect. A menu effect is also measured against the game camera for LOD, budgets and
skip-unseen, so it can drop detail or vanish because of where the game camera stands.

Goal (user, 2026-12-17): pick a setting, nothing else. Plugin install only, no per-effect game code, usable by
designers building samples.

## The concept

A **layer** is a named unit with three parts:

| Part | What it decides | Today |
|---|---|---|
| **Clock** | how much time the effect gets each frame | always the engine's game time × instance time scale |
| **Views** | which cameras draw it | the scope's `renderView` (one name) |
| **Reference view** | which camera LOD, budget ranking, draw order and skip-unseen use | the effect's Game camera, or the camera mapped to its view |

An effect root selects one layer. A Spawnable Group may select another layer **with the same clock** (see §5).

### Built-in layers (always present, no setup)

| Layer | Clock | Views | Reference view |
|---|---|---|---|
| `Game` (default) | `Game` | `Game` | `Game` |
| `Menu` | `Unscaled` | `Menu` | `Menu` |

So the user's case is one dropdown: set the menu effect's layer to `Menu`.

### Clocks

| Clock | Follows | Paused game | Slow motion |
|---|---|---|---|
| `Game` | the engine's game time for this instance | delta 0 | scaled |
| `Unscaled` | real time | runs | ignores it |
| named (project) | `Game` or `Unscaled` as its base, × its own scale, × 0 while the game pauses it | per base | per base, × own scale |

Named clocks are what a game drives: "bullet time for enemies only", "freeze the world but not the player's
weapon trail", "cinematic clock". The game sets their scale and pause through one API call per clock, never per
effect.

The **instance time scale** (`setTimeScale`, Blueprint/C#/GDScript today) stays: it multiplies the clock for that
one instance. Effect time = clock delta × instance time scale.

## Who does what

### Core

- The effect world holds a **clock table**: the two base clocks plus each named clock (`scale`, `paused`, `base`).
- Each frame the engine gives the world **two deltas**: `gameDelta` (engine game time, already paused / dilated as
  the engine does it) and `unscaledDelta` (real time). Core derives every clock's delta from them.
- Each instance resolves its clock once at load (from its layer) and on a layer override. Its frame delta is
  `clockDelta × instanceTimeScale` (`Game` additionally × the per-instance engine dilation, below). Everything after
  that is unchanged: the exact integer-tick time account (#144), the fixed-step account (#250), interpolation and
  the owner correction (#283) all run on the instance's own delta, as today.
- Views, reference view and budgets read the layer; per-view evaluation (#285) uses the layer's views.

### Engine runtimes (the plugins)

They absorb the engines' differences so the user never writes tick code:

1. **LIBERA FX keeps ticking while the game is paused** (the plugin's own update, not the user's actor).
2. They pass the two deltas with each engine's meaning of game time.
3. They pass per-instance engine dilation (Unreal `CustomTimeDilation`) into the `Game` clock.

| | Pause | Game delta | Unscaled delta | Keep ticking while paused |
|---|---|---|---|---|
| Unreal | `UGameplayStatics::SetGamePaused` → `UWorld::IsPaused()`; only tick functions with `bTickEvenWhenPaused` (and tickables whose `IsTickableWhenPaused()` is true) run | `World->GetDeltaSeconds()` (dilated by `AWorldSettings::TimeDilation`) × the owner actor's `CustomTimeDilation`; 0 while `IsPaused()` | `World->DeltaRealTimeSeconds` (`FApp::GetDeltaTime()`, undilated) | set `bTickEvenWhenPaused` on the spawnable component's tick and on the shared world's kick / complete tick functions (`LiberaSharedEffectWorld.cpp`, TG_StartPhysics); a `Game`-clock instance then advances by 0 |
| Unity | `Time.timeScale = 0`; `Update` keeps running | `Time.deltaTime` | `Time.unscaledDeltaTime` | nothing to do: Update already runs; today's code reads `Time.deltaTime` only (`LiberaFxSpawnableComponent.cs:400`, `LiberaGpuParticleRuntime.cs:921`) |
| Godot | `SceneTree.paused`; nodes whose `process_mode` resolves to pausable stop `_process` | the player's process delta (already × `Engine.time_scale`); 0 when the player node cannot process (`!can_process()`) | measured from `Time.get_ticks_usec()` (Godot's process delta is always × `Engine.time_scale`, so it is not unscaled) | the shared world is already `PROCESS_MODE_ALWAYS` (`LiberaFxGodotPlayer.h:148`); players queue through it, so the world asks each player whether it can process instead of relying on its `_process` |

**Godot and native process modes.** A Godot user who sets a player node to `PROCESS_MODE_ALWAYS` or `WHEN_PAUSED`
has said "run while paused" in Godot's own words. The `Game` clock honours that: its delta is 0 only when the node
itself would be paused. The `Unscaled` clock ignores process modes (it always runs, except `PROCESS_MODE_DISABLED`).
Unreal's per-actor `bTickEvenWhenPaused` gets the same treatment: an owner actor that ticks while paused gives its
`Game`-clock effects real delta.

These engine facts are from the engines' documentation and our own tick code; each is re-checked against the engine
source of the supported versions (UE 5.8/5.9, Unity 6.3/7.0, Godot 4.7/4.8) at implementation, with a test per row
(§9).

### Game programmer

- Picks the layer (the effect's default is set in the editor; a component can override it per instance, §4).
- Optionally drives named clocks: `SetLiberaClock(name, scale, paused)` (Blueprint / C# / GDScript, one call).
- Tags cameras with views, as today (`Libera Render Views` component / `LiberaFxRenderViews` / group
  `libera_view_<Name>`), or uses `MenuCamera`.

## Checkbox decisions (#289)

### 1. Where layer definitions live — **recommendation: project settings, embedded in each package**

- Defined in the shared project settings file (#216): name, clock, views (list), reference view, budget group.
  Named clocks are defined there too (name, base, default scale).
- The converter **embeds the definitions of the layers a package uses** (and of their clocks). The runtime needs
  no extra file: a game that only installs the plugin and drops in `.lfxp` files works.
- The effect world keeps one registry by name. Two packages that embed different definitions of the same name: the
  first loaded wins, the difference is logged once and shown in statistics. Built-in `Game` / `Menu` cannot be
  redefined.
- No engine-side settings are required. An optional engine-side override (plugin settings asset) is not part of
  this issue.

### 2. Render View, MenuCamera, time scale — **recommendation: the layer absorbs Render View; the rest stays**

- `renderView` on a scope is **replaced** by `layer` (prerelease: no old-format reader; frozen past assets are
  re-frozen with `--past-assets-update`, the converter maps a past `renderView: V` to a layer only if one with
  views `[V]` exists, else to `Game` with a load warning — this is a converter step, not a runtime reader).
- View names, camera tagging, `SetCameraView`, `MenuCamera`, the per-view rules of `camera-views.md` and
  `LbRenderViews.h` stay as they are: a layer just lists views instead of a scope naming one.
- The `Menu` render view keeps its meaning; the built-in `Menu` layer uses it.
- The instance time scale stays (per instance, multiplies the clock).
- MCP `libera_render_view` / `libera_render_view_set` become `libera_layer` / `libera_layer_set` (+
  `libera_layers` for the project list). Inspector "Render View" card becomes the "Layer" card.

### 3. Game-layer effects while paused — **recommendation: keep drawing the frozen picture**

- A paused `Game`-clock effect advances by 0: no spawn, no simulation, its particles stay where they are, and it
  keeps drawing. That is how a paused game looks in every engine (Niagara, Shuriken and Godot particles freeze in
  place).
- **View-dependent parts still evaluate per view** (#285): a photo mode that moves the camera during a pause must
  see camera-facing sprites and ribbons turn correctly. Delta 0 never skips the per-view pass.
- Skip-unseen never skips while delta is 0 (today's "a paused world never skips" rule, generalized to the clock).
- Fixed step: a paused clock adds 0 to the account; interpolation alpha holds, so the drawn picture does not jump.
- Hiding effects during a pause is a game decision (set the layer's views, or the existing visibility API).

### 4. One effect in menu and game — **recommendation: per-instance layer override on the component**

The same `.lfxp` (a button sparkle, a gem glint) often appears in both. The engine component gets a **Layer**
property (empty = the package default). C ABI: `libera_instance_set_layer`. No duplicate assets.

### 5. Different layers inside one effect — **recommendation: Spawnable Groups may choose a layer, same clock only**

- Today a Spawnable Group can draw into its own Render View; that stays possible through a layer.
- **The clock is per effect**: every scope of one effect shares the root's clock. Signals, Spawnable Group
  timing, World Field writes inside one effect and the fixed-step account assume one time line.
- A Spawnable Group whose layer has a different clock than the root's layer is a **compile error** naming both
  layers ("Groups of one effect share its clock: pick a layer with clock X, or split the effect"). The node gets the
  red frame (node availability rule, #121).
- Views and reference view may differ per group.

### 6. World Fields across clocks — **recommendation: one field world per clock**

- World Fields merge every source in the world (field-world rule). With clocks, a menu's wind must not blow the
  paused game's smoke, and a paused game's lingering writes must not decay at menu speed.
- So the field world is **keyed by clock**: sources merge with sources of the same clock only; a reader samples
  the fields of its own clock. Lingering writes decay on their clock's time.
- Named clocks with the same base still get their own field world (a slowed enemy layer must not see the player
  layer's wind at a different rate). If a game wants a named clock to share the game's fields, that is a later
  option (`fieldsWith: Game`), not needed now.
- Signals and Game I/O shared reads (#203) carry values, not time: they cross clocks unchanged.
- Cost: one extra field world only when a second clock actually has field sources (the world is created lazily).

### 7. Budgets, LOD and statistics per layer — **recommendation: budget group per layer, LOD from the reference view**

- **LOD and quality** (#146): distance LOD uses the layer's reference view camera. A `Menu` effect is never ranked
  by the game camera's distance.
- **Budget** (opt-in, unlimited by default): each layer names a budget group; `Game` → `Game`, `Menu` → `Menu`.
  Ranking runs per group, so menu effects never compete with game effects for the same limit. All groups unlimited
  by default = no ranking work (no change from today).
- **Draw order** (#130): unchanged; it is per camera already. The reference view only picks the camera for the
  scope's own sort point when one camera has to be chosen.
- **Skip-unseen** (#254): "seen" means drawn by a camera of the layer's views, never by another layer's camera.
- **Statistics**: grouped by layer, with the clock (paused / scale), per-layer counts and cost, and the budget group.
  MCP `libera_statistics` gains `layers[]`.

### 8. Tests on three engines — see §9

## C ABI and package

Prerelease, so no old-format readers (version policy). All additions follow the result-code rules of the C ABI.

**Package** (render configuration of each scope, plus a package-level table):

```json
"layers": [ { "name": "Menu", "clock": "Unscaled", "views": ["Menu"], "referenceView": "Menu", "budgetGroup": "Menu" } ],
"clocks": [ { "name": "EnemyTime", "base": "Game", "scale": 1.0 } ],
"scopes": [ { "...": "...", "layer": "Menu" } ]
```

`renderView` is removed from the scope's render configuration. The built-in layers and clocks are not written.

**C ABI (new)**

| Function | Purpose |
|---|---|
| `libera_world_advance_clocks(world, gameDelta, unscaledDelta)` | per frame, before the instances advance; replaces deriving every instance's delta from one engine delta |
| `libera_world_clock_set(world, name, scale, paused)` / `libera_world_clock_get` | game-driven named clocks (built-in clocks are read-only) |
| `libera_instance_set_layer(instance, name)` / `libera_instance_layer` | per-instance override; empty = package default |
| `libera_instance_set_engine_dilation(instance, factor)` | Unreal `CustomTimeDilation`; 1 elsewhere |
| `libera_layer_info(world, name, out)` | clock, views, reference view, budget group (engines use it for filters and statistics) |
| `libera_layers_count` / `libera_layer_name_at` | enumerate for statistics and MCP |

`libera_render_description_render_view` becomes `libera_render_description_layer` (views come from the layer).
Custom engines (#139) pass the two deltas and get the same behaviour.

## Determinism and fixed step per clock

- The promise (#144) is per instance and does not change: the same sequence of instance deltas gives the same bits.
  A clock only decides which deltas an instance receives.
- Clocks are derived from the two engine deltas with exact integer-tick arithmetic, the same way effect time is
  kept today, so `Game` with scale 0.25 for 4 frames equals `Game` with scale 1 for 1 frame of the same total ticks.
- `Unscaled` follows wall time, so it is as reproducible as the engine's frame times are (exactly like game time
  today). Replays and tests drive both deltas explicitly.
- Fixed step (#250) runs on the instance's delta: a slowed clock runs fewer steps, a paused clock none; the
  interpolation alpha comes from the same account. The owner correction (#283) is unchanged: it uses the owner's
  present pose at draw time, which a paused owner does not change.

## Editor, MCP, docs

- **Inspector**: a **Layer** card on the effect root and on Spawnable Groups (card definitions in node JSON, like
  other root cards; dropdown of project layers + built-ins). The Fixed Step card shows the clock it runs on.
- **Project settings**: a Layers page (name, clock, views, reference view, budget group) and a Clocks page.
- **Preview**: a toolbar clock control: "Game paused" / "Slow motion ×0.25" / "Normal" applies to the preview's
  `gameDelta` only, so an author sees a menu effect keep running while game effects freeze.
- **MCP**: `libera_layers`, `libera_layer`, `libera_layer_set`, `libera_clock_preview`; statistics `layers[]`.
- **Docs EN/JA**: a "Layers and clocks" page (with "pause menu" and "bullet time" how-tos); camera-views and
  time-and-determinism updated; engine-integration per-engine rows; node availability for the cards.
- **Skills**: the rule goes into `liberafx-design-decisions/references/runtime.md` (clocks) and `drawing.md`
  (views live in layers).

## §9 Test plan

Native (Core):
- Clock math: scale, pause, base, integer ticks; `Game` ×0.25 over 4 frames == ×1 over 1 frame, bit for bit.
- Instance override, engine dilation, unknown layer name (falls back to `Game`, result code + log).
- Fixed step under a paused / slowed clock: steps, dropped time, interpolation alpha held while paused.
- World Field per clock: a `Menu` wind source does not move a `Game` reader; lingering writes decay on their clock.
- Budget groups: `Game` and `Menu` ranked separately; all unlimited = no ranking.

.NET (compiler / editor):
- Layer resolution from project settings, embedding of used definitions, built-ins never written.
- A Spawnable Group with another clock than the root → compile error + red frame.
- Past assets re-frozen; a past `renderView` maps as described.

Engines (Unreal 5.9, Unity 6.3, Godot 4.8; each with one `Game` effect, one `Menu` effect, one named-clock effect;
`-RenderOffscreen` for Unreal):

| Case | How | Check |
|---|---|---|
| Pause | UE `SetGamePaused(true)`; Unity `Time.timeScale = 0`; Godot `get_tree().paused = true` | `Game` effect: positions and counts identical across 60 paused frames, still drawn (pixels > 0); `Menu` effect: advanced by the unscaled time (positions differ, matches a reference run with delta = real delta) |
| Slow motion | UE `TimeDilation = 0.25`; Unity `timeScale = 0.25`; Godot `Engine.time_scale = 0.25` | `Game` effect advanced 0.25× (equals the reference run at 0.25 delta, bit for bit on CPU); `Menu` 1× |
| Per-actor dilation (UE) | owner `CustomTimeDilation = 0.5` | `Game` effect 0.5× |
| Native "run while paused" | UE owner `bTickEvenWhenPaused`; Godot player `PROCESS_MODE_ALWAYS` | `Game` effect keeps running while paused |
| Menu open | game camera far away + menu camera | `Menu` effect drawn only by the menu camera (0 pixels in the game camera), its LOD level and budget ranking unaffected by the game camera distance, never skipped as unseen |
| Photo mode | pause + move the game camera | `Game` camera-facing sprites/ribbons face the new camera position (per-view evaluation with delta 0) |
| Named clock | `SetLiberaClock("EnemyTime", 0, true)` | only that clock's effect freezes |
| Same effect, two layers | one package, two components, one overridden to `Menu` | pause freezes one, not the other |
| Fields | `Menu` wind + paused `Game` smoke reading wind | smoke unchanged during the pause |

## Order of work (after the user's answers)

1. Core clocks + C ABI + native tests.
2. Compiler / package (`layer`, embedded definitions), editor cards, project settings, MCP; past assets re-frozen.
3. Engines: Unreal (tick while paused, deltas, dilation), Unity (two deltas), Godot (can_process + unscaled
   measure), each with the engine tests above.
4. Field world per clock, budget groups, statistics.
5. Docs EN/JA, skills, preview clock control.

## Open questions for the user

1. **Name.** "Layer" collides with engine words (Unreal editor layers / data layers, Unity Layers for physics and
   culling, Godot visual / physics layers). Recommendation: **"Effect Layer"** in UI and docs, `layer` in data
   and API.
2. **Paused game effects.** Keep drawing the frozen picture (recommended) or hide them?
3. **World Fields across clocks.** One field world per clock (recommended), or one shared world?
4. **Same effect in menu and game.** Per-instance layer override on the component (recommended)?
5. **Engine-native "run while paused"** (Unreal `bTickEvenWhenPaused` on the owner, Godot `process_mode`): honour
   it for the `Game` clock (recommended), or let only the LIBERA FX layer decide?
6. **Unreal per-actor `CustomTimeDilation`**: applies to `Game`-clock effects of that actor (recommended, as
   Niagara does)?
7. **Budgets.** One budget group per layer, `Menu` separate from `Game` (recommended)?
8. **Groups inside one effect.** Same clock as the root only, compile error otherwise (recommended)?
