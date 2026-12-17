# Layers: the clock, views and reference camera of an effect instance (#289)

Status: design, rewritten 2026-12-17 to the user's answers on #289. Nothing is built yet. Two small points are left
for the user at the end.

## Why

Games show effects in two worlds at once: the game itself and menus (pause menu, inventory, title screen). When the
game pauses, each engine stops game time in its own way, and menu effects must keep running. Today a paused engine
stops every LIBERA FX effect, so a game ticks its menu effects itself, per effect; a menu effect is also measured
against the game camera for LOD and skip-unseen, so it can drop detail or vanish because of where the game camera
stands. Cutscenes add a second need: hide (or remove) the effects that are on screen at that moment, except the
ones the game wants to keep.

Goal (user, 2026-12-17): install the plugin and pick a setting. No per-effect tick code, usable by designers.

## Decisions (user, 2026-12-17, #289 comments)

1. **The name stays "Layer".** Inside an engine, the engine's words; in LIBERA FX, LIBERA FX's words.
2. **A layer belongs to an instance, not to content.** Neither the effect package (`.lfxp`) nor a Spawnable Group
   holds a layer. The runtime chooses it **when it creates an instance** (plays an effect). Not given → `Game`.
   Child instances (Spawnable Groups, nested effects) inherit their parent's layer.
3. **Paused `Game` effects keep drawing** (the frozen picture).
4. **Cutscene control by tag**: either **hide the display** or **remove the effects** (stop and clean up) that exist
   at that moment; effects carrying the given keep-tags stay.
5. **World Fields are not split per clock.** Content that must not mix is separated with Field tags, as today.
6. **Follow the engines' run-while-paused settings** (Unreal tick-when-paused, Godot `process_mode`).
7. **Unreal `CustomTimeDilation` applies** to `Game`-clock effects of that actor.
8. **Budgets are not per layer.** One budget for the world, as today (a menu often draws the player into a render
   target shown in the UI; split budgets would make that painful).

## The concept

A **layer** is a named runtime setting with three parts:

| Part | What it decides | Today |
|---|---|---|
| **Clock** | how much time the instance gets each frame | always the engine's game time × instance time scale |
| **View** | which camera view draws the instance's scopes that do not name a view | every scope names its Render View (absent = `Game`) |
| **Reference view** | which camera LOD, budget ranking distance, draw order and skip-unseen use | the effect's Game camera |

### Built-in layers (always present, no setup)

| Layer | Clock | View | Reference view |
|---|---|---|---|
| `Game` (default) | `Game` | `Game` | `Game` |
| `Menu` | `Unscaled` | `Menu` | `Menu` |

The user's menu case: play the effect with layer `Menu` (a component property, or an argument of the play call).

### Custom layers and clocks

- **Clocks**: `Game` (engine game time), `Unscaled` (real time), and named clocks a game defines: base (`Game` or
  `Unscaled`) × own scale, × 0 while paused. Used for "bullet time for enemies only" and similar. The game drives a
  named clock with one call (`scale`, `paused`), never per effect.
- **Custom layers** (name, clock, view, reference view) are defined **on the runtime side**, because content does not
  hold layers: in the plugin's own runtime settings of each engine (Unreal plugin settings, Unity settings asset,
  Godot project settings under `libera_fx/`), or at run time through the API. The plugin only reads and writes its
  own settings, never the user's engine project settings (drawing rule from #285).
- The instance time scale (`setTimeScale`) stays: effect time = clock delta × instance time scale
  (× Unreal `CustomTimeDilation` for the `Game` clock).

### Views: a layer gives the default view

A scope's Render View in the package stays as it is (authoring: "this group draws into the `Minimap` view"). Its
meaning changes in one place: **a scope that names no view draws into its instance layer's view** (today: `Game`).
A scope that names a view keeps it. So a `Menu` instance draws in the menu camera with no change to the asset, and
an effect that deliberately sends one group to another view still does.

## Who does what

### Core

- The effect world holds a **clock table** (built-ins + named clocks: base, scale, paused) and a **layer table**
  (built-ins + custom layers). Unknown layer name → result code, logged once, instance uses `Game`.
