# Instance game tags and time source (#289)

Status: design, 2026-12-17 (rethought from the root with the user; replaces the earlier "layers" design). Nothing is
built yet. Open points at the end.

## Why

Every game ends up writing its own effect manager: menu effects that keep running while the game is paused, effects
of a battle that must go when the battle ends, a cutscene that hides the player's buff marks but keeps a huge
explosion going. Each team writes this again. LIBERA FX can absorb the mechanical part so a team's VFX programmer
only writes the rules, while **LIBERA FX makes no game judgment** (poison vs nuke, battle vs field): the game decides
per tag.

## Decisions (user, 2026-12-17)

1. **No layers, no named clocks, no per-layer view or reference view, no clock table in Core.** Core advances an
   instance by the delta it is given, nothing more.
2. **Time source is an engine-runtime setting** per component / instance, in each engine's own words. Authoring and
   package: no change for time.
3. **Two tag sets, never mixed.** "Effect space is the effect designer's; the game world is the team's rules."
   - **Effect tags** (exist today: Field layer container tags, `WorldFieldTable.EffectTags`) stay the effect
     designer's world (World Field publishing and gathering, etc.). Meaning unchanged.
   - **Game tags** (new): the team's game rules. Set effect-wide on the asset (its own card / field, separate from
     effect tags) **and** passed as a required tag container when an instance is created.
     Instance game tags = asset game tags ∪ creation tags. Unknown tags are ignored.
4. **World operations by game tag**: hide display, hide and freeze, end, kill, and enumerate handles so the game
   decides itself.
5. **Render View stays exactly as today** (each scope names its view, default `Game`).
6. **#290** (game-facing engine API) builds on the creation options (game tags + time source).

## Time source (engine runtimes only)

Each plugin offers the choice the way its engine already does for its own particles and nodes. Core only receives
the resulting delta.

| Engine | Setting on the component / node | Delta passed to Core |
|---|---|---|
| Unity | **Use Unscaled Time** (like `ParticleSystem.main.useUnscaledTime`). `Update` never stops | off: `Time.deltaTime` (0 while `timeScale` = 0); on: `Time.unscaledDeltaTime` |
| Godot | the node's own **`process_mode`** (Inherit / Pausable / When Paused / Always / Disabled) plus **Ignore Time Scale** | 0 when the node cannot process (`!can_process()`); else the process delta, or a real-time delta measured from `Time.get_ticks_usec()` when ignoring `Engine.time_scale` |
| Unreal | **Tick Even When Paused** (`bTickEvenWhenPaused`, the engine's flag) plus **Use Real Time** | off: world delta (Global Time Dilation) × owner `CustomTimeDilation`, 0 while paused unless ticking when paused; on: `World->DeltaRealTimeSeconds` |

- The shared effect world's own tick runs even while paused (Unreal tick functions `bTickEvenWhenPaused`; Godot shared
  world already `PROCESS_MODE_ALWAYS`; Unity `Update` always runs), so each instance gets its own delta, possibly 0.
