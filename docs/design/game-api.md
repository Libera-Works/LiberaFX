# The game API: controlling an effect from a component or node (#290)

Status, 2026-12-25. Built: **Finish** (§6), the six defect fixes (§1.6), **A1** (§7), **A2** (one object per engine, its states and the names
of §3), hearing a Signal by name (§8, §9), the global scope in the engines (**G3**), the clips (**C1** to **C4**) and **R4**.
Built from **A3**: the initial values on each component, and the ports before Play (#424); the Finished event, "when finished" and
the error event in Godot (§10); setting a property before Play (§11). Not built from it: starting late, hiding or freezing one effect by itself. **A4** is not built:
advancing by hand is in Core and the C ABI only. Of **S**, the page is written (`docs/site/control-from-the-game.md`).

**§0.1 and §1 describe the engines before A2** and stay as the reason for the names of §3. What an engine has today is in the
guides (`docs/site/game-io.md`, `docs/site/engine-integration.md`).

Parts of #290 with a note of their own: [global-game-io.md](global-game-io.md) (the global scope),
[clips.md](clips.md) (#370) and [root-as-spawnable.md](root-as-spawnable.md) (#369).

Builds on [instance-tags-and-time.md](instance-tags-and-time.md) (#289, built),
[time-determinism.md](time-determinism.md) (#144, #147, #250), [quality-lod.md](quality-lod.md) (#146, #231, #233) and
[engine-resources.md](engine-resources.md) (#97).

How to read it: **[code]** = read in the code at `64ee66932`; **[assumed]** = not checked. §0.1 was read again at
`96509bdef` (2026-12-22). Nothing was run for the readings. Everything under
"Proposal" is a proposal.

Short paths used below:

| Short | Path |
| --- | --- |
| `Host*` | `Core/Source/Host/LbSpawnableHost*.cpp` |
| `LbInterop*.h` | `Core/include/liberafx/` |
| UE `Spawnable*`, `Effect*` | `Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaRuntimeForUnreal/{Public,Private}/Components/Libera{Spawnable,Effect}Component*` |
| Unity `Component*` | `Plugins/Unity/Runtime/Components/LiberaFxSpawnableComponent*.cs` |
| Godot `Player*` | `Plugins/Godot/src/Player/LiberaFxGodotPlayer*` |

## 0. Already decided (not reopened here)

- No layers and no named clocks (#289). "Layer at creation" in #290 therefore means the **game tags** at creation.
- The time source is a setting of the component in each engine's words. A paused effect keeps drawing.
- One **Stop** with an optional Signal name: an empty name, or an effect without that Signal, stops at once.
- LIBERA FX makes no game judgment. No update-rate LOD inside it: the game decides and advances by hand (#235).
- The quality tier is LIBERA FX's own and the game passes it. Budget is unlimited unless a profile sets it.
- Creation takes one options struct with `size` first. Core creates no threads.
- One component per effect, made at load; fire with Signals, do not create components at fire time (#257).
- Each engine speaks its own words; Core keeps the meaning.

### 0.1 Every operation: what existed and what was missing on 2026-12-22

**=** exists with the meaning of §2.3, perhaps under another name; **≠** exists and differs without a reason; **–** missing.
"When" is the timing all engines get. "Now" and "next step" are explained in §2.3.

| Operation | When | Unreal | Unity | Godot | C ABI |
| --- | --- | --- | --- | --- | --- |
| Play | now | ≠ `Play(true)` restarts | ≠ `Play(true)` restarts | ≠ `play(bytes, duration)`, `play_package` | = acquire, first advance |
| Restart | now | ≠ an argument of Play | ≠ an argument of Play | ≠ is Play | = |
| Pause / Resume | now | ≠ `Pause`, resume is `Play(false)` | = `Pause`, `Resume` | = `pause`, `resume` | = no frame |
| Stop at once | now | = `Stop`, and ≠ `ForceTerminate` beside it | the same two | the same two | = |
| Stop with a Signal, one effect | now | – (by tag only) | – (by tag only) | – (by tag only) | = `stop_with_signal` |
| Finish, with or without a time | now | = `Finish` | = `Finish` | = `finish` | = `finish` |
| Start late (*t* seconds ago) | now | – | – | – | = `advance_by` |
| Spawn from code | now | ≠ attached only, no scale, never released | – | by hand | = acquire |
| Prepare without playing | now | – | – | – | = |
| When finished: nothing, hide, destroy | after Finished | – | – | – | caller |
| Send a Signal, plain or valued | now | = five typed functions | = three typed | = `…_at`, no colour or transform form | = |
| Set a property | next step | = all forms | ≠ position and transform only as raw numbers | ≠ the same | = |
| Read / clear a property | now / next step | – (reads by node id) | – (the same) | – (the same) | = `get_game_property`, `clear_game_property` |
| Values before Play | first step | – `NotReady` | – `NotReady` | – `NotReady` | = |
| One child instance: property, Signal | next step / now | = | = | ≠ no generation, no getter | = |
| **Global** property, Signal, output | next advance | – | – | – | – |
| Position in an Output Signal | with the event | – | – | – | – |
| State as one enum | now | ≠ `bIsPlaying`, false in a pause | ≠ three bools | ≠ `is_playing`, true in a pause | = bits |
| Effect time | now | = | = | = | = |
| Finished event with a reason | after the last Signal | – | – | – | poll |
| Output Signals | after the advance | = `OnGameIoEvent` | = `GameIoEventReceived` | = `game_io_event` | = |
| Error event | when it happens | = | = | ≠ return code and log only | result |
| Time scale | next step | ≠ `PlayRate` and `SetTimeScale` | = | = | = |
| Advance by hand | this frame's advance | – | – (previews only) | ≠ `advance`, outside the shared advance | = `advance_by`, frame flags |
| Seed, interpolation | next Play / draw | = seed; ≠ interpolation in C++ only | = | = | = |
| Quality: all, one effect | next step | = all; – one | = all; – one | = both | = |
| Budget priority | next step | – | – | – | = |
| Hide, freeze, one effect | now / next step | – (by tag only) | – (by tag only) | – (by tag only) | = |
| By tag: hide, freeze, show, stop, find | as above | ≠ Find returns the inner object | = | = | = |
| Wrong thread | – | ≠ stops a development build | ≠ throws or `Busy` | ≠ other codes | = `Busy` |

## 1. Inventory

All of this section is [code] unless marked.

### 1.1 What is public today

| Engine | What a user places | What plays |
| --- | --- | --- |
| Unreal | `ULiberaEffectComponent` (`EffectComponent.h:21`), `ALiberaEffectActor` | `ULiberaSpawnableComponent`, created by the first (`Private/Transport/LiberaEffectPackagePlayback.cpp`, `PlayPackage`) |
| Unity | `LiberaFxSpawnableComponent` | the same |
| Godot | `LiberaFxEffect` (`liberafx_effect_playback.gd`) | `LiberaEffectPlayer`, created as its child; also used on its own |
| C ABI | | `LiberaSpawnableHostHandle`, optionally in a `LiberaEffectWorldHandle` |

Unreal and Godot each have an outer object with an incomplete copy of the inner one's API:

- Unreal's outer component has no Game Tags, Seed, Use Real Time, `SetTimeScale`, Bool property setter, camera views or
  prewarm. `docs/site/engine-integration.md` tells authors to use the outer one; `docs/site/game-tags.md` tells them to
  set tags on the inner one, which is hidden from the Add Component list as "Libera Spawnable (Internal)". So a placed
  Unreal effect can get creation tags only through the component it makes at run time.
- Godot's `LiberaFxEffect` has play, stop, pause, resume, two state queries, bindings, autoplay and a duration. Signals,
  properties, tags, time scale and events need the child player, which it does not expose.

### 1.2 Where a frame happens

| | Inputs are copied | All effects advance | Results reach the game |
| --- | --- | --- | --- |
| Unreal | component tick: `TG_DuringPhysics` (the engine's group for components), or later when it waits for a mesh that ticks later | on a task from the start of `TG_PostUpdateWork`, or after the actors' tick when an effect ticks later than that; joined before the end-of-frame updates, or earlier when the game touches an effect (`LiberaSharedEffectWorld.cpp`) | game thread, when the frame completes |
| Unity | the component's `LateUpdate` (`Component.cs:370`) | the shared object's `LateUpdate`, order 32000 (`LiberaFxSharedSimulation.cs:11`) | right after, same `LateUpdate` |
| Godot | the player's `_process` (`Player.cpp:666`) | the shared node's `_process`, last priority (`Player.h:149`) | right after, same `_process` |
| C ABI | `libera_frame_inputs_publish` | `libera_effect_world_advance` or `libera_spawnable_host_advance` | the caller drains events |

An effect that cannot share, or that is past the shared world's limit (1,024 by default), advances in its own
component's turn.

### 1.3 Play, pause, stop, end

| Operation | Core / C ABI | Unreal | Unity | Godot |
| --- | --- | --- | --- | --- |
| Play | create or acquire, options, `advance(0, 0)` | `Play(bRestart = true)` | `Play(restart = true)` | `play` / `play_package(bytes, duration = -1)`: always restarts |
| When | start step inside the call; no time passes | same; with a skeletal source, at the next tick | same; with a skeletal source, at the next `LateUpdate` | same; inside a script action, at the next advance |
| Pause | nothing: the engine stops advancing | `Pause()`, no result, accepted with nothing playing | `Pause()` with a result; `NotReady` when nothing plays | `pause()`, same as Unity |
| Resume | nothing | no function: `Play(false)` | `Resume()` or `Play(false)` | `resume()` |
| Stop at once | `libera_spawnable_host_stop` | `Stop()`: a result on the inner component, none on the outer | `Stop()` with a result | `stop()`, no result |
| Finish (§6) | `libera_spawnable_host_finish(host, seconds)` | `Finish(Seconds = -1)` | `Finish(seconds = -1)` | `finish(seconds = -1)` |
| Force | `libera_spawnable_host_force_terminate` | `ForceTerminate()` | same | `force_terminate()` |
| End a child instance | scope arguments of the force and end-request functions | `ForceTerminateChild`, `NotifyChildEndRequest` | same | `force_terminate_child`; no end request |
| Stop after a duration | engine side | none | none | the `duration` argument |
| Autoplay | | `bAutoPlay` in `BeginPlay` | `playOnEnable`, in `OnEnable`; `OnDisable` stops | `autoplay`, on `LiberaFxEffect` only |
| Seek | none: time only goes forward | `EvaluateAtTime` exists and always fails (`EffectComponent.cpp:212`) | `AdvancePreview(time)`, preview mode only | `advance(delta)`, forwards only |

All of these act inside the call. Details that differ or surprise:

1. **Play(false) on a finished effect**: Unreal `NotReady`; Unity `Ok`, and nothing plays (`Component.cs`, `Play`).
2. **After a natural finish**: Unreal and Unity keep the instance, so statistics and values can still be read; Godot
   drops it and stops processing.
3. **Finish at the root**: emission stops; the effect waits for its root CPU particles, Spawnable instances, Delays and
   routes (`drainCount`, `finishIfQuiescent`), and for its root GPU particles as long as they can live (§6).
4. **Force and Stop** differ in events: Force publishes "force terminated" and leaves a dead instance that a `Stop`
   releases. Neither fires On Destroy.

### 1.4 Signals, properties, matrices, resources

| | Takes effect | Same in all engines? |
| --- | --- | --- |
| `fire_game_signal`, `_value` | **inside the call**, at the instance's present effect time: the graph runs now (`HostInputs.cpp`, `fireGameSignalImpl`) | Unreal and Unity also deliver the Output Signals it causes inside the call; Godot delivers them at the next advance |
| `set_game_property`, spatial | stored now, read by the next evaluation; last write wins | yes |
| instance property / signal | same, for one live child instance | Unreal and Unity can ask for the instance's generation; no such function was seen in Godot's bindings, nor a property getter |
| Owner Matrix | written by the engine from the component's transform before each advance; a hand-written one is overwritten | yes |
| Effect origin | at the next Play | yes |
| Engine Resources (bindings) | at the next Play | yes; Unreal `AssetBindings`, Unity asset or `Engine Bindings`, Godot `set_*_binding` |

Names differ: `FireGameSignalWithValues` / overload of `FireGameSignal` / `fire_game_signal_value`;
`FireGameSignalAtLocation` / `FireGameSignalAt` / `fire_game_signal_at`. Typed forms (Float, Color, Transform) are
complete only in Unreal; location and transform *property* setters exist only in Unreal.

Nothing can be set before Play: the instance does not exist until Play, and Play runs the start step, which births the
burst of time 0. So **a burst at time 0 always uses the package's default property values**, in every engine. A
property set before Play returns `NotReady`.

### 1.5 Time, quality, tags, states, events

| | Unreal | Unity | Godot | C ABI |
| --- | --- | --- | --- | --- |
| Time scale | `SetTimeScale(ratio)` (inner) and `PlayRate` (both) | `TimeScale`, serialized as `playRate` | `set_time_scale` | `libera_spawnable_host_set_time_scale`, 0 to 1,000,000 |
| Time source | Use Real Time, Tick Even When Paused | Use Unscaled Time | Process Mode, Ignore Time Scale | the delta given |
| Advance by hand | none | none (`AdvancePreview` is for previews) | `advance`, `advance_together`: at once, outside the frame's shared advance | `advance`, `effect_world_advance` |
| Interpolation | `SetRenderInterpolation`, C++ only | `RenderInterpolation` | `set_render_interpolation` | `..._set_render_interpolation` |
| Quality tier | library, global | static, global | static, global, **and** per node | per host |
| Budget priority | none | none | none | `libera_spawnable_host_set_budget_priority` |
| Tag operations | library | static class | static class | world functions, and per host |
| Hide, freeze, stop with a Signal on *one* component | none | none | none | `..._set_hidden`, `_set_frozen`, `_stop_with_signal` |
| Playing? | `bIsPlaying` (false while paused) | none (`IsRootFinished`, `IsPaused`) | `is_playing()` (true while paused) | `..._game_state`, `..._root_finished` |
| Time | `TimeSeconds` | `ElapsedTime` | `get_effect_time()` | `..._time_snapshot` |
| Statistics | struct | struct | Dictionary | `Statistics.h` |
| Finished event | none | none | none | poll `..._root_finished` |
| Instance events | `OnHostEvent` | `HostEventReceived` | none | `..._next_event` |
| Output Signals | `OnGameIoEvent` | `GameIoEventReceived` | `game_io_event` | `..._next_game_io_event` |
| Error | `OnRuntimeError`, `LastError` | `RuntimeError`, `LastError`, log | return code; `get_gpu_error` | result |
| Wrong thread | `check`: stops a development build | throws, or returns `Busy` | `InvalidArgument` or `NotReady` | `Busy` |

### 1.6 Defects found while reading (all fixed)

| Defect | Where | Test |
| --- | --- | --- |
| A misspelled Signal name ended the effect | Core | `liberafx_instance_game_io_tests` |
| A full event queue during a Signal became a permanent failure | Core | the same |
| The outer component overwrote a time scale set through a tag query | Unreal | `Libera.Runtime.GameTags` |
| Tag operations missed individually paused effects | Unreal | `Libera.Runtime.GameTags`, `game_tags_smoke`, `LiberaGameTagVerification` |
| An effect that failed in the shared advance neither reported nor stopped | Godot | `advance_failure_smoke` |
| Stop did not cancel a Play that waited for a library | Unreal | `Libera.Runtime.LibraryPendingStop` |

### 1.7 Missing everywhere

A finished event; values before the first step; advancing one instance by an amount of time inside the frame's shared
advance; the per instance forms of hide, freeze and stop-with-Signal; a budget priority on the component; an automatic
release when finished; seek.

## 2. Proposal

### 2.1 One public object per engine

- **Unreal:** `ULiberaEffectComponent` has the whole API. `ULiberaSpawnableComponent`, already hidden from
  the Add Component list, also leaves Blueprint and the documents. Everything that returns an effect (tag queries, events) returns the outer component.
- **Unity:** `LiberaFxSpawnableComponent` is renamed `LiberaFxEffect`, the name of the thing a user places.
- **Godot:** `LiberaEffectPlayer` gains the package, autoplay and binding properties and becomes the node a user
  places, registered as `LiberaFxEffect`. The GDScript wrapper goes.
- **C ABI:** the same handle. Section 3 lists what changes.

### 2.2 States

One state per effect, the same names everywhere, readable as one enum:

| State | Meaning | Time passes | Draws |
| --- | --- | --- | --- |
| Idle | never played, or stopped | no | no |
| Loading | Play was called; something it needs is still loading | no | no |
| Playing | | yes | yes |
| Ending | no more emission; what is alive finishes | yes | yes |
| Finished | ended by itself; last values and statistics still readable | no | no |
| Failed | ended by an error; `LastError` says why | no | no |

**Paused**, **Hidden** and **Frozen** are flags on top of Playing and Ending. "Is playing" is true for Playing and
Ending, paused or not (Godot's meaning today; Unreal's changes).

### 2.3 Operations

"Now" = inside the call. "Next step" = the next time the instance advances, which is this frame if the call comes before
the point in 1.2. C ABI names start with `libera_spawnable_host_` unless the function belongs to a pool or a world.

**Playing**

| Meaning | Unreal | Unity | Godot | C ABI | When |
| --- | --- | --- | --- | --- | --- |
| **Play**: start from 0; continue if paused; nothing if already playing | `Play()` | `Play()` | `play()` | acquire, options, `advance(0, 0)` | now |
| **Restart**: stop, then play | `Restart()` | `Restart()` | `restart()` | `stop`, then acquire again | now |
| **Pause / Resume** | `SetPaused(bool)` | `Pause()` / `Resume()` | `paused` property | no frame, or a hold frame (2.5) | now |
| **Stop at once**: nothing is left, GPU buffers too | `Stop()` | `Stop()` | `stop()` | `stop_with_signal` with an empty name | now |
| **Stop with a Signal**: the effect decides (#289) | `Stop(SignalName)` | `Stop(signal)` | `stop(signal)` | `stop_with_signal` | now |
| **Finish**: stop emitting, let the rest end, at the latest after a time (§6) | `Finish(Seconds)` | `Finish(seconds)` | `finish(seconds)` | `finish` | now |
| **Start late**: play as if started *t* seconds ago | `Play(StartTime)` | `Play(startTime)` | `play(start_time)` | `advance_by` (new) after the start step | now |
| **Seek** to any time | not offered (§5, answered 3) | | | | |

- Play on something already playing does nothing, where today it restarts. Restart has its own name, so the bool
  argument goes, and a repeated Play from a state machine cannot cut an effect short.
- Stop on a Finished effect makes it Idle and lets go of its last values and statistics. Stop with a Signal leaves it Finished,
  because nobody is there to take the Signal. Finish while Loading cancels the wait, as Stop does, with a Signal name too: nothing has started.
- `ForceTerminate` goes from the engine components: for the game it is Stop. Core keeps it for the graph's Force nodes
  and the C ABI.
- Godot's `duration` goes: use Life Time in the effect, or call Finish.

**Creating and destroying**

| Meaning | Unreal | Unity | Godot | C ABI |
| --- | --- | --- | --- | --- |
| Place it | component / actor | component | node | |
| Create from code | `SpawnEffectAtLocation`, `SpawnEffectAttached` | `LiberaFxEffect.Spawn(asset, position, rotation, parent)` (2027-01-02) | `LiberaFxEffect.new()` and `add_child`: two lines, so no helper | `pool_acquire_with_options` |
| Create without playing | `bAutoPlay = false` | `playOnEnable = false` | `autoplay = false` | do not advance |
| Prepare: the instance exists, no time has passed | `Prepare()` | `Prepare()` | `prepare()` | acquire only |
| Options: game tags, seed, time scale, time source, origin, initial properties | arguments / properties | `LiberaFxSpawnOptions` | properties | `LiberaInstanceOptions`, extended |
| Warm the pool while loading | `Prewarm` | same | `prewarm()` | `pool_create` |
| When finished: **nothing** / hide the object / destroy it | `WhenFinished` | `whenFinished` | `when_finished` | the caller releases |

- `WhenFinished` is Nothing by default (§10), also for `SpawnEffectAttached` and `SpawnEffectAtLocation`: the game holds what it returns.
- `SpawnEffectAtLocation` adds a component to an actor that exists, never an actor of its own. It has an absolute place, so it does
  not follow. Its owner is the actor the game names, and its end is the effect's end; without one it is the level's World Settings,
  so the effect outlives its caller and ends with the level.
- Pooling stays inside: the native instance is pooled, so stopping and playing again reuses it. A game that pools its
  own objects needs nothing extra. The documents keep recommending one component and Signals (#257).
- `LiberaInstanceOptions` gains, after `gameTags`: a flags word saying which fields are set, `seed`, `timeScale`,
  `budgetPriority`, start hidden and start frozen. A shorter `size` means defaults.

**Talking to the effect**

| Meaning | Unreal | Unity | Godot | C ABI | When |
| --- | --- | --- | --- | --- | --- |
| Signal | `SendSignal(Name)` | `SendSignal(name)` | `send_signal(name)` | `fire_game_signal` | now |
| Signal with a value | `SendSignalFloat`, `…Color`, `…Location`, `…Transform`, `…Values` | overloads | `send_signal(name, value)`, a Variant | `fire_game_signal_value` | now |
| Property | `SetPropertyFloat`, `…Bool`, `…Color`, `…Location`, `…Transform`, `…Values` | `SetProperty` overloads | `set_property(name, value)` | `set_game_property`, `set_game_spatial_property` | next step |
| Read an Output Property | `GetProperty…` | `TryGetProperty` | `get_property(name)` | new: `get_game_property` | last completed step |
| Back to the package's value | `ClearProperty` | same | `clear_property` | new: `clear_game_property` | next step |
| Owner Matrix | the component's transform | same | the node's transform | `set_owner_matrix`, `frame_inputs_*` | next step |
| Engine Resources | binding list, `SetResource(key, asset)` | same | `resources` Dictionary | host side | next Play |
| List the ports | `GetGameIoPorts` | same | `get_game_io_ports` | `copy_game_io_port_name` | any time with an asset |

- "Game" leaves the names: a component belongs to the game, so `SetGameProperty` says it twice. Raw numbers
  (`…Values`) are effect space; every engine-typed form converts coordinates once, as today.
- A Godot Vector3 is ambiguous (point, direction or plain numbers), so `send_signal` and `set_property` use the port's
  declared kind: World Position converts as a position, Matrix as a transform, others pass unchanged. The existing
  spatial call stays for a direction or a vector. `send_signal` must not be confused with Godot's own `emit_signal`;
  the page shows both.
- The same values work **before Play**: the component keeps them by name and applies them after creation and before
  the start step, so a burst at time 0 sees them. Core already accepts inputs there: the engines write the Owner Matrix
  and the cameras at that point today [code]. Whether the values survive a restart: yes, until cleared (§5, answered 4).
- A Signal before Play is `NotReady`, never queued: it would fire at a moment nobody chose.
- Child instances (`GetInstanceTarget` and the rest) keep their names and gain the missing Godot functions. They are
  for programmers and stay out of the designer's menu.

**Asking and listening**

| Meaning | Unreal | Unity | Godot | C ABI |
| --- | --- | --- | --- | --- |
| State and flags | `GetState`, `IsPlaying`, `IsPaused` | `State`, `IsPlaying`, `IsPaused` | `state`, `is_playing()`, `paused` | `game_state`, two more bits: ending, finished |
| Effect time | `GetEffectTime` | `EffectTime` | `get_effect_time()`, a number | `time_snapshot` |
| Particle counts, cost, counted drops | `GetStatistics` | `Statistics` | `get_statistics()` | `Statistics.h` |
| Bounds | the component's `Bounds` | `Bounds` | `get_aabb()` | the draw description's bounds [assumed] |
| **Finished** event, with a reason: Ended, Stopped, Failed | `OnFinished` | `Finished` | `finished(reason)` | `game_state` after an advance |
| Signal from the effect | `OnSignal` | `SignalReceived` | `signal_received(event)` | `next_game_io_event` |
| Error | `OnError(Result, Message)` | `Error` | `failed(code, message)` | result |

- Finished fires once per Play. It is the last event of that Play, after its Output Signals and after the state
  changed, so a handler may call Play, or destroy the object.

**Time, quality, tags**

| Meaning | Unreal | Unity | Godot | C ABI | When |
| --- | --- | --- | --- | --- | --- |
| Time scale | `TimeScale` | `TimeScale` | `time_scale` | `set_time_scale` | next step |
| Who advances it: **Engine** or **Manual** | `UpdateMode` | `UpdateMode` | `update_mode` | the caller always does | next frame |
| **Advance by this time** (2.5) | `AdvanceBy(Seconds)` | `AdvanceBy(seconds)` | `advance_by(seconds)` | `advance_by` (new), or a frame flag | this frame's shared advance, else the next |
| Interpolation | `bRenderInterpolation` | `RenderInterpolation` | `render_interpolation` | `set_render_interpolation` | next draw |
| Seed | `Seed` | `Seed` | `seed` | `set_seed` | next Play |
| Quality, everywhere | `SetLiberaQualityTier` | `LiberaFxQuality.Tier` | `LiberaFxQuality.set_tier` | `set_quality` per host | next step |
| Quality, one effect (-1 = follow) | `QualityTierOverride` | same | `quality_tier_override` | `set_quality` | next step |
| Budget priority | `BudgetPriority` | same | `budget_priority` | `set_budget_priority` | next step |
| Hide, one effect | `SetEffectHidden` | `Hidden` | `effect_hidden` | `set_hidden` | now |
| Freeze, one effect | `SetFrozen` | `Frozen` | `frozen` | `set_frozen` | next step |
| By game tag: hide, hide and freeze, show, stop, find | as today | as today | as today | as today | as the rows above |

- A cutscene needs no more API: hide or stop everything except `Cutscene` with the exclude list, and show again after.
  Two rules to write down: an effect created while others are hidden is not hidden; and a Signal stop sent to a frozen
  effect is delivered, but the effect cannot end until its time moves again.

### 2.4 Pause, Freeze, Time scale 0, Manual

They look alike, so the pages need this table (Pause and Manual as proposed in 2.5):

| | Effect time | Time that passed meanwhile | Follows its owner, publishes World Fields |
| --- | --- | --- | --- |
| Pause | stands still | discarded | today no; proposed yes, with a hold frame |
| Freeze (tags) | stands still | discarded | yes |
| Time scale 0 | stands still | discarded | yes |
| Manual, between two `AdvanceBy` | stands still | **the game keeps it and gives it later** | yes, with a hold frame |

### 2.5 Advancing by hand

The use from #235: find by tag, and advance far effects once every N frames by the time that piled up.

**What would go wrong if an adapter just left out frames** [code]:

- A host that is not in the frame's list publishes no World Fields that frame (`LbEffectWorld.cpp`: capture runs over
  the given frames), so a far wind source would blink.
- The shared world ages its lingering Fields by the **largest** delta in the frame, so one effect that catches up
  0.25 s would age everyone's by 0.25 s.
- With a fixed step, an advance runs at most 1 to 16 steps (4 by default) and **drops** the rest. Eight frames at once
  at 60 Hz would lose half their time.
- The owner is not read, so an attached effect stays behind its moving owner until the next advance.

**The rule.** In Manual mode the component still takes its place in the frame's shared advance:

- with time given: an **all-steps frame**. It runs every step the time owes, with no drop. The maximum per advance
  protects against hitches, and this is not one: the game asked for the time. One call takes at most 10 s; more is
  `InvalidArgument`, because a mistyped number must not hang the game. (10 s is a proposed number.)
- without: a **hold frame**. The owner and cameras are published, Fields are published, attached draws follow (#283),
  and no simulation runs.
- The world ages Fields by the frame's own delta, not by a manual host's.

In the C ABI this is a `flags` word in `LiberaEffectFrame` (today `reserved`) with `LIBERA_FRAME_ALL_STEPS` and
`LIBERA_FRAME_HOLD`, plus a world delta on the advance. For a lone host,
`libera_spawnable_host_advance_by(host, seconds)` does the same from the host's own clock. Two `AdvanceBy` calls in one
frame add up. A hold frame must cost far less than a step, otherwise thinning saves nothing: measure with 1,000 effects
before finishing the stage.

**"The same total time gives the same result": exactly when**

Compared: the simulated state, bit for bit, after the same total of given time.

| Condition | Why |
| --- | --- |
| The effect has a **fixed step** | Without one, each advance is one step of that length, and one long step is not many short ones. No promise is made. |
| No time is dropped | All-steps frames guarantee it for manual advances. An engine-driven frame can still drop time in a hitch. |
| The total is the same **in ticks** (1/705,600,000 s) | Core turns time into ticks. Amounts summed as 32-bit floats may differ by some ticks, so a step can fall into the next advance. The steps are the same; one may simply not have happened yet. Compare at the same step count. |
| The time scale changes at the same given times | Effect time is the rounded total since the last change of scale, and an advance takes the difference, so the sum does not depend on the split (§7.3). |
| Inputs change at the same effect times | An input is held for the whole bulk advance. A moving owner, a camera, a property or a Signal between the skipped frames is seen later and all at once. An effect that reads none of these is exact. |
| Nothing from outside is read | World Fields of other effects, scene depth, physics and the budget are sampled once per engine frame. |
| Same quality tier, same machine and build | As in the existing contract. |

CPU and GPU particles are each covered: the engines already run GPU programs once per step with that step's recorded
inputs. CPU against GPU is not promised, as today. Without a fixed step a game can still repeat a result by giving the
same sequence of amounts.

**Tests**

1. Native: the existing `fixed-step` fixture, 2 s at 60 Hz. Reference: 120 advances of 1/60 s. Against it: every 2nd,
   4th, 8th and 15th frame in bulk, and an irregular pattern. Particle bytes, event times and step count are equal, and
   dropped time is 0.
2. The same at time scale 0.3 and with a scale change halfway, at equal effect times.
3. A negative control: the same effect without a fixed step must differ, so the test is known to be able to fail.
4. World: a manual Field source and an engine-driven reader; the reader sees the Field on hold frames, and lingering
   ages by the frame's delta.
5. Each engine: the fixture through the component, every frame against every 8th, CPU particles and the GPU buffer bit
   for bit; and an attached effect that follows its owner during hold frames.

**Example for the documents** (Unity; the others in their own words):

```csharp
foreach (var effect in LiberaFxGameTags.Find(new[] { "Crowd" })) {
    effect.UpdateMode = LiberaFxUpdateMode.Manual;
    owed[effect] = owed.GetValueOrDefault(effect) + Time.deltaTime;
    if ((Time.frameCount + effect.GetHashCode()) % 8 != 0) continue;
    effect.AdvanceBy(owed[effect]);
    owed[effect] = 0;
}
```

### 2.6 Threads, timing, errors

- **Thread.** The engine's main thread. From any other, the call does nothing and returns `Busy`, in all three engines,
  with a message naming the call: no assertion, no exception. Jobs hand their values to the main thread.
- **Where in the frame.** "Now" calls wait for an advance in flight (Unreal) and then run. A property set before the
  effects advance (1.2) is seen this frame, after it next frame. The safe place is the ordinary update: an actor tick
  in `TG_PrePhysics`, `Update`, `_process`. In Unreal a call from `TG_PostUpdateWork` or later waits for the advance (#394).
- **Events** come on the main thread. Output Signals and changed Output Properties arrive **with the next completed
  advance** in all engines, whatever caused them: `SendSignal`, `Finish`, an End request, `DispatchSignal`, and the start step of `Play` and `Restart`. No exception. An effect that is over before that, by such a call, is Ending until that advance has delivered its last Signals, and then Finished. One with nothing to do lasts one step (`root-as-spawnable.md`): it is Playing after `Play`, and that advance ends it. A handler is then never called from inside the game's own call, which removes
  a class of re-entrancy. Cost: an answer is up to a frame later.
- **Calls from inside a handler** are allowed: Stop, Play, Restart, destroying the object, properties and Signals.
  An `action.*` script handler still refuses Signals (`Busy`), as today.
- **Before loading has finished.** Play returns `Ok` and the state becomes Loading; it plays when everything has
  arrived. Properties, tags, time scale and flags are kept; a Signal is `NotReady`; Stop cancels. All three engines
  behave alike. A soft library that the package declares and nobody has bound yet is Loading too, because the game may
  still bind it; the effect starts once it is bound. So that nobody waits without knowing why, `LastError` names the
  library at once and one warning goes to the log. An effect that reads a skeletal mesh is Loading until
  its first advance, because the poses arrive with the frame. What can never load is Failed at once: a missing or broken
  package, or a bound library that lacks what the effect needs. A bound library whose asset cannot be loaded does not stop
  the effect (#581): it plays, that library's Point Set is empty, and one warning names it.
- **Outside the scene** (#647): the object is switched off, the component is not registered, or the node is not in the tree. Play and Restart
  return `NotReady` and change nothing, because no frame would come. Call Play again once it is back.
- **A stopped or finished effect.** Finish and Pause do nothing, Stop only makes a finished one Idle (§2.3), and all return `Ok`: safe to repeat.
  Signals return `NotReady`. Properties are kept for the next Play.
- **A destroyed object.** The engine's own rule: a null or invalid object in Unreal, Unity's destroyed object, a freed
  instance in Godot. Destroying stops at once and releases GPU work (#274), and raises no Finished. In the C ABI a
  released handle returns an invalid-handle result.
- **A new parent.** The effect goes on and the owner's jump is reported (kind -1), in all three engines. A Godot node leaves the
  tree for that, so there the effect lives on until the end of the frame: back in the tree by then, it never stopped;
  still outside, it stops and releases its GPU work.
- **Errors.** Three kinds:

| Kind | Examples | What happens |
| --- | --- | --- |
| The caller's mistake | unknown port, wrong width, NaN, wrong thread | the result says so, one warning in the log for each mistake (play, call, name and result), **the effect goes on** |
| A limit | event queue full, too many valued Signals, pool full | the result, and a counter in the statistics; the effect goes on |
| The effect cannot go on | bad package, instruction budget, out of memory | state Failed, Error event with a message, then Finished with Failed |

The warning names the object, its effect and the call. For an unknown name it lists the names the effect does have, and
proposes the nearest one. Core writes it (`gameCallProblem`), so the three engines say the same words. The caller's mistakes
raise no Error event and leave `LastError` alone (#647).

### 2.7 For designers, without code

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| Set up | Details: package, autoplay, when finished, tags, time, priority | Inspector, same groups | Inspector, same groups |
| **Initial values** | a list made from the package's Input Properties, with the right editor for each type and a reset arrow | same | same, as `properties/<name>` |
| Try it | Play, Restart, Finish, Stop and one button per Input Signal in the Details panel | same in the Inspector | same in the Inspector |
| Connect | Blueprint nodes; names are picked from the assigned package | UnityEvents for Finished and for Signals; `Play()`, `Finish()`, `SendSignal(string)` callable from a UnityEvent or Animation Event | `finished` and `signal_received` in the Node dock; methods in a Call Method track |
| Cutscene | Sequencer event track and property track | Timeline signal track | AnimationPlayer |

- Initial values make "this torch is green" possible without a new package or a line of code. Built with #424: the order is the game's value, the
  component's, the package's Initial value. World Position and Matrix are not in the list; they are places in the world.
- Cutscene tools play, finish, send Signals and key properties through the engines' generic tracks [assumed: not tried].
  Clips of our own for montages and cutscenes: [clips.md](clips.md).
- An MCP tool may list a package's ports for the game programmer; it adds no runtime path.

## 3. Names, before and after

**This table is the only source of the public names.** Stage A2 changes the three engines side by side, one worker each;
a name that turns out not to work in one engine is changed here first, for all three. There are no aliases, no old name stays
callable, and nothing saved under an old name is read (§3.7). Rows marked **A3** only reserve the name: A2 does not
build them, and nobody uses the name for something else. "–" = does not exist; "=" = keeps its name.

### 3.1 What a user places, and the state

| Meaning | Unreal: before → after | Unity: before → after | Godot: before → after |
| --- | --- | --- | --- |
| The effect | `ULiberaEffectComponent` = (has the whole API) | `LiberaFxSpawnableComponent` → `LiberaFxEffect` | `LiberaEffectPlayer` and the script `LiberaFxEffect` → one native node `LiberaFxEffect` (a Node3D) |
| What plays inside | `ULiberaSpawnableComponent` → C++ only, not in Blueprint | – | – |
| The imported asset | `ULiberaSpawnableAsset` = | `LiberaFxSpawnableAsset` → `LiberaFxEffectAsset` | `LiberaFxPackage` = |
| Which effect | `Package`, `SetPackage` = | field `effect` → `Package` (field `package`) | `package` = (now on the node) |
| Plays by itself | `bAutoPlay` = | `playOnEnable` = | `autoplay` = |
| State | `bIsPlaying`, `bRootFinished` → `GetState()`, `ELiberaEffectState` | `IsRootFinished`, `IsForceTerminated` → `State`, `LiberaFxEffectState` | – → `get_state()`, enum `State` |
| Is playing | `bIsPlaying` → `IsPlaying()` | – → `IsPlaying` | `is_playing()` = |
| Is paused | – → `IsPaused()` | `IsPaused` = | `is_paused()` → `paused` |
| Effect time, seconds | `TimeSeconds` → `GetEffectTime()` | `ElapsedTime` → `EffectTime` | `get_effect_time()` = |
| Real time, last evaluation | `RealTimeSeconds`, `LastEvaluatedTimeSeconds` → gone | `RealElapsedTime` → gone | – |
| Why it failed | `LastError` = | `LastError` = | `get_gpu_error()` =, `get_last_error()` **A3** |
| Statistics | `GetEffectStatistics` → `GetStatistics` | `GetEffectStatistics()` → `Statistics` | `get_effect_statistics()` → `get_statistics()` |

The state enum has the same six values in the same order everywhere, so a number means the same in a log or a save:
**Idle 0, Loading 1, Playing 2, Ending 3, Finished 4, Failed 5** (Godot: `STATE_IDLE` … `STATE_FAILED`). Paused is not a state: a
paused effect is Playing or Ending, and *is playing* is true for both, paused or not. After Stop it is Idle. The reasons of the
Finished event (A3) are **Ended 0, Stopped 1, Failed 2** (Godot: `REASON_ENDED` …).

### 3.2 Play, pause, finish, stop

Each returns the engine's result type; doing what is already done returns Ok.

| Meaning | Unreal: before → after | Unity: before → after | Godot: before → after |
| --- | --- | --- | --- |
| Play: from 0; goes on when paused; nothing when playing | `Play(bRestart = true)` → `Play()` | `Play(restart = true)` → `Play()` | `play(bytes, duration)` → `play()` |
| Restart: stop, then play | `Play(true)` → `Restart()` | `Play(true)` → `Restart()` | `play…` → `restart()` |
| Pause, go on | `Pause()`, `Play(false)` → `SetPaused(bool)` | `Pause()`, `Resume()` = ; `Play(false)` → `Resume()` | `pause()`, `resume()` → property `paused` |
| Finish | `Finish(Seconds = -1)` = | `Finish(seconds = -1)` = | `finish(seconds = -1)` = |
| Stop at once | `Stop()`, `ForceTerminate()` → `Stop()` | the same two → `Stop()` | `stop()`, `force_terminate()` → `stop()` |
| Stop with a Signal | – → `Stop(SignalName)` | – → `Stop(signal)` | – → `stop(signal)` |
| Stop after a time | – | – | `duration`, `duration_seconds` → gone: Life Time in the effect, or `finish(seconds)` |
| Play bytes made in code | – | `ConfigureForSession` = | a `LiberaFxPackage` with the bytes, then `play()`; `play_package` → `_play_package(bytes)` (previews and tests) |
| Evaluate at a time | `EvaluateAtTime`, `OnEvaluationCompleted` → gone | `AdvancePreview`, `RefreshPreview` = (editor) | `advance`, `advance_together` → `_advance`, `_advance_together` (previews and tests) |
| Warm the pool | `PrewarmEffect` → `Prewarm` | `PrewarmEffect` → `Prewarm` | `prewarm_package(bytes, …)` → `prewarm()` |
| Start late, prepare one instance, advance by hand | `Play(StartTime)`, `Prepare`, `UpdateMode`, `AdvanceBy` **A3/A4** | the same **A3/A4** | `play(start_time)`, `prepare`, `update_mode`, `advance_by` **A3/A4** |

### 3.3 Signals and properties

| Meaning | Unreal: before → after | Unity: before → after | Godot: before → after |
| --- | --- | --- | --- |
| Signal | `FireGameSignal` → `SendSignal` | `FireGameSignal(name)` → `SendSignal(name)` | `fire_game_signal` → `send_signal(name)` |
| … with numbers | `FireGameSignalWithValues` → `SendSignalValues` | `FireGameSignal(name, double[])` → `SendSignal(name, double[])` | `fire_game_signal_value` → `send_signal(name, value)` |
| … with a float, a colour | `FireGameSignalWithFloat`, `…WithColor` → `SendSignalFloat`, `SendSignalColor` | overloads `float`, `Color` of `SendSignal` | `send_signal(name, value)` |
| … at a place in the world | `FireGameSignalAtLocation` → `SendSignalLocation` | `FireGameSignalAt` → `SendSignal(name, Vector3 worldPosition)` | `fire_game_signal_at` → `send_signal(name, value)` |
| … with a transform | `FireGameSignalWithTransform` → `SendSignalTransform` | – → `SendSignal(name, Matrix4x4)` | `send_signal(name, value)` |
| … of a given spatial kind | `FireGameSpatialSignal` → `SendSignalSpatial` | `FireGameSpatialSignal` → `SendSignalSpatial` | `fire_game_spatial_signal` → `send_signal_spatial` |
| Set a property, numbers | `SetGameProperty` → `SetPropertyValues` | `SetGameProperty(name, double[])` → `SetProperty(name, double[])` | `set_game_property` → `set_property(name, value)` |
| … a bool, a float, a colour | `SetGameBoolProperty` → `SetPropertyBool`; – → `SetPropertyFloat`, `SetPropertyColor` | `SetGameProperty(name, bool)` → overloads `bool`, `float`, `Color` of `SetProperty` | `set_game_bool_property` → `set_property(name, value)` |
| … a place, a transform | `SetGameLocationProperty`, `SetGameTransformProperty` → `SetPropertyLocation`, `SetPropertyTransform` | – → overloads `Vector3 worldPosition`, `Matrix4x4` of `SetProperty` | `set_property(name, value)` |
| … of a given spatial kind | `SetGameSpatialProperty` → `SetPropertySpatial` | `SetGameSpatialProperty` → `SetPropertySpatial` | `set_game_spatial_property` → `set_property_spatial` |
| Read a property | `GetScalar`, `GetVector2`, `GetVector3`, `GetVector4`, `GetLinearColor` (by node id) → `GetPropertyFloat`, `…Bool`, `…Color`, `…Location`, `…Transform`, `…Values` (by name) | – → `TryGetProperty(name, out …)`, the types of `SetProperty` | – → `get_property(name)`, `null` when there is none |
| Back to the package's value | – → `ClearProperty` | – → `ClearProperty` | – → `clear_property` |
| List the ports | – → `GetGameIoPorts` | – → `GetGameIoPorts` | `get_game_io_ports` = |
| One child instance, `ForceTerminateChild` included | `GetInstanceTarget`, `SetInstanceProperty`, `GetInstanceProperty`, `FireInstanceSignal…` = | = | =, with `get_instance_target`, `get_instance_property` new |

- A location, position or transform is in the engine's world coordinates and is converted once, when set and when read.
  Plain numbers are in effect space.
- Reading undoes setting, for every kind of port: axes and units only, never the effect's origin. A World Position is
  absolute at the game's side. In a Vector3 or Matrix property the game's value goes in without the origin, so it comes
  out without it. A place that the effect computed relative to its origin and gives out as a Vector3 or Matrix is read as
  numbers and converted with `ConvertEffectToWorld`, or the author makes it a World Position. Godot's `get_property`
  turns a Vector3 only for a World Position. Checked by the three game API tests with `Places.lfxp`.
- Godot's `value` follows the port's declared kind: World Position converts as a position, Matrix as a transform, every
  other kind passes unchanged. In Unity a `Vector3` is always a world position; other vectors go as `double[]`.
- Read and clear are `get_game_property` and `clear_game_property` of A1 (§7.2): Input and Output Properties, one name each.
- The names for one child instance stay as they are, "fire" and "force" included: they are for programmers and not in the
  designer's menu (§2.3).

### 3.4 Events

| Meaning | Unreal: before → after | Unity: before → after | Godot: before → after |
| --- | --- | --- | --- |
| A Signal from the effect | `OnGameIoEvent` → `OnSignal` | `GameIoEventReceived` → `SignalReceived` | `game_io_event` → `signal_received` |
| An Output Property changed | `OnGameIoEvent` → `OnPropertyChanged` | `GameIoEventReceived` → `PropertyChanged` | `game_io_event` → `property_changed` |
| Error | `OnRuntimeError(Result)` → `OnError(Result, Message)` | `RuntimeError(result)` → `Error(result, message)` | – → `failed(code, message)` **A3** |
| Finished, with its reason | – → `OnFinished` **A3** | – → `Finished` **A3** | – → `finished(reason)` **A3** |
| An instance was born or ended | `OnHostEvent` → C++ only | `HostEventReceived` = (advanced) | – |
| The event object of the first two | `FLiberaGameIoEvent` = | `GameIoEvent` → `LiberaFxGameIoEvent` | a Dictionary → `LiberaFxGameIoEvent` (RefCounted) |
| … its name | `PortName` → `Name` | `PortName` → `Name` | `name` = |
| … the effect's Output Properties with the Signal | – → `GetPropertyFloat`, `…Bool`, `…Color`, `…Location`, `…Transform`, `…Values` of `ULiberaGameIoEventLibrary`, which take the event **A3** | – → `e.TryGetProperty(name, out …)` **A3** | – → `event.get_property(name)` **A3** |
| Listen to one Signal by its name | – → `BindSignal(Name, Event)`, `UnbindSignal(Name, Event)` **A3** | – → `BindSignal(name, handler)`, `UnbindSignal(name, handler)` **A3** | – → `bind_signal(name, callable)`, `unbind_signal(name, callable)` **A3** |

- Today one event carries both Output Signals and changed Output Properties. Under a name that says Signal the second kind
  would be a trap, so it gets an event of its own.
- Both carry one object with name, kind, values, colour flag, container and instance, so nothing of today is lost and Signals of
  child instances arrive in the same event. The place where a Signal was sent (`global-game-io.md` §7) is added there and
  changes no signature. Godot's is an object from A2 on, not a Dictionary, because a Dictionary cannot have a getter.
- **A Signal together with properties** (wish of the user, 2026-12-22). The getters on the event are those of the effect (§3.3),
  with the same types and conversions. They give the Output Properties as they were at the end of the step that sent the
  Signal; for a Signal of an instance, that instance's. The effect's own getters give the last completed step, which can be a
  later one when a frame runs several steps. Core and the C ABI come with G2, the engines' side in A3. A2 builds the type so
  that the getters are only added: nothing is renamed again.
- **How long an event may be kept.** What is in the object (name, kind, values, container, instance, place) is a copy, and the game may keep
  it for ever. The getters read the effect only when asked, so nothing is copied for nobody, and they work **only until the
  handler returns**. After that they return `NotReady` (Unity `false`, Godot `null`), never the values of another step. Who
  needs a property later reads it in the handler and keeps the value.
- **One Signal by its name** comes with A3 (§9); no engine has a filter of its own (Unreal's and Unity's events and Godot's
  signals go to every listener, who compares the name). `BindSignal` calls the handler with the same event object, only for that
  name, root and child instances alike, and before the general event. A binding stays over Stop and Play until it is unbound. A name
  the package does not have is refused with the list of names it has (§2.6); without a package the binding waits for one.
- One change of timing belongs to A2, because A2 gives the call its new name: every Output Signal arrives with
  the next completed advance (§2.6), never inside the call that caused it (`SendSignal`, `Finish`, the End requests,
  `DispatchSignal`). The rest of the timing, and which results count as errors,
  is A3.
- **Until then they wait in Core's event queue**, not in a list of the engine: an event's Output Properties can be read only up to
  the first advance after the event was taken from the queue (G2), so an engine that takes it early could not answer the
  getters. The queue grows (#376), so a full one never stops a Signal half way through its graph. From 128 unread
  events on (`eventCapacity` of Core's host options; no engine has a setting for it, #647) an advance does nothing and asks the engine to
  read them first (`QueueRejected`); the engine reads them and advances again in the same frame, so none is lost. Three errors can still leave a Signal half
  run: its instruction budget is used up, a custom node returns an error, or memory runs out.
- **Without a package** Play returns `NotReady` and the state is Failed. With a broken one it returns the reader's result.
- **`GetGameIoPorts`**: Unreal gives name, kind and width at any time. Since #424 Unity and Godot do too, through
  `libera_package_read_game_io_port`, each port with its Initial value.

### 3.5 Time, quality, tags

| Meaning | Unreal: before → after | Unity: before → after | Godot: before → after |
| --- | --- | --- | --- |
| Time scale | `PlayRate`, `SetTimeScale` → `TimeScale`, `SetTimeScale` | `TimeScale` = (field `playRate` → `timeScale`) | `set_time_scale` → property `time_scale` |
| Time source | `bUseRealTime` = (now on the effect) | `UseUnscaledTime` = | `ignore_time_scale` = |
| Seed | `Seed`, `SetSeed`, `GetInstanceSeed` = (now on the effect) | `Seed`, `InstanceSeed` = | `seed`, `get_instance_seed()` = |
| Game tags | `GameTags` = (now on the effect) | `GameTags` = | `game_tags` = |
| By game tag | `FindEffectsByGameTags` returns `ULiberaEffectComponent`; the others = | `LiberaFxGameTags.Find` returns `LiberaFxEffect`; the others = | `LiberaGameTags.find` returns `LiberaFxEffect` nodes; the others = |
| Quality of one effect | – → `QualityTierOverride` **A3** | – → `QualityTierOverride` **A3** | `quality_tier` → `quality_tier_override` |
| Interpolation | `SetRenderInterpolation` (C++) → `bRenderInterpolation` **A3** | `RenderInterpolation` = | `set_render_interpolation` → property `render_interpolation` |
| Rate of GPU particles whose package gives none (every export gives one, so it did nothing; foundation 2, F2) | `GpuSpawnPerSecond` → gone | `LiberaFxUnityGpuProgramBinding.spawnRate` → gone with its class | `gpu_spawn_per_second` → gone |
| GPU Programs of a binding asset (2027-01-01): no entry was needed since #509 (2026-12-26), nothing read its size, and no GPU particle can read a texture that was given there. Give other textures or materials with **Render Assets** and **Materials** of the binding asset, or with **Resource Overrides** and **Material Overrides** of the imported effect | – | `LiberaFxUnityGpuProgramBinding`, `LiberaFxUnityBindingAsset.GpuPrograms` → gone; an asset saved with them loads | – |
| The GPU particles of a playing effect (2027-01-01): objects of the plugin, no components in the scene any more | – | `LiberaGpuParticleRuntime` → not public; its `Capacity` → `LiberaFxEffect.Statistics.GpuCapacity`, its `InspectDrawVisibility` and `GetDrawVisibility` → those of `LiberaFxEffect`, which now count GPU cards too | – |
| A GPU particle program without its effect, as a file `.lfxgpu` (2027-01-01): gone, use the exported package (`.lfxp`) | `GpuEffect`, `SetGpuEffect`, `GpuEmitterSeed`, `ULiberaGpuEffectAsset` → gone | the fields of `LiberaGpuParticleRuntime`, its own play and `LiberaGpuProgram.Parse` → gone | it never had one |
| The same in Core and the tools | `readGpuProgram`, C: `libera_gpu_payload_read_program` → gone; read the scopes of a package with `libera_gpu_payload_read` | as in Unreal | MCP: `lfxgpuPath` of `gpu_export_bundle` → gone |
| Memory of one effect on the GPU (foundation 2, F2): its particles and its fluids share 512 MiB. Until now only the fluids counted. An effect that needs more is refused, and the message says why | – (fluids are checked as before) | both together | both together |
| What counts toward these 512 MiB (2027-01-01): also the solver of Constraints (80 bytes a GPU particle), its collision shapes, and the values that a GPU ribbon hands to its material, which nobody counted before. An effect near the limit can be refused now, in the game and at the export; lower a Capacity | the same | the same | the same |
| Procedural resources (models, programs of materials and textures; 2027-01-01) are in the same 512 MiB. What several instances of an effect show counts once. The limits of their own are gone | the same sum, now also when a resource itself does not fit | 128 MiB of their own → gone | 256 MiB of their own → gone |
| The registers and output rows of each renderer's Render Graph are in the same 512 MiB (#647, 2027-01-01). An effect near the limit can be refused now, in the game and at the export | nobody counted them → in the sum | 512 MiB of their own → in the sum | 512 MiB and 1 GiB of their own → in the sum |
| A fluid that `fluidMemoryMiB` leaves out counts in the statistics (`fluidDrops`), and Core words the warning: which fluid, what it needs, the cap. Once for each playback (#647, 2027-01-01) | always 0 → counted | always 0 → counted | counted as before |
| Event Capacity and Instruction Budget of one effect (2027-01-01, #647): gone. Every effect has Core's numbers, and no number of events in a frame stops an effect | `EventCapacity`, `PackageInstructionBudget` → gone; an asset or a level saved with them loads | `eventCapacity`, `instructionBudget` → gone; a scene saved with them loads | it never had them |
| Hide, freeze, budget priority of one effect; when finished | **A3**, names of §2.3 | **A3** | **A3** |

Everything else a component has (cameras, coordinates, origin, discontinuity, splines and points, bindings, performance)
keeps its name; in Unreal the effect component gets what only the inner one had. The limits of a Spawnable Group belong to
#376: A2 does not touch those lines. In Godot the getter behind the event's `instance_id` is `get_instance_id_text`, because every Godot object already has a
`get_instance_id`.

### 3.6 Off the public surface

They take node ids, or only a tool needs them. The editor's live connection and the tests keep a way in.

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| `NotifyEndRequest`, `NotifyChildEndRequest`, `DispatchSignal` / `DispatchNodeSignal`, `SetNodeParameters`, `ApplyParameterDelta`, reading by node id | C++ only | `internal` | bound with a leading `_`, not documented |

### 3.7 What was saved before is not carried over

Settled (user, 2026-12-22): projects made with the public preview are not carried over. No core redirect, no `FormerlySerializedAs`,
no fallback for an old property name, and no test for one. The release notes say that effects placed with the preview have
to be placed again, and list the renames. Our own samples, scenes, prefabs and test projects are changed in the same commit as
the name.

Engine tests of A2: the rows of the scenario in §4 that A2 covers, as `Libera.Runtime.GameApi`, `LiberaGameApiVerification` and
`game_api_smoke`.

### 3.8 C ABI (done in A1)

| Before | After |
| --- | --- |
| `LiberaEffectFrame.reserved` | `flags` |
| `libera_effect_world_advance(world, frames, count)` | gains the world delta |
| `LiberaInstanceOptions`, `..._game_state` | more fields; three more bits |

Other C ABI functions keep their names: they say what the native layer does, and a custom engine wraps them anyway.

### 3.9 The View Place: effects in UI and in 2D games (approved 2026-12-23)

New names, so there is no "before". What they do and all their parameters: [ui-effects.md](ui-effects.md) §2.2. Built in Godot;
in Unity and Unreal the names are taken, and nobody uses them for something else.

| Meaning | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| The place | `ULiberaViewPlace` | `LiberaFxViewPlace` | `LiberaFxViewPlace` |
| Add one | `AddViewPlace` | `AddViewPlace` | `add_view_place` |
| Put an effect in | `AddEffect` | `AddEffect` | `add_effect` |
| A point of it in the world | `PlaceToWorld` | `PlaceToWorld` | `place_to_world` |
| Its settings | `View`, `PixelsPerMetre`, `HeightInMetres`, `Margin` | the same | `view`, `pixels_per_metre`, `height_in_metres`, `margin`, `follow_canvas` |

## 4. Stages

Order: one rule in Core (R), then the API (A), then the clips (C). The global scope (G) runs beside them. Each stage lands
on its own, with its tests green in Core and the engines it touches, and its pages in both languages.

| | Stage | Files | Needs | Format / ABI |
| --- | --- | --- | --- | --- |
| **R0–R1** (built) | Behaviour locked by a fixture; one scope record (`root-as-spawnable.md` §6) | `Core/Source/Host`, `Core/tests/Host` | – | – |
| **R2** (built) | One advance path, measured | the same | R1 | – |
| **G1** (built) | The project's list, card scope, register, folding, package block, `globals` command and generated files | `Editor/Models/Graph/GameIoSchema.cs`, `Editor/Services/Settings`, the Game I/O card, `Converter/Cpu`, `Converter/Cli` | – | **format** (flag 1024) |
| **G2** (built, `global-game-io.md` §4 and §7) | The Core store and its C ABI; the package reader; Position in every Output Signal | new `LbGlobalGameIo.cpp` and Unreal wrapper, `LbEffectWorld.cpp`, `LbNamedIo*.cpp`, `LbSpawnablePackage.cpp`, `GameIo.h` | R1, G1's format | **format, ABI** |
| **A1** (built, §7) | Core and C ABI: longer options, state bits, get and clear a property, values before the first step, time that does not depend on the split, all-steps and hold frames, `advance_by`, world delta | `Core/Source/Host`, `Playback.h`, `GameIo.h` | R1 | **ABI** |
| **A2** (built) | One object per engine, states (Loading for a library not bound yet included), play / finish / stop, names (§3), Output Signals with the next completed advance | each engine's `Components` or `Player`, its tests and samples | A1 | public names |
| **A3** (in part, see the status) | Values before Play, initial values in the editors, Finished and Error events, when finished, spawn helpers, one-effect hide / freeze / quality / priority | the same | A2 | – |
| **G3** (built) | The engines' side of the global scope, pickers | new files per engine | G2, A2 | – |
| **C1** (built) | Unreal Notify and Notify State | `clips.md` §7 | A3 (Unreal) | – |
| **C2–C4** (built) | Unity Timeline; Sequencer; Godot | `clips.md` §7 | A3 of that engine | – |
| **A4** | Manual mode: the measurement of 2.5 and the crowd example | engines, documents | A3 | – |
| **R4** (built) | One automatic end; Game I/O, Current Camera and On Destroy inside groups | Converter, Editor, Core | R2, G2 | package fields |
| **S** | Page "Control an effect from the game", custom-engine page, the sample scene (#287) | `docs/site`, plugin samples | A3, G3, C1 | – |

**In parallel**

1. *First wave:* R0–R1 (one worker) and G1 (one worker): no shared file. #374 (missing sockets keep their place) is
   independent of all of this and can go at any time.
2. *Second wave:* A1 and G2 both follow R1. They share `GameIo.h`, `LbEffectWorld.cpp` and the interop files, so one
   worker does A1 and hands over to G2, or G2 keeps to its new files until A1 is in. R2 changes the same Core functions as
   A1: it goes before A1, or after G2, never beside them.
3. *Third wave:* A2 and A3, one worker per engine, three side by side. Each renames across its engine's tests and samples,
   so nothing else may touch that engine then.
4. *Fourth wave:* G3 and C1–C4, one worker per engine.

If time runs short, the cut is after A3 and C1: R2, A4 and C2–C4 change no format and can follow the RC. R4 adds package
fields when it lifts the limits inside groups. After the RC that is a format addition behind a header flag, so decide
before the RC whether R4 waits. **G1, G2, A1 and A2 cannot wait**: they settle the format, the C ABI and the public names.

**Tests.** One scenario, written once as a table (call, frame, expected state, time, events) and run in every engine:
play, play again, pause, resume, restart, finish with particles alive, stop, stop with a Signal, play from the
Finished handler, destroy from the Finished handler, set before Play with a burst at time 0, unknown names, wrong
thread, loading then stop. The same table runs natively against the C ABI where the operation exists there. Engine
names: `Libera.Runtime.GameApi`, `game_api_smoke`, `LiberaGameApiVerification`. The tests of R, G and C are in their notes.

**Domain check** (`liberafx-new-feature`): no new graph node and no new domain. Core gains time and state meaning that
each engine would otherwise repeat; engines keep objects, threads and spelling.

## 5. Questions for the user

None is open.

### Answered

**Answered by the user on 2026-12-22**, A to F:

- **A.** **How far "global" reaches: one running game.** Values live while the game runs, until the game clears them. They
  survive a level change; previews and each Play In Editor client have their own.
- **B.** **Position in Output Signals: the optional pin** (`global-game-io.md` §7). Unconnected, the event carries the place
  of the effect or instance. Signals with and without a value stay one node with an optional
  value, and `SendSignal` of §2.3 sends both.
- **C.** **No door for Material Parameter Collections or global shader values**, and none planned later. A project that uses
  them reads them in an Engine Material (`global-game-io.md` §6).
- **D.** **An effect inside an Effect node ends as it does alone** (`root-as-spawnable.md` §4): the root's rule for both, as
  stage R4, after the bit-equal stages.
- **E.** **`Jumped` is a reason of its own for clips.** What happens at the end is the game's to write: the clip only hands
  the reason over as an argument of the overridable function, and has no settings for it (`clips.md` §2).
- **F.** **A global Signal does not reach an effect that is paused or frozen.** States belong in properties.

**Answered by the user on 2026-12-19:** 1 (a) `Finish`, 3 (a) no seek, 4 (a) kept until cleared. 2 (a) wait for the longest lifetime; particles that live forever need the time below or Stop. **Added the same day:** `Finish` takes an optional time in seconds from the caller, and CPU and GPU particles can read that Finish was called, for how long, and the progress over that time.

1. **The name of the soft end** (stop emitting, let the rest finish).
   (a) `Finish`; (b) `StopEmitting`; (c) keep `RequestNaturalEnd`.
   Recommended: **(a)**. It is short, reads well beside Stop, and ends in the state "Finished". (b) is more literal but
   too narrow: Finish also tells the Spawnable instances that their owner ends.
2. **Finish with GPU particles at the root.** Today they vanish at once.
   (a) Wait for the longest lifetime the effect can give them, then end; when the lifetime has no known upper bound,
   the converter says so and the effect ends at once as today; (b) leave it and document it.
   Recommended: **(a)**. Finish then means the same for CPU and GPU. It could also lift today's refusal to play such an
   effect with **End automatically when idle**. Whether the converter can give that bound for common graphs is
   [assumed] and is the first thing to check.
3. **Seek**, mostly for scrubbing cutscenes.
   (a) No seek: forward only, plus "play as if started *t* seconds ago"; (b) seek by replaying from the start: exact only
   for effects that read no game input, and its cost grows with the time; (c) as (b), inside the engines' editors only.
   Recommended: **(a)** now, and (c) as its own issue with the cutscene tracks.
4. **Values set from code, after Restart or Stop and Play.**
   (a) Kept until cleared; (b) back to the Inspector's initial values each time.
   Recommended: **(a)**. A component the game painted blue stays blue when it plays again, and `ClearProperty` undoes it.

## 6. Finish (landed)

Core: `LbSpawnableHostFinish.cpp`. C ABI: `libera_spawnable_host_finish(host, seconds)` (a negative time means none),
`libera_spawnable_host_finish_state`. Tests: `liberafx_finish_tests`, `LiberaFx.Tests --finish`, `Libera.Runtime.Finish`,
`finish_smoke`, `LiberaFinishVerification`.

### 6.1 Finish and Stop

Neither is made from the other. They can look the same and mean different things: Finish leaves the end to the effect,
Stop removes it.

| | `Finish`, any time, 0 included | `Stop` |
| --- | --- | --- |
| Emission | stops | stops |
| What is alive | ends by itself, or is dropped when the time is over | dropped in the call |
| Owner Destroy of live Spawnable instances | fires | does not fire |
| On Destroy of the root | fires once, last | does not fire |
| Output Signals sent by those | reach the game | none; what was waiting is dropped |
| Afterwards | finished | stopped |

`Stop` during a running Finish is a Stop: no On Destroy. A Stop always ends the effect in the call, also while a group that
is over still has particles, with a full event queue, or after an error (`liberafx_stop_tests`).

### 6.2 When it ends

- Without a time: when nothing is left, meaning root CPU particles, Spawnable instances, Delays, routes, and the longest
  life of the root GPU particles after the last emission. GPU particles without a known longest lifetime are not waited
  for; the rest still is.
- With a time: then at the latest, earlier if nothing is left. GPU particles without a known longest lifetime live until
  the time. A further call can only shorten the wait.
- When the time is over with work left, the work that is due in that step still runs; then instances, particles, Delays
  and routes are dropped, then On Destroy fires. What On Destroy starts is dropped too.
- An instance that the time cuts off leaves as a Stop event: its group fires no Destroy with natural end, as with Force.
  It is not a Force, because a Force takes back the Signals the instance already sent, so an Output Signal wired to its
  Owner Destroy would be lost.
- Time is effect time: it stops in a pause and follows the time scale.
- **End automatically when idle** starts the same clock when the root begins to end by itself. It now plays with GPU
  particles at the root when their longest lifetime is known; without one the engines still refuse it.

### 6.3 The longest lifetime

`GpuLifetimeBound` (converter) reads the Spawn and Update stages of every GPU system at the root. The package carries
the largest bound, or that there is none.

- Bounded: a constant, a random range, Lerp, Clamp, Min/Max, a curve (its table's range), Scalability (the largest
  tier), Select (both branches), arithmetic on those, custom attributes made of those. Update may shorten or limit
  Lifetime. Age advanced by its own step k x dt gives lifetime / smallest k.
- Event children (`gpu-event-spawn.md`): §6.5. The package carries two bounds: for Finish the largest own bound, since
  no child is born after it; for an automatic end the last parent's bound + 0.1 s + the child's own.
- Not bounded: an input that comes from outside (game properties without limits, Fields, effect time), a division by a
  range that contains 0, Lifetime that grows every step, Age that is reset or held, no Update stage, fluids, and
  anything above 3,600 s, which is "forever" written as a number.

The editor shows a hint on the root, and MCP returns `rootGpuLifetime`, when there is no bound.

### 6.4 Finish State

One node, readable by every CPU and GPU particle in its stages, in Render Graphs and in Signal graphs: **Is Finishing**,
**Time Since Finish** (seconds, 0 before), **Progress** (0 to 1). The values are per effect and per frame, sent beside
the quality level, never stored per particle. Inside a Spawnable Group they are those of the whole effect.

- Progress runs over the given time. A later, shorter call shortens what it runs over: elapsed time + the new time.
- Without a time it runs over the larger of the GPU bound and the longest remaining life of the root CPU particles at
  the call. Spawnable instances are not counted.
- With neither known it stays 0. It is 1 when the given time is over.
- GPU Custom Topology cannot read it (the converter says so).

Shaders get (time + 1 while finishing, else 0; progress), so one float tells both whether and how long.

### 6.5 Children of events

After a Finish that the game called, nothing new is born at the root: no rate, no burst, no child of an event, whether
the CPU or the GPU counts it. A rocket in the air lives out its life and does not burst. Both stop in the same step: an
event of step n makes its children in step n + 1, so a Finish called after step n means that step n + 1 makes none.
The CPU has stopped emission by then. For the GPU, `EffectFinishState::requested` (2 in the first value of
`libera_spawnable_host_finish_state`) tells the engine not to set `kLbEventSpawnTakeEvents` for root systems any more.

This is for the call only. When the effect ends by itself its children are still born and waited for. A Finish during an
automatic end makes it a called one from there on. Spawnable instances are not ended by a Finish of the root: they hear
Owner Destroy and go on as authored, their event children included.

Finish is the simple end, closest to how effects without Signals are made. An effect that needs a proper ending gets it
through a Signal from the game: launch, a signal inside the effect, a movement loop, the game's Signal, the explosion,
the end (`docs/site/signals-and-lifecycle.md`).

### 6.6 When an effect ends by itself

Settled (user): an effect waits until its end, then ends. With **End automatically when idle** on, the root begins to
end at the first time at which all of these hold. Core decides it: `endScopeIfDone` in `LbSpawnableHostScope.cpp`.
An effect played by an Effect node follows the same rule and ends at the same step (#369 R4).

| Nothing is left | How it is known |
| --- | --- |
| that the root can emit | the package's keep-alive flag and the CPU systems' "emission can continue" byte |
| of the root's CPU particles and the events their readers have not seen | `CpuParticleWorld::holdsIdle`: the events of one advance are read in the next, so the effect stays for that one |
| waiting in the root | Delays, delayed routes, CPU signals, Fields that are still published. After a Delay came, one step more, so that the burst it starts is born (`ScopeRecord::signalDue`, #393) |
| to come from a running instance that emits without an end | its template's keep-alive flag |
| to come from a running instance whose Destroy or Signal is wired | `childrenKeep` |

Then Finish State starts, live instances hear Owner Destroy, and the effect waits for what §6.2 lists. From the moment it
begins to end it refuses the game's Signals.

**A burst after a Delay (#393).** What feeds a burst decides whether it may come again; the converter follows the wires
(`EmissionEnds`), through Graph Groups too. On Start and Emission Start fire once. Delay, Sequence, Signal Or, Signal And,
Quality Branch and Signal Capture only pass on, so what they pass from On Start is finite, whatever a wired time or count
says. All else may go on and keeps the effect: a Signal of the game, a Loop Clock (also with a limited count), a Signal of a
group or of particles, and a burst fed by On Start and one of these at once. It is the rule by which a group behind a Delay
always ended: its own burst was finite, and the waiting Signal held the effect.

**Where the author reads it (coordinator, 2026-12-23).** Waiting for the game is a design of its own, so **Graph problems**
does not name it. The inspector says beside the switch whether the effect ends by itself and lists what may go on, with a jump
(`IdleEndHints.GoesOn`). **Graph problems** has only an effect that nothing but a loop of its own keeps.

**Event children.** An Emission that only adds and multiplies bursts of Emission Start, a rate of 0, constants and
Point Set Count (Events so far) is over with its events (`EmissionEnds`), so it no longer sets the
keep-alive flag. The CPU sees the last event and the child's own life. On the GPU the bound of §6.2 covers them: parent +
0.1 s + child. Everything else as before: a rate, a wired value or a count of Points may go on. Two limits:

- GPU children without a known longest lifetime (a system that spawns itself, for example) still set the flag. The effect
  plays until it is stopped, as before, instead of being refused.
- The root and an Effect node with *End automatically when idle* know it. In an ordinary Spawnable Group such an Emission still
  counts as one that may go on, because the group does not wait for its GPU particles. (An Effect node cannot hold an Attribute graph, so it has no Event Points.)

**Instances that lead on.** A launch whose natural Destroy starts the flight is the beginning of the effect, not its rest.
The root therefore does not begin to end while an instance runs whose Destroy or output Signal is wired in its owner's
graph, at any depth. It takes Signals until then, and after the explosion of the example nothing leads on, so it ends.
A group with an **Owner Destroy** is not waited for: it hears it as soon as the root is idle, as before, and
`--fireworks-lifecycle` pins that. A launch that has a Life Time, an Owner Destroy and a wired Destroy therefore still
lets the effect end early. Settled (user, 2026-12-19): it stays so, because waiting for it too would mean that its Owner
Destroy is not heard any more when the effect ends by itself.

Root GPU particles are counted from when the root itself had nothing to emit (`idleSince`), so a long launch does not
lengthen the end. Considered and not done: waiting for every instance. That would move Finish State and Owner Destroy for
all effects that play one group.

**A ring of natural Destroys does not end.** When a group's **Destroy (natural)** spawns itself, or a sibling whose Destroy
spawns the first again, `Finish()` without a time does not stop it (measured: still spawning after 1000 s), because
Spawnable instances are not ended by Finish and what they start still counts. The automatic end does not end it either, as
the ring leads on. `Finish(seconds)` cuts it at its time, and Stop at once. Settled (user, 2026-12-19): it stays so.
Stopping natural Destroys from spawning would also cut a wanted launch and explosion after Finish.

`GpuRootLifetime.Of` reads the parents of event children from a lowered graph and from an edited one alike, so the inspector
and MCP say the same as the package.

The hints of an open graph ask `GpuRootLifetime.InEditor`. A graph that is being edited may be unfinished, so it never throws:
a GPU program that cannot be worked out has no known lifetime. It keeps each program's answer until that program or the
project's node packs change, because **Graph problems** asks on every edit.

Tests: `automaticEndWaitsForWhatComesNext` in `liberafx_finish_tests`; `EventChildrenEnd` and `Launched` in `--finish`; the
packages `finish-gpu-rockets-auto` and `finish-launch` in `Libera.Runtime.Finish`, `finish_smoke` and `LiberaFinishVerification`.

## 7. Stage A1: Core and C ABI (landed)

Tests: `liberafx_interop_game_api_tests` (all of this section through the C ABI), `liberafx_effect_world_tests`,
`liberafx_game_tag_tests`. Headers: `GameIo.h`, `Playback.h`.

### 7.1 Options and states

- `LiberaInstanceOptions` is 48 bytes: `flags` says which of `seed`, `timeScale` and `budgetPriority` are set, and holds
  start hidden and start frozen. `size` is either the first size (24, everything after the tags keeps its default) or at
  least 48. A field without its flag is not read. An unknown flag, a non-zero `reserved` or a time scale that
  `set_time_scale` refuses is `InvalidArgument`, and the instance goes back to the pool.
- `game_state` has three more bits, of which at most one is set: stopped, ending, finished. None of them: it plays, or has
  not started.
- Stop with a Signal and Finish on a stopped or finished effect do nothing and return `Ok`; so does Stop, except that a
  finished effect becomes Idle (§2.3).

### 7.2 Properties

- `get_game_property` answers for both kinds of port. An **Input Property** gives the value that holds now, the game's or
  the package's, also before the start step. An **Output Property** gives that of the last completed step, and is
  `NotReady` before the start. A name belongs to one port of a package, so the two cannot meet under one name.
- `clear_game_property` puts the package's value back: from the next step the effect is as if the game had never set it.
- Both kinds of input may be set before the start step, and a burst at time 0 sees them. A World Position is kept in the
  world, so it does not matter whether the origin is set before it or after it. A Signal there is `NotReady`.

### 7.3 Time that does not depend on the split

Core keeps the real ticks since the last change of the time scale. Effect time is `round(total × scale)`, and an advance
moves the effect by the difference to what it already had. At scale 1 and 0 there is nothing to round and no total is
kept. Tested on the `fixed-step` fixture for 2 s in frames of 1/30, 1/60, 1/144 s and mixed, and by hand in bulk, at six
combinations of scale: the particles are equal byte for byte, and so are the time of every step and the effect time.
Without a fixed step the clock is equal and the particles are not (the negative control).

### 7.4 Frames given by hand

| | `LIBERA_FRAME_ALL_STEPS` | `LIBERA_FRAME_HOLD` | `advance_by` |
| --- | --- | --- | --- |
| Time | `delta` seconds on from the effect's own clock, every step, nothing dropped | none; `time` and `delta` are not read | as all steps, without a world |
| World Fields | published | published | – |
| Before the start step, or stopped | `NotReady` | `NotReady` | `NotReady` |

- More than 10 s in one call, as given or after the time scale, is `InvalidArgument` for that effect alone; it stays
  exactly as it was, and the others advance. "As if started 25 s ago" is three calls.
- Both flags at once, an unknown flag, or a time that is negative or not finite refuses the whole call, and nobody
  advances.
- `libera_effect_world_advance` takes the world's own delta. Only that ages lingering Fields. The engines pass the largest
  delta of their frames, which is what the world took by itself before.

**Cost** (instructions per effect in a shared world, against the commit before A1): 29 to 70 more for a frame, which is
1.7 % for an effect that has ended (1,950) and at most 0.2 % for one that plays. A hold frame is about 500, against 20,000 to
48,000 for a step of the fixtures measured. The measurement with 1,000 effects in an engine is stage A4.

## 8. A Signal with the effect's Output Properties

A game that receives a Signal reads the Output Properties **from the event**:

```c
libera_spawnable_host_game_io_event_property(host, &event, "Strength", values, &width)
libera_global_io_signal_property(globals, &signal, "Strength", values, &width)      /* a global Output Signal */
```

`get_game_property` cannot answer this: Signals are handed over after the advance, so with several steps in one advance,
or an instance that is over by then, the value it reads no longer belongs to the Signal.

- **Which values.** Those at the end of the step in which the Signal was sent. A Signal that the game fires between two
  advances is a step of its own: what it sends has the values at the end of that call. A global Signal belongs to the first
  step of the advance that delivers it, so its effects have the globals set with it. Where a step is cut (a scheduled
  spawn, the end of an instance), each part counts as a step.
- **Whose values.** An Instance Output Signal has the Instance Output Properties of its instance. An Output Signal has the
  effect's Output Properties; when it came out of a Spawnable Group, those that the group gives are of the instance that
  sent it, not of the youngest (`root-as-spawnable.md` §8.1). An instance that ends in the step has its last values. A
  Signal that waited in a Delay outside the group is the effect's own.
- **How long.** Until the first advance after the game took the event. An event that still waits in the queue keeps its
  values, over any number of advances. Several events may be taken first and read later, also after a Stop in between.
- **Results.** `NODE_NOT_FOUND`: no such Output Property. `NOT_READY`: the effect has advanced since. `QUEUE_REJECTED`: over
  the limit. `INVALID_ARGUMENT`: not an event of an Output Signal.
- **Limit.** An effect keeps 65,536 numbers (512 KiB) of unread values, a global store 1,048,576 (8 MiB). A Signal beyond
  that arrives as always, only without properties; the statistics count it (`signalPropertyDrops`, `droppedProperties`).
- **Cost.** Nothing for a package without an Output Property or without an Output Signal. Otherwise one copy for each step
  and sender with a Signal; the Signals of one sender in one step share it. The buffer grows and is kept.

Values are in effect coordinates, World ones absolute, as `get_game_property` gives them. In Core: `SpawnableHost::eventProperty`,
`GlobalGameIo::signalProperty`, `LbSignalProperties.h`. The event structures only got the number of the copy (`properties`).

## 9. A3 and G3: the game hears a Signal (approved 2026-12-23)

Three things in every engine: hear one Signal, read the Output Properties that came with it, and the same for the whole game
(`global-game-io.md`). Core and the C ABI have all of it (§8, G2). Names marked **new** are not in §3 yet; they move there
with the stage that builds them.

### 9.1 A Signal, and a Signal with properties

It is one binding. A game that needs only the Signal ignores the event; one that needs the properties asks the event.

```cpp
// Unreal; in Blueprint the same two nodes: Bind Signal with a Custom Event, and Get Property Float (Event)
Effect->BindSignal(TEXT("Hit"), OnHit);                                   // OnHit(const FLiberaGameIoEvent& Event)
ULiberaGameIoEventLibrary::GetPropertyFloat(Event, TEXT("Strength"), Strength);
```
```csharp
effect.BindSignal("Hit", e => sound.Play());                              // Unity: only the Signal
effect.BindSignal("Hit", e => { if (e.TryGetProperty("Strength", out float strength)) Shake(strength); });
```
```gdscript
effect.bind_signal("Hit", func(event): shake(event.get_property("Strength")))   # Godot
```

| Case | What happens |
| --- | --- |
| Order | per event: the handlers bound to its name in the order of binding, then `OnSignal` / `SignalReceived` / `signal_received` |
| Whose Signals | those of the effect and of its instances (`InstanceId` is not 0 then) |
| The same handler twice for one name | bound once, `Ok` |
| Binding or unbinding inside a handler | counts from the next event |
| A name the package does not have | `NodeNotFound`, and one log line with the names it has; nothing is bound |
| No package yet, or another package later | the binding stays; one warning if the package that comes lacks the name |
| Stop, Restart or destroying the effect in a handler | allowed; the Signals of this effect that still waited are dropped, those of other effects are not (§10 point 2) |
| Getters after Stop in the same handler | still answer; after Restart they return `NotReady` (`false`, `null`) |
| Getters after the handler returned (a Blueprint Delay, a coroutine, `await`) | `NotReady`, never the values of another step |
| Getters on a changed Output Property's event | `NotReady`: only a Signal brings properties |
| No such property; another type | `NodeNotFound`; `InvalidValueType` (`false`; `null` in Godot when there is none) |

When an advance returns `QueueRejected`, the engine hands the events it read to the handlers **before** it advances again.
Otherwise the values of these events are gone in Core by the time a handler asks.

How the engine knows that the handler still runs: the event carries its effect (weak) and a number that the effect raises
after each event. Nothing is copied from Core until a getter asks.

### 9.2 The whole game

The approved words of §3.3 are used here too, so `FireSignal` of `global-game-io.md` §4 becomes `SendSignal`. An id replaces
the name; it comes from the generated file or from a picker.

| Meaning | Unreal: `ULiberaGlobals` (game instance subsystem) | Unity: `LiberaFxGlobals` (static) | Godot: `LiberaFxGlobals` (singleton) |
| --- | --- | --- | --- |
| Set | `SetPropertyFloat`, `…Bool`, `…Color`, `…Location`, `…Transform`, `…Spatial`, `…Values(Id, …)` | `SetProperty(id, …)`, the overloads of §3.3; `SetPropertySpatial` | `set_property(id, value)` |
| Read, back to the initial value | `GetProperty…(Id, …)`, `ClearProperty(Id)` | `TryGetProperty(id, out …)`, `ClearProperty(id)` | `get_property(id)`, `clear_property(id)` |
| Send | `SendSignal(Id)`, `SendSignalFloat`, `…Color`, `…Location`, `…Transform`, `…Spatial`, `…Values` | `SendSignal(id)`, `SendSignal(id, …)` | `send_signal(id, value)` |
| Hear all | `OnSignal` | `SignalReceived` | `signal_received` |
| Hear one | `BindSignal(Id, Event)`, `UnbindSignal(Id, Event)` | `BindSignal(id, handler)`, `UnbindSignal(id, handler)` | `bind_signal(id, callable)`, `unbind_signal(id, callable)` |
| Id | `FLiberaGlobalId` | `LiberaFxGlobalId` | `StringName` |
| Generated | `SetWindDirection(World, Value)`, `SendLightning(World)` (was `FireLightning`) | `SetWindDirection(value)`, `SendLightning()` | `set_wind_direction(value)`, `send_lightning()` |

- **One event type.** A global Signal arrives as the same `FLiberaGameIoEvent` / `LiberaFxGameIoEvent` with the same getters,
  plus two members: `Effect`, the component or node that sent it (empty when it is gone), and `GlobalId`, empty
  for a Signal of 9.1. One handler can serve both, and there is one thing to learn.
- **When.** Once per advance of the shared world, on the main thread, after every effect of that advance has handed over its own
  events. A global Signal is not also in the `OnSignal` of its effect.
- **An effect that a handler destroyed before:** `Effect` is empty, and the properties can still be read.
- **Threads.** Set, clear, send and read work from any thread, because Core's store does; the `Busy` rule of §2.6 stays for
  the effect objects. Blueprint calls come from the game thread anyway.
- **Life.** As decided (A, §5): one store per running game, kept over a level change; each Play In Editor client has
  its own. A preview has none and shows the initial values.

### 9.3 Building it

| Step | What | Needs |
| --- | --- | --- |
| 1 (built) | Event getters and `BindSignal` on the effect; one worker per engine | A2 and G2 in the batch |
| 2 (built) | The global object, the list's file in the packed game, delivery, generated files | step 1 (event type, getters) |
| 3 (built) | Pickers for global ids | step 2 |

Step 3, the same in each engine: a drop-down with *None* and the globals in the order of the list, as `Wind (Input Property,
Vector3)`. It writes the id and nothing else, and only when somebody chooses. An id that is not in the list is shown as `Not in the
list: <id>`, without a list as `No list: <id>`; then the menu says where to set the list. A picker on the screen follows the file.
Unreal has a property customization and a Blueprint pin, Unity a property drawer, Godot an inspector plugin.

**Decided** (1 and 2 project coordination, 3 the user, 2026-12-23):

1. How does a field ask for one kind? With a mark on the field (Unreal `LiberaGlobalKind`, Unity `[LiberaFxGlobal]`,
   Godot the hint `libera_global:input_signal`); without it all kinds are offered. A type for each kind would be stricter, but would
   triple the types of the API. A Blueprint variable cannot have the mark; the pins of the functions have it.
2. Should the menu have a search field or folders? Not before a project has more globals than fit on a screen.
3. Pickers for the names of an effect's own ports? Later, as a step of its own: a field with a name does not know which
   effect it belongs to; the effect's own details can offer them first.

No change of format. Step 1 added one call to the C ABI, `libera_spawnable_host_copy_output_signal_names`: only Core knows the
Signals that instances send, and `BindSignal` refuses a wrong name with the names there are.

An engine that lets a host go while its event is with handlers keeps it until the last one has returned; that is why getters
answer after Stop. A handler that starts the effect again ends that.

Tests, the same table in each engine: every row of 9.1; two steps in one frame with different
values; two instances; a global Signal of a destroyed effect; two effects in one frame; game and preview at once; a binding
that outlives Restart. An effect without a binding and a game without globals must cost nothing: no store is made before the
first use or the first effect with a global port.

**Decided** (user, 2026-12-23):

1. One event type for the Signals of an effect and the global ones. Two types would double the getters in Blueprint.
2. `SendSignal` and `SendLightning`, not `FireSignal` and `FireLightning`. The C ABI keeps `fire`. Old names go without shims.
3. Global calls work from any thread. The objects of an effect stay `Busy` outside the main thread.

## 10. The end of a play, told by the effect (A3, built 2026-12-25)

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| The event | `OnFinished(Reason)` | `Finished(reason)` | `finished(reason)` |
| Why it failed, before it | `OnError(Result, Message)` | `Error(result, message)` | `failed(code, message)` |
| What happens then | `WhenFinished`: Nothing, Hide, Destroy | `WhenFinished`: None, Disable, Destroy | `when_finished`: Nothing, Hide, Free |

Reasons, with the words of the State Signal and the same numbers everywhere: **Ended 0**, **Stopped 1**, **Failed 2**.

1. **Once per Play, as its last event.** Play opens it. Running out, Stop, an error or Restart (which stops first) closes it. Another
   package does not: what plays goes on, and Restart takes the new one. An endless effect never sends it by itself.
2. **Told at the end of the effects' frame**, after all Signals and after the State Signal's Gone; never inside a call of the game
   or an advance. So the object, its neighbours or its level may be destroyed in the handler. The state is that of the closed play,
   and its last values can be read when it ended by itself. Three cases (decided 2026-12-28; the engines follow with the playback object,
   [shared-plugin-code.md](shared-plugin-code.md) §2.4):
   - *The play ends in this frame's advance or in a handler:* its Signals, the error if there is one, Gone for every scope, finished.
     Ended by itself or by Finish, all its Signals come. Stop, Restart or destroying the effect in a handler drops the Signals of that
     effect that still waited, never those of another effect. Gone and finished are never dropped, except by point 4.
   - *It is stopped before its first frame:* nothing began, so the Signals of On Start never come; Gone and finished do.
   - *It ended before this frame's advance*, for example by a Restart of the game: its end is told first, before any Signal of the new play.
3. **What a handler of Gone or `finished` ends is told in the next frame.** An effect that fails at once and is played again by its handler costs one try a
   frame, not an endless loop.
4. **An object that goes says nothing**: destroyed, switched off (Unity) or out of the tree (Godot). The game did that itself; the
   State Signal says Owner Gone for those who must know.
5. **Only in a running game**, not in the previews of the editors: "Destroy" must not touch what is being edited.
6. **When finished acts after the event**, and not when the effect plays again by then, so Restart destroys nothing. It acts for each
   reason. What Hide has hidden, the next Play shows. Unreal's Destroy takes the component, and the actor when it is a
   `ALiberaEffectActor`; for any other actor the engine has its own switch, "Auto Destroy When Finished", which asks the component.
7. While the scene tree is paused in Godot, the effects have no frame: the event waits for it.
8. **A start that fails says so twice:** the call returns the error at once, in every engine, and the event comes with the
   frame, just before `finished`. A call that is refused while nothing starts, such as a Signal to an effect that is over, only returns the
   error. An effect that waits for a library has not failed: the
   call returns Ok.

Tests, the same rows in each engine: `Libera.Runtime.FinishedEvent`, `finished_event_smoke`, `LiberaGameApiVerification`.

## 11. Set Property at any time (A3, built 2026-12-25; the user's answer 4a of 2026-12-19)

1. **Two layers for each Input Property of an object.** The *start value* (#424) belongs to the designer and is saved with the object.
   The *game's value* comes from `SetProperty` and is never saved. The game's value goes first; `ClearProperty` drops it.
2. **At any time.** A playing effect reads it in its next step. Before Play and while Loading it is kept and given before the start
   step, so what is born at time 0 has it. In the last frames after `Finish` it goes to the play that ends and to the next one.
3. **It stays until `ClearProperty`**: over Restart, over Stop and Play, and after an effect that ran out. Before, it ended with the play.
   `ClearProperties` drops all of them, for a game that pools its own objects.
4. **A World Position and a Matrix too.** They are kept in the engine's coordinates and converted when a play begins.
5. **Wrong names and types** are refused at once when the package is known. Without a package the value is taken; at Play a warning
   names the property, its type and the type that was given.
6. **Another package** on the same object takes the values it has by name; each other one is told once.
7. A Signal before Play stays `NotReady`, and so does reading. The answer of a script action belongs to one play.

The layer is in the engines, as the object outlives its host. A native host that goes back to a pool keeps nothing of the game, so no
other object meets the values. The C ABI has no object that outlives a play: `libera_spawnable_host_set_game_property` before the first
advance is the same thing there.

Tests: `Libera.Runtime.GameValues`, `game_values_smoke`, `LiberaGameApiVerification` (GameValues); the fixture `BornWith.lfxp`.