- Each frame the engine gives the world **two deltas**: `gameDelta` (engine game time, already paused / dilated the
  engine's way) and `unscaledDelta` (real time). Core derives every clock's delta from them with the exact
  integer-tick arithmetic of effect time.
- An instance's layer is fixed at creation (it may be changed later by an explicit call; children follow).
  Its frame delta = clock delta × instance time scale × engine dilation. Everything after that is unchanged:
  the determinism promise (#144), the fixed-step account (#250), interpolation and the owner correction (#283) run
  on the instance's own delta.
- **Tags on instances**: an instance carries the package's effect tags plus tags given at creation (Gameplay Tag
  style, dot hierarchy). The cutscene calls (below) match against them.
- **Cutscene calls** (world level):
  - `hide display (keepTags)`: every instance alive now and not matching a keep-tag stops drawing; it keeps
    simulating on its clock. Instances created afterwards draw normally. `restore display` shows them again.
  - `remove effects (keepTags)`: every instance alive now and not matching a keep-tag is stopped and released at once
    (GPU buffers too, #274), like Stop with immediate clean-up.
- Reference view drives LOD (#146), the budget's distance ranking (one world budget), draw order sort point (#130)
  and skip-unseen (#254: "seen" = drawn by a camera of the layer's view).
- **World Fields**: one field world, as today. Each source writes and decays on its own instance's delta; a paused
  `Game` source therefore holds its lingering writes. Menu content that must not read game wind uses Field tags.

### Engine runtimes (the plugins)

1. **LIBERA FX keeps ticking while the game is paused** (the plugin's own update).
2. They pass the two deltas with each engine's meaning of game time, and honour the engine's run-while-paused setting
   of the owner for the `Game` clock.
3. Unreal passes the owner's `CustomTimeDilation`.

| | Pause | Game delta | Unscaled delta | Keep ticking while paused |
|---|---|---|---|---|
| Unreal | `SetGamePaused` → `UWorld::IsPaused()` | `World->GetDeltaSeconds()` × owner `CustomTimeDilation`; 0 while paused unless the owner ticks when paused (`bTickEvenWhenPaused`) | `World->DeltaRealTimeSeconds` | `bTickEvenWhenPaused` on the component tick and the shared world's kick / complete tick functions |
| Unity | `Time.timeScale = 0` | `Time.deltaTime` | `Time.unscaledDeltaTime` | Update already runs |
| Godot | `SceneTree.paused` | process delta; 0 when the player node cannot process (`!can_process()`), so `PROCESS_MODE_ALWAYS` / `WHEN_PAUSED` players keep running | measured from `Time.get_ticks_usec()` | shared world is already `PROCESS_MODE_ALWAYS` |

Each row is re-checked against the engine source of the supported versions at implementation, with a test.

### Game programmer

- Chooses the layer when playing an effect: the component's **Layer** property (empty = `Game`), or the play call's
  argument. Optionally adds instance tags.
- Optionally drives named clocks (one call per clock) and uses the cutscene calls.
- Tags cameras with views, as today, or uses `MenuCamera`.

## The seam with #290 (engine runtime API)

#290 designs the game-facing API (Play / Stop / Pause / Resume / Restart, create instance with layer, Signal /
Property, events, time, quality, cutscene hide). Layers and #290 share **instance creation**, so Core gets one
extensible creation-options struct now and #290 builds the engine API on it:

```c
typedef struct LiberaInstanceOptions {
    uint32_t size;               /* sizeof, for later fields */
    const char* layer;           /* NULL or "" = Game */
    const char* const* tags;     /* instance tags, may be NULL */
    uint32_t tagCount;
} LiberaInstanceOptions;
```

## C ABI (new)

All follow the C ABI result-code rules. Package format: no change (format version stays 1).

| Function | Purpose |
|---|---|
| `libera_spawnable_host_pool_acquire_with_options(pool, options, out)` | create an instance with layer and tags; the plain acquire = `Game`, no tags |
| `libera_spawnable_host_set_layer(host, name)` / `libera_spawnable_host_layer` | change / read later; children follow |
| `libera_spawnable_host_set_engine_dilation(host, factor)` | Unreal `CustomTimeDilation`; 1 elsewhere |
| `libera_effect_world_advance_clocks(world, gameDelta, unscaledDelta)` | per frame, before the instances advance |
| `libera_effect_world_clock_define` / `_set(world, name, scale, paused)` / `_get` | named clocks (built-ins read-only) |
| `libera_effect_world_layer_define(world, name, clock, view, referenceView)` / `libera_effect_world_layer_info` / count / name-at | custom layers; enumeration for statistics |
| `libera_effect_world_hide_display(world, keepTags, count)` / `libera_effect_world_restore_display(world)` | cutscene: hide what is on screen now |
| `libera_effect_world_remove_effects(world, keepTags, count)` | cutscene: stop and release now |

Custom engines (#139) pass the two deltas and get the same behaviour.

## Editor, MCP, docs

- **No Layer card in the asset** (content holds no layer). The Render View card's "none" option reads "Instance
  layer's view (default)".
- **Preview toolbar**: layer to preview with (`Game` / `Menu` / project custom) and a clock control ("Game paused" /
  "Slow ×0.25" / "Normal") applied to the preview's `gameDelta`, so an author sees a `Menu` effect keep running while
  `Game` effects freeze.
- **MCP**: `libera_preview_layer` / `libera_clock_preview`; statistics gain `layers[]` (instances, clock state).
- **Statistics**: per layer: instance counts, clock (paused / scale), hidden-by-cutscene counts.
- **Docs EN/JA**: "Layers and clocks" page (pause menu, bullet time, cutscene hide how-tos); camera-views and
  time-and-determinism updated; per-engine component property docs.

## Test plan

Native (Core):
- Clock math: scale, pause, base, integer ticks; `Game` ×0.25 over 4 frames == ×1 over 1 frame, bit for bit.
- Instance options: layer, tags, unknown layer (falls back to `Game`, result code); children inherit.
- Default view: a scope without a view draws in the layer's view, a named view stays.
- Fixed step under a paused / slowed clock: no steps while paused, interpolation alpha held.
- Cutscene: hide keeps simulation and spares keep-tags; instances made after the call draw; remove releases at once
  and allocates nothing in the frame.

Engines (Unreal 5.9, Unity 6.3, Godot 4.8; `-RenderOffscreen` for Unreal):

| Case | Check |
|---|---|
| Pause | `Game` effect identical across 60 paused frames and still drawn; `Menu` effect advanced by unscaled time |
| Slow motion (UE `TimeDilation`, Unity `timeScale`, Godot `Engine.time_scale` = 0.25) | `Game` 0.25× (bit-equal to the reference run), `Menu` 1× |
| Per-actor dilation (UE) | owner `CustomTimeDilation = 0.5` → `Game` effect 0.5× |
| Engine run-while-paused | UE owner `bTickEvenWhenPaused`, Godot `PROCESS_MODE_ALWAYS` → `Game` effect keeps running |
| Menu open | `Menu` effect drawn only by the menu camera; its LOD and skip-unseen ignore the game camera |
| Same package, two layers | two components, one `Menu`: pause freezes one only |
| Cutscene hide / remove | untagged effects hidden (pixels 0) / released (resource count 0); keep-tagged effects drawn |

## Order of work

1. Core clocks, layer table, instance options, tags, cutscene calls, C ABI, native tests.
2. Default-view rule in the converter / runtime; editor preview controls, MCP, statistics.
3. Engines: Unreal (tick while paused, deltas, dilation, Layer property), Unity (two deltas), Godot (can_process +
   unscaled measure); engine tests.
4. Docs EN/JA, skills.

## Left for the user

1. **Default view from the layer** (above): a scope that names no Render View draws into its instance layer's view;
   a named view stays. Recommended, since it makes `Menu` work with no asset change.
2. **Hidden effects keep simulating** during a cutscene hide (so they are in the right state when shown again).
   Recommended; the other choice is to freeze them while hidden.
