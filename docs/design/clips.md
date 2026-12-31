# Clips: effects in animations and cutscenes (#370)

Status: built in all three engines, Sequencer too (2026-12-23). Engine facts were read in the source: Unreal 5.9 (the parts marked
[5.8 too] also in 5.8), Unity's Timeline 1.8.13. [assumed] was not read, and [test] can only be settled by running it.

## 1. What a clip is

A clip is as simple as the engine's own effect notify. It calls the game API (`game-api.md`) and has no rules of its own.
What a project wants beyond that, it writes in a subclass, which gets the component and the reason of the end.

| | Settings | Does |
| --- | --- | --- |
| **Libera Effect** (Notify) | package, socket, attached, offset of place, rotation and scale | plays; the effect ends by itself |
| **Libera Effect (Timed)** (Notify State) | the same, and **Remove at once at the end** (off) | plays at the start; at the end `Finish()`, or `Stop()` when checked |

- Every end goes the same way, a cancel too. No settings for cancels, Signals or rates.
- The component is released when the effect has finished. Stage A3 of `game-api.md` (`WhenFinished` = Destroy) is not built
  yet, so Unreal's `ULiberaClipSubsystem` removes what the notifies spawned.
- A dedicated server has no rule of our own (#397): the clip plays normally, without drawing, and its Signals arrive (#390).
  A project that wants nothing there turns off the engine's own switch on the notify (`bTriggerOnDedicatedServer`).
- A socket that does not exist: nothing plays, one warning per animation and socket.
- **Libera Effect** warns in the editor of an effect with *End automatically when idle* off: nothing would end it. The timed
  one needs no warning, as the end of the range ends every effect.

## 2. For the project's subclass

```cpp
UCLASS(Blueprintable)
class ULiberaTimedEffectNotifyState : public UAnimNotifyState
{
    // Right after Play: values count from the next step on. With A3 it moves before Play, for the burst at time 0.
    UFUNCTION(BlueprintNativeEvent) void OnEffectSpawned(ULiberaEffectComponent* Effect, const FLiberaClipBegin& Begin) const;
    // At the end. The default calls Finish() or Stop(). Return true when the subclass has ended the effect itself.
    UFUNCTION(BlueprintNativeEvent) bool OnEffectEnding(ULiberaEffectComponent* Effect, const FLiberaClipEnd& End) const;
};
```

`FLiberaClipEnd`: `Reason`, `Animation`, `Montage` (if any), `Progress` (0 to 1 in the range, at the last evaluation),
`bReplaced` and `ReplacedBy` (another montage of the same group that is playing now).

**Reasons**, with the same names in every engine:

| Reason | Means |
| --- | --- |
| `ReachedEnd` | the animation played to the end of the range |
| `BlendingOut` | the animation ended in its normal way and faded out before the end of the range |
| `Interrupted` | somebody stopped it: another montage took the group, or the game called stop |
| `Jumped` | the animation goes on somewhere else (another section, a new position) |
| `OwnerGone` | the mesh, its actor or its world is going away |
| `Unknown` | the engine does not say. Never a guess |

The reason is only handed over, as this argument. What to do with it (a Signal, another effect, nothing) is the game's to
write; there are no settings for it, now or later (decided 2026-12-22, as is `Jumped` as a reason of its own).

The example in the documents: a Blueprint subclass that sends `Cancelled` when `Reason` is `Interrupted`, and returns true.

## 3. Unreal: what the engine gives

`NotifyEnd` is one function for every case, and `FAnimNotifyEventReference` carries almost nothing about why. These are
the facts behind the missing information:

- **The engine has a "reached the end" flag** [5.8 too]: `UAnimNotifyLibrary::NotifyStateReachedEnd`. False means only "not
  marked", not "cancelled". It can also be **true wrongly**: `AddContextData` appends to a list shared by all notifies
  of the same tick record (`GatherTickRecordData` copies the shared pointer). When one state of a montage ends in a step,
  the others of that step carry the mark too; if they are cut next, they read as finished. → compare
  `GetCurrentAnimationTime()` with the range instead.
- **`bInterrupted` is private** in `FAnimMontageInstance`, without a getter. It comes out only through the montage events.
- **`OnMontageEnded` is too late**: `TriggerMontageEndedEvent` calls `NotifyEnd` first and broadcasts afterwards.
- **`OnMontageBlendingOut(Montage, bInterrupted)` is early enough.** A stop from game code broadcasts at once; a stop
  from inside the animation update is queued and still comes out before the next frame's notifies. It names the montage,
  not the play, but at that moment `IsStopped()` of the instance with the notify's montage instance id tells which it was.
- **An interrupted montage stops sending notifies at once** (`HandleEvents` returns), so `NotifyEnd` comes with the next
  update, at the *start* of the blend-out. One that ends normally keeps sending them while it fades, so a range that
  outlasts it ends when the weight falls to the notify's threshold or with the montage.
- **A second stop during a normal blend-out** sets `bInterrupted` but raises no event.
- `Montage_Stop` and `Montage_Play` on the same group both count as interrupted. The engine does not separate "the game
  ended it on purpose" from "something else took over"; `bReplaced` does.
- **Replaying the same montage** merges the old and the new range into one, without an end, unless the notify has
  `NoMergeOnConcurrentPlay` [5.8 too]. The constructor sets it. Ends are sent before begins, so the old effect hears its end
  before the new one starts.
- **The price of that flag:** a sequence that `PlayAnimation` plays has no player id, so nothing matches and the engine
  ends and begins the range in every frame. Such an end is held too. The begin of the same frame takes the effect up
  again; without one, the end is told in the subsystem's next tick.
- **A looping section** whose range covers the whole section gives neither end nor begin at the seam: one effect runs
  through. A shorter range ends and begins in each round.
- **Rate 0** (hit-stop) and a pause end a queued range, and the engine begins it again when the montage goes on. Only a
  delta time of 0 keeps it alive. So a range whose montage stands inside it is **held**: the effect plays on, and the next
  begin goes on with it. A branching point keeps its range by itself.
- **Teardown** (`UninitializeAnimation`) stops all montages as interrupted, deletes them, and only then calls `NotifyEnd`.
  So the owner is checked first, or every death would read as a cancel.
- **The notify object is shared** by all characters that play the animation. What belongs to one play is kept outside it.
- **Branching points** call `BranchingPointNotifyEnd` with the montage instance id and a correct end mark, but pass an
  empty reference on to `NotifyEnd`. The class overrides the branching functions and keeps the payload.
- **A branching point can miss its end:** after a jump out of the range with a pause, and when the mesh or the actor goes.
  The subsystem looks for such plays in its tick. Backwards, the engine begins the range twice; the second one is ignored.
- **A branching point whose range ends exactly on the end of a section** makes the engine forget the next section: it plays
  on into the one behind it, so a loop is over after one round (#456). A queued notify does not do this.
- **Two branching points at the same time:** the engine triggers only one of them and writes a warning.

### How the reason is found

A small `UWorldSubsystem` keeps one record per play (mesh, notify instance id): component, montage instance id, range. It
listens to `OnMontageBlendingOut` of an animation instance while that has records. At the end, the first row that holds:

| | Test | Reason |
| --- | --- | --- |
| 1 | the actor or the component is being destroyed or unregistered, or the world is being torn down | `OwnerGone` |
| 2 | the last time in the range is at its end (at its start when playing backwards) | `ReachedEnd` |
| 3 | the record heard "blending out, interrupted" | `Interrupted` |
| 4 | the record heard "blending out, not interrupted", and the montage is over or its weight is at or below the notify's threshold | `BlendingOut` |
| 5 | the montage instance is still active and its position is outside the range | `Jumped` |
| 6 | not from a montage, and the reference says the player is no longer active (`IsActiveContext`) | `BlendingOut` |
| 7 | anything else | `Unknown` |

### What the tests showed, and what is open

`Libera.Runtime.Clips` plays each row with a queued notify and with a branching point, at 60 frames per second: normal end,
end with the montage, blend-out inside the range, stop by the game, another montage of the group, another group, jumps
inside and out of the range, a looping section, the same montage again, rate 0 and a pause (on again, stopped, moved
outside), rate -1, and a destroyed actor and mesh. Each row checks the reason, the progress, one begin and one end, and
that no component is left. Sequences without a montage are looped and stopped.

- The end during a blend-out comes when the weight reaches the notify's threshold, so before the end of the montage.
- When the mesh or the actor is destroyed, the event has no time any more. The progress is that of the last tick.
- A stopped sequence without a montage gives `Unknown`.

`Libera.Runtime.ClipCases` adds what a game does around a range, and `Libera.Runtime.ClipPlayInEditor` ends a real session
of the editor inside one:

| Case | Reason |
| --- | --- |
| A state machine leaves the state | `BlendingOut`, when the engine stops sending notifies of the old state |
| The same with both states in one sync group | The first range ends with `BlendingOut` at half of the cross-fade: only the heavier animation sends its notifies. The second range plays on its own |
| A blend space plays the range | `ReachedEnd` |
| A blend space goes over to an animation without the range | `Unknown` |
| Another animation class | `Unknown` for a queued notify, which the engine ends before it stops the montage; `Interrupted` for a branching point. Never `OwnerGone` |
| A second stop, or another montage, during a normal blend-out | `BlendingOut`: the animation had ended by itself |
| Updates are left out (URO), or only montages are updated | `ReachedEnd`, late by the updates that are missing |
| The animation does not run while nobody sees it | The range waits, and the effect plays on. Then `ReachedEnd` |
| Several updates in one frame, as a server makes for a remote player | One begin and one end |
| The level is unloaded, Play In Editor ends | `OwnerGone` |

What these cases showed:

- **A blend space gives the time as a share of its length** (0 to 1), and the reference does not say so. With a single asset
  on the mesh the asset tells. In an animation blueprint the subsystem finds out: the unit that puts a time of a running
  range outside of it is the wrong one. Until then both are kept.
- **A player without an id ends the range in every frame**, also in the last frame inside it. So each of its ends waits for
  the begin of the same frame.
- **A queued range ends one frame late**: in the frame that passes its end the engine still ticks it, and `NotifyEnd` comes in
  the next one. The tick knows the time, so the effect ends there, as in the other engines. A range that begins and ends within
  one frame keeps that frame.
- **An update that stops exactly at the start of a branching point** lets the engine end the range once more. That end is held.
- **A level that is unloaded** stops the montages while the mesh still counts as registered. `bIsBeingRemoved` of the level
  is asked too.
- **When the world goes**, the subsystem ends what is left before the actors go (`OnWorldBeginTearDown`), because a branching
  point hears nothing and no tick comes any more.
- **An effect that cannot start** is removed again in the same frame, so nobody saw why. The subsystem writes one warning
  with the reason for each animation and effect, for example that a ribbon needs a player's camera.

Not tested: a real network. It needs a second process, and the test runner starts one editor. The several updates in one
frame are what the clips see of it. Animation budgeting, which is a plugin of the engine, is not tested either.

### Preview in the animation editor

Playing works like any notify. While the time is moved by hand, the notifies that the engine sends play nothing, and the
subsystem shows the picture of the time itself (`LiberaClipPreview.cpp` in the module `LiberaUncooked`, #574), only in the world of an editor's preview:

- Every Libera notify that has begun by then gets its effect, on by the difference when the time goes on, from its start
  again when it goes back. After the end of its range a timed one is finished.
- A longer way goes in steps of 1/30 s, and the mesh takes the pose of each step, so that a trail has the path of the sword.
- Notifies of the sequences inside a montage or a composite are shown too, except those of a segment that plays backwards.
- When the animation plays on, a range that has begun keeps its effect.
- The project's functions run here, as they do when the animation editor plays.

### Starting in the middle

A state entered in the middle (a jump into the range) plays from its start. A subclass that wants more reads the offset in
`FLiberaClipBegin` and calls `Play(StartTime)`, which holds the limit.

## 4. Unity

**An Animation Event** calls a public method on the animated object, so `Play()`, `Finish()` and `SendSignal(string)` of
`LiberaFxEffect` are enough when the component sits there. No new class.

**Timeline**: `LiberaFxEffectTrack`, bound to a `LiberaFxEffect`, with `LiberaFxEffectClip`. It lives in its own assembly
(`Plugins/Unity/Runtime/Timeline`), compiled only when `com.unity.timeline` is installed, like the URP one.

- Settings: package (empty: the component's own) and **Remove at once at the end**.
- `OnBehaviourPlay` plays. `OnBehaviourPause` also comes when the whole graph pauses or stops. `info.effectivePlayState`
  tells the two apart: `Paused` means that the time left the clip, `Playing` that the whole graph stands. A paused director
  pauses the effect, and a disabled one too, because Unity pauses its graph.
- Reasons: the clip's time at its duration → `ReachedEnd`; the director stopped inside the clip → `Interrupted`; time moved
  elsewhere → `Jumped`; the component or the director destroyed → `OwnerGone`. Timeline has no blend-out of its own.
- In a looped Timeline the time after the clip can already be that of the next round. The last frame before then decides.
- Scrubbing outside Play Mode: replay from the clip's start when time goes back, step by the difference when it goes on,
  as Timeline's particle clip does, through the existing `AdvancePreview`. The effect shows the time that it has then in the
  game, with its Time Scale. One with skeletal pose inputs begins with the poses as they are.
- The clip's own package is on the component only until the effect has started, so it is never saved with the scene. One that
  waits for a library needs it longer: until it starts, or until the clip or the preview is over.

`StateMachineBehaviour` is left out: `OnStateExit` cannot see an interruption, and a project writes those five lines.

## 5. Sequencer

`ULiberaEffectTrack` with sections of `ULiberaEffectSection`, in `LiberaRuntimeForUnreal` (`MovieScene` as a dependency),
on a `ULiberaEffectComponent` or an actor that has one. The track editor is in `LiberaRuntimeForUnrealEditor`.

- One setting, **Remove at once at the end**. No package of its own: the bound component has one, and Sequencer would have
  to put the component's own back after every scrub.
- The track evaluates in every frame, also outside its sections (as the engine's own effect track does). Only the time after
  a section tells the end from a jump. `TearDown` of a section would know neither the time nor the context.
- A section is a class that a project derives from, in C++ or as a Blueprint: `OnEffectStarted`, `OnEffectEnding`. The
  **+ Section** menu lists the loaded ones.
- Reasons: the time passed the end → `ReachedEnd`; the evaluation says that it jumped → `Jumped`; the sequence stopped
  inside the section → `Interrupted`; the world goes → `OwnerGone`. When the actor is destroyed alone, the effect has gone
  with it, and no function is called.
- A sequence shows its last frame before it stops or begins again. A section that ends with the sequence is therefore over
  when the step after its last frame would have left it.
- A pause pauses the effect. A section shorter than a frame begins and ends in one evaluation. A section that covers the
  whole loop goes on through it, as in the other engines.
- In the editor the effect follows the time: from the start again when it goes back, on by the difference when it goes on.
  The track remembers the seconds of the section that it has shown: with a Time Scale the effect's own time is another one.
  Use Real Time has no meaning there: a world that is no game steps an effect with the time it is given.
  The project's functions do not run there.
- Not built: keys for the effect's own values. They need the initial values as properties of the component (`game-api.md`).

## 6. Godot

`LiberaFxEffect` gets the property **`active`**: true plays, false finishes. An `AnimationPlayer` keys it on a value track,
which gives a range with nothing new to learn. `play()`, `finish()` and `send_signal()` are there for a Call Method track.

An animation that is cut never reaches the key that sets false, so `active` alone would leave the effect running. The node
therefore has **`clip_player`** (a path to the `AnimationPlayer`, empty by default): when that player stops or changes to
another animation while the effect is active, the effect finishes. An `AnimationTree` does not say when it leaves an
animation, so it is not supported there: the keys work, and the reason is `Unknown`. Reasons on the signal `clip_ended(reason, progress)`:
`ReachedEnd` (the key came), `Interrupted` (the player stopped or changed), `Jumped` (a seek out of the range),
`OwnerGone`, else `Unknown`. A script on the node may override `_clip_ending(reason, progress)` and return true when it has
ended the effect itself.

What the player sends (measured with 4.8):

- The natural end sends `animation_finished` and then `current_animation_changed("")`. `stop()`, `play()` of another
  animation and a cross-fade send only `current_animation_changed`, at once. Pause and speed 0 send nothing.
- `seek(…, true)` sets the value at once, and the player's new position can be read. Without the update it comes with the
  next frame. So a step longer than the frame is a jump.
- A freed player sends only `tree_exiting`.
- An animation that fades out still sends its keys. One node plays one range at a time, so a new range starts it again.
- A bool on a *Continuous* track flips between the keys and is set in each frame. The track must be *Discrete*.

**In the editor** the node with a `clip_player` shows the picture of the time at which that player stands, also while the time is moved by hand: the last range
that has begun, on by the difference when the time goes on, from its start again when it goes back, and finished after its end. A longer way goes in steps of 1/30 s,
and the player is put to each of them, so that a trail has the path of the sword. Then the player stands where it stood. The player's speed counts, `clip_ended` and
`_clip_ending` do not run, and nothing is saved in the scene.

## 7. Order and files

Unreal's two notifies with the tests of §3 → Unity Timeline → Sequencer → Godot. The API stage of an engine must be in
first; beyond that the four share no file and can run side by side.

| Step | Files |
| --- | --- |
| Unreal notifies | `Public/Animation/`, `Private/Animation/`; the preview is `LiberaUncooked/Private/Clips/`, the tests are `LiberaEditorTests/Private/LiberaClip*` |
| Timeline | `Plugins/Unity/Runtime/Timeline/`, `Plugins/Unity/Editor/Tests/Host/LiberaClipVerification.cs` |
| Sequencer | `Public/Sequencer/`, `Private/Sequencer/` and `LiberaRuntimeForUnrealEditor` for the track editor |
| Godot | `Plugins/Godot/src/Player/`, `Plugins/Godot/Tests/clip_smoke.gd` |

No format or C ABI change. Documents: one page "Effects in animations and cutscenes" (EN and JA), with the example of §2.
Samples (#287, #449): the same scene in every plugin, with a figure of our own: a walk with dust at each landing of a foot,
then three cuts with a trail on the blade. What happens when stands once, in `Tools/HumanoidModel/events.py`, and comes to every
engine in the extras of `Humanoid.glb`.

| | Written by | Lies in | The effects | Checked by |
|---|---|---|---|---|
| Unreal | `Tools/Write-UnrealClipSample.py` (oldest supported Unreal) | `Content/Samples/Animations` | notifies on the clips, played by a Level Sequence | `Libera.Runtime.ClipSampleShipped` |
| Unity | `Tools/Write-AnimationSamples.py --engine unity` | `Samples~/EffectsInAnimations` | effect tracks of a Timeline | `LiberaAnimationSampleVerification` |
| Godot | `Tools/Write-AnimationSamples.py --engine godot` | `samples/animations` | tracks that an import script adds to the clips | `animation_sample_smoke` |

The checks play what is shipped, at 60, 30 and 47 frames a second, and compare every landing and every cut with the table. Run
the scripts again after a change of the figure, of the two sample effects or of the package format. When only the effects
changed, a copy of the converted packages is enough for Godot and Unity. `--shipped-samples` converts the two projects again and
fails when a plugin ships an older package.
