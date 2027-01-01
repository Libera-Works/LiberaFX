# The playback object (#574 step 9)

**Status: design, accepted 2026-12-28 with the answers of §4. Step 1 is built (Core and the C interface, §6); no engine uses it yet.** The decisions it follows are in [game-api.md](game-api.md) §10 and [shared-plugin-code.md](shared-plugin-code.md) §2.4 (#1 to #8, B1 to B4). `Tests/playback-table.txt`
holds the target; Core plays all of it, and what an engine still does otherwise is in its `differs` lines (Unity and Godot; Unreal has not played it yet).

[code] was read, [table] was seen in a run of the table, [estimate] is neither.

## 1. In short

Each plugin decides today by itself what start, stop, restart and an error do, when an effect is over, and in which order the game hears of it. Core gets two objects that decide it once:

- a **player** for each component: its state, its plays, its host;
- the **stage**, one for each running game: the frames of its worlds, and one list of events.

The engine asks for the next event and calls its own delegate. Core never calls the game. That is why a handler may do anything: when it runs, Core has finished the call before.

## 2. What Core holds

**Player** (`LbPlayer.h`):

| Part | What | Replaces |
| --- | --- | --- |
| State | Idle, Loading, Playing, Ending, Finished, Failed, and paused | `GetState`, `State`, `get_state` and their flags (`bRootFinished`, `bForceTerminated`, `rootFinished`, `effectForced`, `lastGameIoWaits`, `startStepPending_`) |
| Plays | the number of the play, its effect ID, whether its end is told | `PlayNumber`, `bPlayOpen` and their two sisters |
| Host | takes it from the prepared pool or the plan; gives it back when the next frame begins (§4 a); keeps the last one readable after the end and while a handler has its event | `HeldHost`, `finishedHost_`, `ReleaseHost`, `ReleasePlayback` |
| Time | the last effect time stays after an end or an error; Stop sets 0 | three copies of the clock |
| Last error | result and message | stays also in the component, for its property |

**Stage** (`LbStage.h`): the players in the order in which they began to play; for each world the frame of §3 and its live scopes; the waiting events. It uses `EffectWorld`, `StateSignals`, `GlobalGameIo` and `FrameInputs` as they are.
The worlds stay what they are: one for each level world in Unreal, one for the game in Unity and Godot. The events belong to the game and not to a world, so they outlive a level (§4 e).

**Live scopes.** Core gives each live scope a small number (a slot that is used again) and tells which slots began and ended in this frame. A scope that began and ended in the same frame is not told. The engine keeps its render
scopes in an array by slot, in place of a dictionary by container and instance, and the three copies of "never bring back what has ended" go. The game still hears of each instance (§4 f).

## 3. The frame

All engines, with and without the shared simulation:

| | Who | What |
| ---: | --- | --- |
| 1 | engine | `add` from the component's own tick, with its delta and time scale (§4 c). Core refuses what does not advance: paused, loading, over, or here already |
| 2 | engine | `begin_frame` of a world. Core answers with an array of the players that advance now |
| 3 | engine | writes the inputs of each of them: owner, cameras, bones, point sources |
| 4 | Core | `advance`, on any thread that the engine chooses. When the event queue of a host is full, Core takes its events out and goes on; no handler runs in between. Then it takes out the events of all players |
| 5 | engine | makes and removes render scopes from the array of slots, and draws |
| 6 | engine | `next_event` until there is none; for each one it calls its delegate |
| 7 | engine | `end_frame` |

A frame without effects, or of a paused game, is `begin_frame` with nothing added: it tells what waits, and the Fields age as today. More than 1,024 players in a world: Core advances the rest one by one, as the engines do today; the order of
the events does not change.

**The order in 6.** Each line goes through the effects in the order in which they began to play.

1. The end of every play that was over before this frame's advance: error, Gone, `finished`.
2. Hidden, Shown, Paused, Resumed.
3. What the effects themselves tell: their instances that began and ended, then their own Signals and changed Output Properties.
4. Global Signals.
5. The end of every play that this frame's advance or a handler ended: error, Gone of its instances, Gone, `finished`.

So nothing with an effect's ID comes after its Gone, as [sound.md](sound.md) promises, and global Signals still come after every effect's own events, as [global-game-io.md](global-game-io.md) promises. This is why the ends are a line
of their own and are not told directly behind each effect's Signals.

**Calls inside a handler** are taken at once, never refused as busy:

- Stop, Restart, delete: the waiting Signals of that effect go, the global ones too. Its end comes in line 5 of the same frame.
- Play, Restart: the new play advances first in the next frame. It is not in the array of 2, so this needs no rule for two effects.
  Only a handler has to wait. **What the game does before `begin_frame` belongs to this frame**, whatever the order of its objects: when it
  restarts an effect that has already asked for the frame (1), the new play takes this frame, from its beginning. An effect that did not
  play has not asked, so its first Play waits until its component ticks.
- SendSignal and then `finish(0)`: what the effect answers to this last Signal comes in the same frame, after lines 3 and 4 and before line 5: first its own Signals, then its global ones. Each play has one such round. It cannot
  go on for ever: an effect that is over takes no Signal (`NotReady`), and a Property that a handler of the round still sets is not told any more. A Stop or a delete drops this round like every waiting Signal. When the handler of an
  end (line 5) does it, the round and the end come in the next frame, also when the engine does not add the effect again.
- A play that ends in a handler of line 1 or 5 is told in the next frame. An effect that fails at once and is started again by its handler then costs one try a frame.
- A Signal in an `action.*` handler is taken too. It is refused today because the host is in the middle of giving out its events; that is no longer so.

**Why drawing comes before the events.** Godot does so today; Unreal and Unity tell the events of an effect first and then update its drawing [code]. With the events last, no handler can stop an effect between two parts of its drawing. A
stop still removes its draws in the same frame (§4 a). A value that a handler sets is seen in the next frame, as game-api.md 2.6 says for everything set after the advance.

**Can a handler still move an object for this frame?** From the code, yes in all three; it is not tested yet, and it becomes a test of each engine:

| Engine | The one moment | Before the picture? |
| --- | --- | --- |
| Unity | the end of `LateUpdate`, last in the order of scripts, as today | yes, cameras render after it |
| Godot | the end of `_process` of the shared world, which processes last, as today | yes, the frame is drawn after it |
| Unreal | after the actors' tick; with the advance on a task at the latest before the end-of-frame updates are sent, as today | yes, moved components are sent after it. This is the one to test first |

*What it costs a game:* a handler runs after the ordinary updates of all objects, so what these do in the same frame does not see the handler's change. That is so today already.

## 4. Six answers

**a. A stop in a handler, and what is drawn.** A stop in a handler removes the effect's draws in the same frame, in all three engines [code].

- Unity gives its draws to the engine only when a camera begins to render (`LiberaFxRenderSubmission`, `LiberaGpuBillboardSubmission`, the 3D fluid), which is after `LateUpdate`. Each entry leaves its list when it is disposed. Lights and
  decals are objects; one that is destroyed in `LateUpdate` is gone before the cameras render. Nothing is given to `Graphics` in `LateUpdate` itself.
- Unreal draws scene proxies, which go with the end-of-frame updates; Godot draws nodes and instances, which go at once.
- All three meet this case today already: the handler of a later effect stops one that has drawn. A test in each engine makes it sure: two effects, the second one's handler stops the first, and the picture has no first.

**a2. A call of the game draws nothing** (2027-01-02, #574). `play`, a Signal, `finish` and the end of an instance change the effect at once, and its picture is made once, with the frame that the call is in. Unity and Godot always did so, but for `play`, which draws its first picture inside the call. Unreal
made the picture of the whole effect inside each call, so N Signals in a frame drew the living instances N times, and each new draw began as a primitive of its own before it joined the batch of its world. Now the component is marked
(`LiberaSharedEffects::DrawLater`), and the marked ones are drawn together before the world sends its end-of-frame updates, unless the shared frame has drawn them by then. Code that looks at a picture directly after a call, as tests do, sends those
updates itself (`UWorld::SendAllEndOfFrameUpdates`). Test: `Libera.Runtime.PictureOnce`.

In the Unreal editor a material asks for its shaders when something is drawn with it. Before, `play` drew a primitive without a particle and so asked for them; now the first particle does. An effect whose first
particle is born later can therefore show it a little later in the editor, the first time only; the message that the material still compiles comes as before. Asking inside `play` would need that drawing again, or all
shaders of the material instead of the ones in use. A packaged game has its shaders and sees no difference.

*The one order of GPU steps and pictures in a frame* (Unreal). The GPU takes the steps of an advance with the picture, and the next advance forgets them. So:

1. Effects with a GPU step that no picture has seen (a start with its Warmup, a step of the debugger) run their steps in a batch of their own. Nothing is made from the particles here, as a picture of the same frame follows.
2. All effects advance.
3. One batch: the GPU steps of all its effects, together where they share a pool.
4. In the same batch, after those steps: what is made from the particles. Those are the surfaces of metaballs, the meshes of ribbons and the rows of decals and lights, which are asked for once in a frame (`liberafx::gpu::Readback`).
5. Effects that a call marks after that: before the end-of-frame updates one more batch, 3 and 4. Such an effect asks for its decal rows a second time; of more than three requests on their way the newest is left out.
6. The engine draws. Sprites, models, lights and a ribbon without a material read the particles now.

A batch is closed before the next advance and before the engine draws. Without 1 the GPU begins one step late, which the shared questions see (`life_steps`, `stage_inputs`, `effect_nodes`). Unity and Godot run the first step inside Play.

*Nothing is used twice in one frame.* Core gives a stopped host back to its pool when the next frame begins, not in the call. The GPU buffers stay with the engine's own hold ([gpu-small-systems.md](gpu-small-systems.md)). Cost: a Restart
in a handler needs one host more for the rest of the frame; when the pool may not grow, the play takes an ordinary host, as today.

**b. A call of the game while the advance runs on a task (Unreal).** Today each call waits for the task and then runs, on the game thread only [code: `JoinAdvance`, about 150 places]. That rule stays. The engine waits, because it owns the
task. Core guards: a world that advances has a mark, and every call of the stage or a player of that world returns Busy and changes nothing while it is set. So a forgotten wait is an error that a test sees and never a race.
After the wait and before the events are told, a Stop drops this frame's Signals of the effect, as today.

**c. The time of one effect.** Only the engine knows when a component ticks and with which delta: dilation of one actor, tick interval, Tick Even When Paused, real time, `Time.unscaledDeltaTime`, `process_mode`. So the component's own tick
calls `add` with the delta that is right for it, as it does today with its queue.

| Where | What |
| --- | --- |
| Engine, before `add` | whether it ticks at all; its delta: global time, the actor's dilation, real time |
| `add` | the time scale of the component. Not finite or negative: the play fails, as today |
| Core, the player | paused, loading or over: refused |
| Core, the host | the time scale, Freeze by tag (time moves by 0), the fixed step and its limit |
| Core, the world | the budget: hides or stops an effect. It slows none down |

**d. A handler that breaks the frame.**

| What it does | What happens |
| --- | --- |
| It throws (C#) | the plugin catches it at each handler, logs it and asks for the next event, as today. `end_frame` stands in a `finally` |
| `end_frame` never came | the next `begin_frame` ends the old frame first; what was not told is told in the new one, before all else |
| It ends the game's world or stage | a call with the handle of a stage that is gone returns InvalidHandle, and the loop ends. C++ engines hold the stage by a shared pointer while they tell. Nothing of the object is read after a handler |
| It steps by hand (`begin_step`) | the effects advance in the call. Their events go to the end of the list that is being told, never into the handler itself |
| It opens another level | the engines do that after the frame. When a world goes, the ends of its players are told as `gone:owner` in the next frame of any world, as sound.md asks |

Core has a test for each row, with the C interface; the first and the third also get one in each engine.

**e. An effect that moves to another world.** Read [code]:

- *Unity:* one shared world for the whole game, which survives a change of the scene. Nothing changes for an effect that is moved.
- *Godot:* one for each scene tree. An effect that comes into another tree is stopped, with `gone:owner`.
- *Unreal:* one for each level world. A component that is registered in another world while its host lives, such as an actor that travels with the player, goes on; its next tick queues it there. Core's world already lets an advancing host go
  to another one (`EffectWorld::advance`). Its events wait in the globals of the game instance, not in the world.

So the stage is one for each game and the world a part of the frame: `add` names the world, and a player that comes with another one moves there, keeps its play and its place in the order. This is a change to the first draft, where the
stage was the world.

**f. A scope that began and ended in one frame.** Nothing of it is drawn today in any engine: Unity and Unreal skip its render scope, and Godot makes and removes it before drawing [code]. Its Signals come, and stay. But the game also hears
of the instance itself: `OnHostEvent` in Unreal (C++) and `HostEventReceived` in Unity tell that it began and ended, also for such a short one, and game-io.md sends people there for the instance's ID. So Core tells them as events of the
game (line 3 of §3), all of them; only the list for the render scopes leaves the short ones out. Godot has no such event and gets none here.

**The switch "Use Shared Simulation"** goes from Unity and Unreal, each in its engine step. What a switched-off effect does not have today, and has from then on [code]: World Fields and shared points of other effects, the project's budget, one
draw with others (sprite batches), the engine's scene depth for collisions, tag operations through the world. What it loses: being left out of World Fields and of the budget. Slow motion of one actor is not touched, as the
delta comes with `add`. The live preview turns the switch on only so that its copies share Fields; it needs nothing in its place. The editor's own preview turns it off to step one effect; it takes a world of its own.
For the release notes: "Every effect now shares World Fields and points, and counts in the budget. An effect that must not feel a wind reads no Field, or reads one with another tag."

**The properties of an event** are not copied in general: they can be read from the host until it advances again, and with this order all handlers have run by then. Only when a host must advance again before its events are told (its queue was
full, or a handler steps by hand), Core copies the properties that these Signals have, into one growing block of the stage, with the numbers of their names (#593). Where nobody listens, no event is made: the engine says for each player which
kinds are heard, as `StateSignals::setHeard` does.

## 5. What stays in the engines

- The component: properties, delegates, editor, placing in the scene. Each call of the game goes to the player and gives back its result.
- Reading the package and waiting for libraries: only the engine knows its assets. It gives the host when it has the bytes; the state and the pause during it are Core's.
- The choice of the seed (§6).
- Render scopes, draws, cameras, bones.
- When finished: Hide, Disable, Destroy. Core says with the event whether the effect plays again already.
- What a switched-off object does (#8).
- `gone:owner`: the engine calls `release` when the object is gone. Deleting inside a handler drops the waiting Signals at once, so the plugin calls `drop_events` when the game marks its object for deletion, as far as the engine
  tells: Godot by `is_queued_for_deletion` before each event, Unity by its null check, Unreal by the end of play.

**The debugger** of the tool holds the host on a job of its own for a while. `hold` with 1 takes a player out of the frame, with 0 it is in again.

**Previews of the editor and stepping by hand** (`_advance_together`, `AdvancePreview`, clips) use a stage of their own or `begin_step` with a list of players: steps 2 to 7 with the time given.

## 6. The C interface

`liberafx/Player.h`; its comments are the reference. Unity uses only this, and an own engine may. The host functions stay for those who want to do without it. In C++ the same is `Player` (`LbPlayer.h`) and `Stage` (`LbStage.h`).

```c
libera_stage_create / release           /* one per running game; takes the State Signals and the globals, or none */
libera_player_create(stage, user, &player) / libera_player_release(player)   /* release: the object is gone */
libera_player_set_heard(player, kinds)  /* what the game listens to; the rest is not made */
libera_player_play(player, &needsHost)  /* 1: make a host, configure it, then one of the next two */
libera_player_begin(player, host)       /* the player owns it from now on; the start step */
libera_player_fail(player, result, message)   /* what only the engine can find wrong */
libera_player_stop(player, signalName)  libera_player_finish(player, seconds)  libera_player_set_paused(player, on)
libera_player_drop_events(player)       /* the object is marked for deletion */
libera_player_hold(player, on)          libera_player_state(player, &state)

libera_stage_add(stage, world, &add)    /* player, delta, time scale */
libera_stage_begin_frame(stage, world, worldDelta, &items, &count)   /* or begin_step: these players only, by hand */
libera_stage_advance(stage)
libera_stage_scopes(stage, player, &changes, &count)      /* player, slot, began or ended */
libera_stage_gather(stage, player)      /* on hold: what its debugger's own step has brought */
libera_stage_next_event(stage, &event, &hasEvent)         /* event_property, event_property_by_id, event_message */
libera_stage_end_frame(stage)
```

The arrays belong to Core and hold until the next call of the stage. The properties of an event are read by name or by the number of the name, only until the next `next_event`.

**Where step 1 differs from the text above, and what it adds:**

- *The host.* The engine makes and configures it and gives it with `begin`; Core frees it, or gives it back to its pool. So everything that an engine sets before the first step stays where it is, and `play` takes no package.
  It is freed when the next frame of its world begins and nothing of the frame before still waits.
- *The end of many effects at once.* The calls are cheap (1,000 `release`: 0.5 ms, measured once on a busy PC), but `begin_frame` of the next frame frees all their hosts: 12 to 19 ms for 1,000 small effects. A host of a pool is not freed,
  only started anew: 4 ms for 1,000 [measured the same way]. A later version could spread it (#394): `freeRetired` takes only so many hosts a frame, or so much time, and the rest stay in the list. They have left the world and draw nothing,
  so nobody sees it; `forget_world`, the release of the stage and a pool that finds no host free must take the rest at once. Not built.
- *The sender of an event.* `LiberaPlayerEvent.host` is the host that sent a Signal or an Output Property, for the names of its ports. It holds until the next `begin_frame` of the same world, also when the handler has stopped, restarted
  or released its own effect, or when an error has ended the play, after which the player has no host. An error has no sender.
- *`libera_stage_set_globals`* gives the globals later: a game may make its store only for the first effect that uses a global. Call it before the `begin` of that effect.
- *`libera_stage_find_player`* gives the player of an effect ID, or 0 when that play is over. An engine needs no list of its own for "who sent this global Signal".
- *A debugger* holds the host of its effect and steps it with jobs of its own. The engine calls `hold(1)`, and after each job `gather`: Core takes out the events with their Output Properties, so the queue cannot fill up, moves the clock, and tells
  them with the next list. A step that ended the effect ends the play there. Then `scopes` of that player, and the engine draws. An error of the job goes to `player_fail`. `hold(0)` comes when no job runs any more; the play goes on from the time that
  the host has reached. The world does not take part: its Fields do not age, and no other effect misses a global Signal.
  The host takes the Global Game I/O with its own steps, also when it has played with its world before: first the Signals that it had not heard yet. After `hold(0)` the world gives it those that no step has heard, none twice. Signals that came while
  it was held and that no step heard before the world's last frame pass by, as in a pause.
- *A second `advance`* of the same frame or step returns NOT_READY.
- *The seed* is chosen by the engine, and stays there: it needs the package and the game's own random state, and a player gets neither. The rule is the same in all three [code], and its numbers are Core's (`GameSeed`):
  - Unreal: `ChooseSeed` in `Restart`, and after loading when the package is another one by then. The component's own Seed, else the package's setting: Shared from the GameInstance, 0 without one, or Truly Random.
  - Unity: `ChooseSeed` in `StartAnew`, not for a Play that finds its libraries still loading; again when the package is another one by then. The same order; Shared from the running game, 0 in a preview.
  - Godot: `chooseSeed` in `play`, only when a new play begins; again when the package is another one by then. The same order; Shared from the process, 0 in the editor and for `_play_package`.
- *Instances.* `INSTANCE` events (Spawn, Stop, Destroy, Force) of an effect come before its Signals. That is today's order: `OnHostEvent` and `HostEventReceived` get all of them first. The Gone of a single instance comes with the ends,
  after its last Signal; when the whole effect ends, its own Gone says it for all.
- *`finish(0)`* ends an effect inside the call, but its Signals, its Gone and `finished` come at its place of the next frame, also when it is paused. In a handler they come in the same frame (§3).
- *Who listens* is asked at the advance: a listener that a handler adds hears from the next frame on.
- *A Signal keeps its Output Properties* until its handler has returned, also when the host has gone on: a handler that steps by hand, a frame that a handler broke, a full queue. Only then something is copied. Those of a global Signal hold until
  the next advance of its world, as before.
- *There is no event for global Output Properties*; globals of that kind do not exist.
- *A Force of the whole effect* (a tag, its graph) ends in the state Finished with the reason Stopped, as in Unity today. That holds inside a step and between two frames, also on hold, paused, or before a step by hand: it is never an error, and
  its instances are not told one by one.
- *Nothing is static*: two games in one process (Play In Editor with a server) are two stages. The guard of §4 b holds for the whole stage: while one of its worlds advances, every call returns Busy.
- *`add` takes a struct*, so that an array form can come later without a second kind of call.
C# asks for the state only when the game does, and otherwise reads it from the items of the frame. No memory is taken in a frame once the lists have grown (#388).

**From plain C.** An engine without components of its own calls `add` for each player it plays, then the seven steps; `Core/examples/MinimalAdapter/PlaybackAdapter.c` does so, and its log is compared in CI. `world` is a
`LiberaEffectWorldHandle`, as today. custom-engine.md is rewritten on this interface when it has landed.

## 7. What goes away

| | Today, the files that hold it [counted] | Goes [estimate] |
| --- | --- | ---: |
| Unity | `LiberaFxEffect.State`, `.Finished`, `.Events`, `LiberaFxGlobals.States`, `LiberaFxSharedSimulation`, `LiberaFxEffect.cs`: 2,150 lines, not all of them playback | 1,100 |
| Godot | `PlayerState`, `PlayerFinished`, `StateSignals`, `PlayerGameIo`, `LiberaFxGodot.cpp`, `Player.cpp`: 2,300 lines, not all of them playback | 1,200 |
| Unreal | `LiberaSpawnableComponent.cpp`, `...Playback`, `LiberaEffectFinished`, `LiberaEffectComponent.cpp`, `LiberaSharedEffectWorld.cpp`: 2,470 lines, not all of them playback | 1,200 |

Less than the first estimate (1,500 / 1,200 / 1,500), because reading packages, libraries, bones and draws stay. Unreal has two components for one effect, a public one that mirrors an inner one. Making them one is a larger change and
is not part of this step; the state is no longer mirrored, both read the player.

## 8. Order of the work

| | What | Proof before the next |
| ---: | --- | --- |
| 1 | Core: player and stage with their tests, and the C interface. No engine uses it. **Done 2026-12-28** | Core plays **all** 40 cases of the table through the C interface; the target events are its expectation (`--playback-table`, `liberafx_stage_tests`) |
| 2 | Godot. **Done 2026-12-28** | its table; the pictures and tests of playback |
| 3 | Unity. **Written 2026-12-28** | its table, played once; the pictures and tests of playback (`LiberaPlaybackFrameVerification`) |
| 4 | Unreal. **Done 2026-12-28** | the same, both passes, and the ship build |

Godot first: it shares always, draws before it tells, and has `finished` in the right frame, so it changes least, and it calls Core without the C interface. Unity second, because it is the proof of the C interface before the release
candidate. Unreal last: the advance on a task and the two components make it the largest. Each engine is one request that deletes its old code. All three land together in batch 16 (decided): between them the engines would tell a different order. Step 1 lands alone. After Godot, Unity and Unreal can be done at the same time.

**What each engine step does.** For someone who was not here. The same for all: read §3 to §5 and the table's `differs` lines of the engine first; they are the list of what changes.

1. Make one stage for the game where the engine keeps its globals today, and a player for each component. The component's calls (Play, Restart, Stop, Finish, Pause, Signals that fail) go to the player; its state and time are read from it.
2. The component's tick only works out its delta and calls `add`. The shared world does §3: the bodies of today's advance and completion move there, first all drawing, then the events.
3. Render scopes by slot. Delete the dictionary, the cancelled and terminal scope sets, the retries of a full queue, and the mirrors of the state.
4. Delete the engine's own list of ends (`QueueEnd`, `DeliverEnds`, `TellEnd` keeps only Hide, Disable, Destroy) and the calls to `StateSignals` for what a player tells.
5. Take away the `differs` lines of the engine; none may stay. Then the tests of the end of a play, row by row.
6. New tests in the engine: a handler moves an object and the picture of the same frame shows it; the second effect's handler stops the first and the picture has no first; a handler that ends the world (Unity: that throws as well).

| Engine | Where | Look out for |
| --- | --- | --- |
| Godot | `LiberaSharedEffectWorld::_process` and `advance_now` (`LiberaFxGodot.cpp`), `complete_shared` and `process` (`LiberaFxGodotPlayer.cpp`), `PlayerState`, `PlayerFinished`, `StateSignals`, `PlayerGameIo` | uses the C++ classes. A node that leaves the tree and comes back in the frame goes on (`left_tree`). `runStartStep` goes: the start step is the player's. The camera and the bones are read in step 3, not in the node's own process. A deleted node: `is_queued_for_deletion` before each event |
| Unity | `LiberaFxSharedSimulation.AdvanceQueued`, `LiberaFxEffect.cs` (`LateUpdate`, `CompleteSharedFrame`, `AdvanceFrame`, `FinishFrame`), `.State`, `.Finished`, `.Events`, `LiberaFxGlobals.States` | uses the C interface only; the structures of the mirror are generated ([generated-csharp.md](generated-csharp.md)). `LiberaFxCpuSpriteBatches.Begin` and `LiberaGpuPool.BeginScope` stay around the drawing alone. Remove the switch and its Inspector row; the preview world (`.PreviewWorld`) has a stage of its own |
| Unreal | `LiberaSharedEffectWorld.cpp` (`Gather`, `Start`, `Finish`, `Complete`), `LiberaSpawnableComponent.cpp` (`TickComponent`, `CompleteSharedFrame`, `DrainEvents`, `ReleaseHost`), `...Playback`, `LiberaEffectFinished`, `LiberaStateSignals`, `LiberaEffectComponent.cpp` | `begin_frame` and the inputs on the game thread, `advance` on the task, the rest in `Finish`. Every call waits for the task first (§4 b). Two components read one player; `ClosePlayIfOver` goes. The game may be paused: `OnWorldTickEnd` then makes the frame without effects. Game code must compile without the editor; `suite:unreal-ship` |

**Learned with Godot.** What the other two steps meet as well:

- *The globals come late.* A game makes its store for the first effect that uses a global. So make the stage without one and call `set_globals` before the `begin` of that effect, on the world too.
- *Port names* come from the `host` of the event and never from the player: after an error or a restart the player has none, or another one.
- *An effect that has ended in the advance* is still in the array of the frame. Compare the player's host with the one of the item: another one, or none, means that nothing is drawn any more. Drop the picture there, and at the latest with
  `finished`, unless `playsAgain`.
- *A drawing that fails* calls `player_fail` inside step 5. The step then has to return that error too, though the player has no host any more.
- *Drawing calls the game too.* A node or component that is made or hidden tells the engine's own listeners (Godot: `SceneTree.node_added`, `visibility_changed`), and one of them may delete, stop or restart another effect of the
  frame. So look the object up by its number for each item, skip one that is gone or has another play number, and copy the scopes before the loop. A step by hand is BUSY from `begin_frame` until the first `next_event`, so the items stay.
- *After a call that ends instances* (force an instance) ask for the `scopes` of that player at once, or its picture stays until the next frame.
- *An object that may come back* (out of the scene for a moment) is on `hold`. A step by hand with it is BUSY, so leave it out of the list when a handler of the engine took it out just before.
- *Pause* does not end the component's tick by itself. Switch it off with the pause and on again with Play and Resume, or thousands of paused effects cost a call each.
- *The end of the old play comes a frame later* than the Stop that caused it. What the component resets at `finished` must not touch something that has begun since: in Godot it stopped the preview of a clip.
- *One way to step.* A step by hand is a step of the world: a global Signal that waits is heard by the effects of that step, and those left out miss it, as in a paused effect. A test that stepped its effects one after the other steps them together now.
- *Listeners of one event* all hear it, also when the first one stops the effect. Core drops what waits behind it.

**Learned with Unreal:**

- *`finish(0)` still needs the component's tick*: the end is told with the frame that the component is added to, also when it is paused. So the tick stays on until the player has no host.
- *A component that a handler destroys* takes its player along. Keep the player until after `end_frame`, or its Gone is lost.
- *A level that goes while the task has its effects* waits for the task and draws and tells nothing. The same holds when a handler ends the level.
- *A refused call is not an error of the play.* It returns why, and no event comes.

Old expectations that change on purpose, to be searched in the tests of the engine: the event of a Signal can be read after a Restart in its handler (`After Restart the event has nothing to read` in `LiberaGameApiVerification.Signals.cs`
and `LiberaGameApiSignalTests.cpp`); the global Signals of an effect that a handler destroys are not heard any more; the start step of a Restart inside a script action is made in the call; the effect time after an error.

**Learned with Unity.**

- *One stage for the game, one for the editor's previews.* The stage of previews has no globals and tells no State Signals. An effect that a preview or a test steps alone has a world of its own, so it meets no Field of another effect.
- *The end of the game* (Play Mode is left) retires the stage: nobody hears anything more, and it is released with its last player.
- *The stage gives numbers, not objects.* `user` is a slot of an array; the player's handle beside it says whether the slot still has the same effect.
- *The log is game code too.* An effect that fails while the frame is drawn writes to Unity's log, and a listener of the log may destroy the next effect. The test uses this way.
- *The world is made by the first frame,* also when all that waits is the error of a play that could not begin.
- *`Destroy` switches the object off inside the call.* When a handler destroys an effect, the stage drops its events at once and releases its player after the frame, so its Gone comes with the next frame as in the other engines.
- *What is heard* is set when the player is made, not with its first frame: a play that cannot begin has no frame, and its error would be lost.
- *`HostEventReceived`* comes with the frame and not inside Play. When the whole effect ends, its instances say nothing of their own.
- *A debugger* holds the player while it is attached. When its worker is back: `libera_stage_gather`, the scopes, the drawing. The game hears of the step with the next frame. Every way a play ends lets the player go again, or its next play would stand still. Core does not check that no step begins inside a handler, so Unity answers `Busy` there.

**In the table.** The `do` lines hold the targets, and each engine has `differs` lines for what it does until its own step. When an engine has moved, it has none left. What changes for games, with the cases that show it:

| Change | Cases |
| --- | --- |
| Gone and `finished` of the old play come before the first Signal of the new one | `restart`, `another-package`, `start-and-restart` |
| After a stop or restart in a handler: Gone, then `finished`, both in the same frame | `stop-in-signal`, `restart-in-signal`, `pair-*`, `two-*` |
| `finished` in the frame in which the effect ends (Unity) | `runs-out`, `brief`, `finish-in-signal`, `start-in-finished` and others |
| The error, then Gone, then `finished` (Godot) | `an-error`, `start-in-error` |
| The error of a failed start comes with the frame (Unity, and Unreal by its code) | `nothing-to-play` |
| The effect time stays after an error (Unity, Godot) | `an-error` |
| A deleted effect gives no more Signals (Godot) | `pair-delete-in-the-first`, `two-the-first-deletes-the-second` |
| A second effect that a handler starts advances first in the next frame (Unity without the shared simulation) | `two-the-first-starts-the-second`, `two-the-first-restarts-the-second` |

New cases: a handler of Gone that stops or starts an effect; a global Signal of an effect that a handler stops; a Signal in an `action.*` handler. The three tests of the end of a play then go, row by row (§2.4).

## 9. Dangers

- **The full queue** of a host is the only case in which the properties of events are copied (§4). It is rare, so it needs a test that forces it.
- **The debugger, clips and previews** each have their own way through start and advance. They are the part that was read least, and the likeliest place for a surprise.
- **Speed.** One call each for the frame, the scopes and the events replaces several for each effect, so it should not be slower. Not measured.