- A paused instance (delta 0) keeps drawing its frozen picture and still evaluates per view (#285), so a photo-mode
  camera sees sprites face it.
- Determinism (#144), fixed step (#250), interpolation and the owner correction (#283) run on the instance's delta,
  unchanged. Child instances use their parent's delta.
- Each row is checked against the engine source of the supported versions at implementation, with a test.

## Game tags

- **On the asset**: a **Game Tags** card on the effect root (separate from the Field / effect tags card), a tag
  container in the package's effect description. Tags come from the project's tag list (Gameplay Tag style, dot
  hierarchy, no free typing), like effect tags; the two lists are separate.
- **At creation**: the creation call takes a tag container (required argument; may be empty).
- **Instance game tags** = asset ∪ creation. Children inherit their parent's set.
- **Never mixed with effect tags**: effect tags never match game operations, game tags never take part in World Field
  publishing / gathering. Package, C ABI and engine APIs keep them in separate fields.
- Unknown tags (not in the runtime's tag list, or no list at all) are kept as plain strings and simply match nothing
  the game does not ask for; no error.

## World operations by game tag

All take a **tag query**: a container plus a mode, **any** (the instance has at least one of the tags) or **all**
(it has every tag); a tag matches its children (`Battle` matches `Battle.Enemy`). Optionally an **exclude** container
("everything except `Keep.Cutscene`").

| Operation | Effect | Undo |
|---|---|---|
| **Hide** | stop drawing; simulation continues on its delta | Show |
| **Hide and freeze** | stop drawing and advance by 0 | Show (resumes) |
| **End** | send the end signal (Stop): no new spawns, particles finish their lives, then the instance is released | — |
| **Kill** | release at once, GPU buffers too (#274), no further frame | — |
| **Find** | fill an array of instance handles that match; the game then decides per handle | — |

- Operations act on the instances matching at the time of the call. Hide / freeze are per-instance states, so an
  instance created afterwards is unaffected, and Show by the same query undoes them.
- Per-handle equivalents exist (hide, freeze, end, kill one instance), so Find + per-handle calls cover any rule the
  game has.
- Statistics show counts per state (hidden, frozen, ending).

## C ABI (new)

Format version stays 1 (prerelease, no old-format readers). Result-code rules as usual.

```c
typedef struct LiberaTagContainer { const char* const* tags; uint32_t count; } LiberaTagContainer;

typedef struct LiberaInstanceOptions {
    uint32_t size;                 /* sizeof, for later fields (#290) */
    LiberaTagContainer gameTags;   /* required; count may be 0 */
} LiberaInstanceOptions;

typedef struct LiberaTagQuery {
    LiberaTagContainer tags;
    uint32_t matchAll;             /* 0 = any, 1 = all */
    LiberaTagContainer exclude;
} LiberaTagQuery;
```

| Function | Purpose |
|---|---|
| `libera_spawnable_host_pool_acquire_with_options(pool, options, out)` | create with game tags |
| `libera_spawnable_host_game_tags(host, ...)` | read the instance's set |
| `libera_effect_world_find_by_game_tags(world, query, handles, capacity, outCount)` | enumerate |
| `libera_effect_world_hide_by_game_tags` / `_freeze_` / `_show_` / `_end_` / `_kill_` `(world, query, outCount)` | operations |
| `libera_spawnable_host_set_hidden` / `_set_frozen` / `_end` / `_kill` | per handle |

Time source needs no new C ABI: the delta already passed per instance stays the only input.

## Editor, MCP, docs

- Game Tags card on the effect root; project tag list gains a separate **Game tags** list.
- Preview: a "Game tags" test panel (apply hide / freeze / end / kill to preview instances).
- MCP: read / set the asset's game tags; statistics per state.
- Docs EN/JA: "Game tags" and "Time while paused" pages (per-engine setting names), the effect-tag / game-tag split
  explained.

## Test plan

- Native: tag union and inheritance; any / all / exclude / child matching; each operation (hide keeps simulating,
  freeze holds bits, end finishes naturally, kill frees at once and allocates nothing in the frame); effect tags never
  match game queries and game tags never reach World Fields.
- .NET: card, package field, tag list split, unknown tags kept.
- Engines (Unreal 5.9, Unity 6.3, Godot 4.8): pause with each time-source setting (frozen vs running, still drawn);
  slow motion (UE dilation / Unity `timeScale` / Godot `time_scale`) scaled vs real; UE owner `CustomTimeDilation`;
  hide / freeze / end / kill by tag (pixels 0, resource count 0, tagged-excluded effects drawn).

## Order of work

1. Core: instance game tags, creation options, operations, find, C ABI, native tests.
2. Converter / editor: Game Tags card, package field, tag list, MCP.
3. Engines: time-source settings, creation with tags, operations exposed (with #290), engine tests.
4. Docs EN/JA, skills.

## Open points

1. Query default: **any** with an optional exclude list (recommended) — confirm.
2. Should "end" on an already-ending instance or "kill" during "end" be silently fine (recommended: yes, idempotent)?
3. Game tag list location: a separate section of the existing project tag list file (recommended) or its own file.
