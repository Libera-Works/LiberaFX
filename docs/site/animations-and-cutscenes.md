---
title: Effects in animations and cutscenes
---

[Home](index.md) · [Game I/O](game-io.md) · [SDK and runtime reference](engine-integration.md)

# Effects in animations and cutscenes

A sword trail belongs to one part of a swing, and dust to the moment a foot touches the ground. You can place such effects in the engine's own animation tools. An effect that lies on a range of an animation is called a **clip** here.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## What a clip does

- At the start of the range the effect plays from its beginning.
- At the end of the range it gets `Finish`: it emits nothing more, and what is alive ends by itself ([Finish and Stop](signals-and-lifecycle.md#finish)).
- Every end goes this way, also when the animation is cut off.

There are no other rules. When your game wants something else at the end, it writes a small function. The function gets the reason of the end and how far the range had come.

### Why a clip ended {#reasons}

| Reason | What happened |
| --- | --- |
| Reached End | The animation played to the end of the range. |
| Blending Out | The animation ended in its normal way and faded out before the end of the range. |
| Interrupted | Somebody stopped it, or another animation took its place. |
| Jumped | The animation goes on at another time, outside the range. |
| Owner Gone | The character, its level or the player of the animation was removed. |
| Unknown | The engine does not say. LIBERA FX does not guess. |

The progress is a number from 0 (start of the range) to 1 (its end).

### On a dedicated server

A clip plays there as everywhere, only without drawing, so the Signals of the effect still reach the game ([A server without graphics](engine-integration.md#no-graphics)). If you want no effect there, use the switch of your engine or do not play the animation's effect track.

## Try the sample {#sample}

Every plugin comes with the same small scene: a figure walks with dust at each step, then it strikes three times with a trail on its blade.

![The walking figure with dust behind its foot, and the figure at the end of a strike with the trail behind the blade](images/effects-in-animations.png)

| Engine | Open | Where the effects are |
|---|---|---|
| Godot | `addons/liberafx/samples/animations/effects_in_animations.tscn`, and press **Run Current Scene** | tracks in the clips of the figure's **AnimationPlayer**. The import script `humanoid_import.gd` adds them. |
| Unity | **Window > Package Manager > LIBERA FX Runtime > Samples > Import**, then the scene `EffectsInAnimations`, and press **Play**. It needs the package **Timeline**. | tracks in the Timeline of the object **Show** |
| Unreal Engine | `L_EffectsInAnimations` in **Plugins > Libera Runtime for Unreal Content > Samples > Animations**, and press **Play**. In the **Content Browser**, turn on **Settings > Show Plugin Content** first. | notifies on `AS_Walk` and `AS_SwordCombo`, in the track **Effects** |

The two effects are also samples of the LIBERA FX editor, `SwordTrail` and `FootstepDust`. Open them there to see how they are made.

The figure is a glTF file in the Godot sample and an FBX file in the Unity sample, because Unity does not import glTF without an extra package. The clips and their times are the same.

To use `SwordTrail` on your own weapon, put it at the middle of the blade with the front of the effect toward the tip. The front is **-Z** in Godot, **+Z** in Unity and **+X** in Unreal Engine. The ribbon turns with the blade, so it fits a swing in any direction. It takes the tip of the blade in each frame and draws a round line through these points. Start the range when the swing gets fast, and end it when the blade has nearly stopped. If the range ends earlier, the trail stands still while the blade moves on. The speed of the tip gives the width and the brightness, so the trail begins and ends as nothing. For slower or faster swings, open the effect and change **Low** and **High** of the node `Strength of the trail` (10 and 60 metres a second).

**How wide a trail can be.** A trail that is wider than its tightest bend is round folds over itself there, and you see thin bright lines across it. Keep the width on the inner side smaller than the radius of that bend. In the sample the tightest bend of the tip has a radius of 0.54 m, so the trail is at most 0.5 m wide, although the blade is 0.9 m long.

## Godot

`LiberaFxEffect` has the property `active`, in the Inspector under **Animation**. True plays the effect from its start, false finishes it.

1. Turn off `autoplay` of the effect. Otherwise it also plays when the scene starts.
2. Add a key for `active` to an `AnimationPlayer`: true at the start of the range, false at its end. Set the track to **Discrete**. A *Continuous* track turns the value over halfway between two keys.
3. Set `clip_player` of the effect to this `AnimationPlayer`.

`clip_player` matters when an animation is cut off: it then never reaches the key that sets false, and without `clip_player` the effect would go on. With it, the effect finishes when the player stops, plays another animation or is removed.

For one moment instead of a range, call `play()` from a **Call Method** track.

Good to know:

- One node plays one range at a time. If the next range begins while the last one still fades, the effect starts again. Use two nodes if both must be visible.
- A paused animation, or one at speed 0 (a hit-stop), does not end the range. The effect plays on.
- An `AnimationTree` does not tell when it leaves an animation. The keys work there, but a cut animation does not finish the effect, and the reason is Unknown.
- In the editor the effect shows the time of the Animation panel, also when you move back. For this `clip_player` must be set. Your functions do not run there.
- The first picture of the effect comes one frame after its key. If another `AnimationPlayer` starts the animation, the animation itself also begins one frame late. At 30 frames a second, a very short range can lose its beginning.

### Your own end

Extend the node with a script. Return true when the script has ended the effect itself; otherwise the effect finishes.

```gdscript
extends LiberaFxEffect

func _clip_ending(reason: int, progress: float) -> bool:
	if reason == CLIP_END_INTERRUPTED:
		send_signal("Cancelled") # an Input Signal of the effect: it shows its own ending
		return true
	return false
```

To remove the effect at once, call `stop()` there and return true.

A script elsewhere can connect to the signal `clip_ended(reason, progress)`, which comes after the end.

## Unity

### Timeline

You need the package **Timeline** (`com.unity.timeline`) in the project.

1. Add a **Libera Effect Track** to the Timeline and bind it to the `LiberaFxEffect` of the scene.
2. Turn off `Play On Enable` of this effect. Otherwise it also plays when the scene starts.
3. Add a clip to the track. Its start and end are the range.

| Setting of the clip | Meaning |
| --- | --- |
| **Package** | The effect to play. Empty: the one of the bound component. |
| **Remove At Once** | At the end of the clip nothing of the effect is left. Off: it finishes. |

A paused Timeline pauses the effect. At speed 0 (a hit-stop) the clip does not end, and the effect plays on. Outside Play Mode the effect shows the time of the Timeline window, also when you move back.

Timeline never gives the reason Blending Out: its clips of this track do not fade.

For your own end, write a clip of your own and add it to the same track:

```csharp
using LiberaFx.Unity;
using LiberaFx.Unity.Timeline;

public sealed class CancelledClip : LiberaFxEffectClip
{
    protected override bool OnEffectEnding(LiberaFxEffect effect, LiberaFxClipEnd end)
    {
        if (end.Reason != LiberaFxClipEndReason.Interrupted) return false;
        effect.SendSignal("Cancelled"); // an Input Signal of the effect: it shows its own ending
        return true; // this function has ended the effect itself
    }
}
```

`OnEffectStarted` is called right after the effect has started.

### Animation Events

An Animation Event can call `Play` and `Finish` of a `LiberaFxEffect` on the animated object. An event at the end of the range does not come when the animation is cut off. Use a Timeline when that can happen, or call `Finish` from your own script.

## Unreal Engine

Add a notify to an Animation Sequence or a Montage:

| Notify | Does |
| --- | --- |
| **Libera Effect** | Plays an effect at one moment. The effect ends by itself. |
| **Libera Effect (Timed)** (a notify state) | Plays an effect on a range and finishes it at the end. |

| Setting | Meaning |
| --- | --- |
| **Package** | The effect. |
| **Socket** | The bone or socket where it plays. None: the mesh itself. A socket that the mesh does not have gives one warning, and nothing plays. |
| **Attached** | The effect follows the socket. Off: it stays where it began. |
| **Location**, **Rotation**, **Scale** | The place relative to the socket. |
| **Remove at Once at the End** (Timed) | At the end of the range nothing of the effect is left. Off: it finishes. |

In the animation editor the effects show the time of the timeline, also when you move it by hand or go back.

Each play gets a component of its own, which is removed when the effect is over. An effect that never ends by itself stays with **Libera Effect**, so use the timed one for it.

On a dedicated server the notify plays too. To leave it out there, turn off **Trigger on Dedicated Server** of the notify.

### Your own end

Make a Blueprint of **Libera Effect (Timed)** and override **On Effect Ending**. It gets the effect and the end: **Reason**, **Progress**, **Animation**, **Montage**, and whether another montage of the same group plays now (**Replaced**, **Replaced By**). For example, when **Reason** is *Interrupted*, call **Send Signal** with `Cancelled` on the effect and return true; in all other cases return false.

**On Effect Spawned** is called right after the effect has started. What you set there counts from the next step of the effect on. All characters share one notify object, so keep nothing in it; keep it in the character.

Good to know:

- When the same montage is played again inside the range, the old effect hears Interrupted and a new one begins.
- When a section loops and the range is shorter than the section, each round begins and ends. A range over the whole section goes on through all rounds.
- A play rate of 0 keeps the effect running.
- An animation that is not in a montage tells less, so Unknown comes more often there.

### Sequencer

1. Add the actor with the **Libera Effect** component to the Level Sequence and turn off **Auto Play** of the component. Otherwise it also plays when the level starts.
2. On the actor or the component, choose **+ Track > Libera Effect**. The track begins with one section of 2 seconds.
3. Drag the ends of the section to the range you want. **+ Section** adds more.

The section has one setting, **Remove at Once at the End**, as above. When the sequence pauses, the effect pauses. In the editor, the effect shows the time of the Sequencer window, also when you move back.

Sequencer can also play the notifies of an animation. If one section repeats its animation, the engine leaves out the notifies in the frame in which the animation starts again. If you have a notify there, such as a step at time 0, use one section for each round. The sample does this for the walk.

For your own end, make a Blueprint of **Libera Effect Section** and override **On Effect Ending**, as with the notify. Your class then appears under **+ Section**. The functions run in the game, not while you scrub in the editor. Sequencer never gives Blending Out. When the actor itself is destroyed, the effect goes with it and the function is not called.

## Next steps

- [Game I/O](game-io.md): Signals and values between the game and the effect
- [Signals and lifecycle](signals-and-lifecycle.md): give an effect its own ending
- [Effects in UI and 2D games](view-place.md)
