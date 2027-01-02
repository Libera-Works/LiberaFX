---
title: Control an effect from the game
---

[Home](index.md) · [Game I/O](game-io.md) · [SDK and runtime reference](engine-integration.md)

# Control an effect from the game

> **Audience:** Game Programmers, and designers who work with Blueprints.

This page follows one effect through its life in a game: create it, give it values, play it, talk to it, end it, clean it up. The example is a hit effect with a number `Power`, a colour `Tint` and a Signal `Hit`. The names are the ones that the effect's author gave the [Game I/O nodes](game-io.md).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## One object plays one effect {#object}

| | Unity | Unreal Engine | Godot |
| --- | --- | --- | --- |
| What you place | the component `LiberaFxEffect` | the component **Libera Effect** (`ULiberaEffectComponent`), or drag the package into the level | the node `LiberaFxEffect` |
| The compiled effect (`.lfxp`) | **Package** | **Package** | **Package** |
| Play as soon as it is there | **Play On Enable** | **Auto Play** | **Autoplay** |

The effect follows its object: move the object, or attach it to a hand or a weapon ([Place the effect at its owner](engine-integration.md#place-the-effect-at-its-owner)).

## Create it while the game runs {#create}

Prepare the object once in your engine's own way: a prefab, a Blueprint actor or a scene with the effect in it. Turn the automatic play **off** when the game wants to give it values first. Then create a copy where you need it, set the values and call **Play**.

```csharp
// Unity. hitPrefab is a LiberaFxEffect in a prefab, with Play On Enable off
var fx = Instantiate(hitPrefab, point, Quaternion.identity);
fx.SetProperty("Power", 2f);
fx.SetProperty("Tint", Color.cyan);
fx.Play();

// Without a prefab, from the package: at a place in the world, and with a parent it follows that
LiberaFxEffect.Spawn(dustPackage, foot.position);
var trail = LiberaFxEffect.Spawn(trailPackage, hand.position, hand.rotation, hand);
```

```cpp
// Unreal. Attached to a component of an actor; the last argument turns Auto Play off
auto* Effect = ULiberaEffectComponent::SpawnEffectAttached(HitPackage, Mesh, TEXT("hand_r"),
    FVector::ZeroVector, FRotator::ZeroRotator, false);
Effect->SetPropertyFloat(TEXT("Power"), 2.0);
Effect->SetPropertyColor(TEXT("Tint"), FLinearColor(0, 1, 1));
Effect->Play();

// At a place in the level, here where the foot is now. It stays there
ULiberaEffectComponent::SpawnEffectAtLocation(this, DustPackage, Mesh->GetSocketLocation(TEXT("foot_l")));
```

```gdscript
# Godot. hit.tscn is a LiberaFxEffect with Autoplay off
var fx: LiberaFxEffect = preload("res://fx/hit.tscn").instantiate()
fx.set_property("Power", 2.0)
fx.set_property("Tint", Color.CYAN)
add_child(fx)
fx.global_position = point
fx.play()

# Without a scene, from the package
var dust := LiberaFxEffect.new()
dust.package = preload("res://fx/dust.lfxp")
dust.position = foot_position
add_child(dust) # it plays now, unless you set autoplay to false before
```

**In Blueprint:** **Spawn Libera Effect Attached** with **Auto Play Effect** off, then **Set Property Float**, **Bool** or **Color** for each value, then **Play**. For an effect at a place in the level, use **Spawn Libera Effect at Location** in the same way.

**Who owns it, in Unreal:** an effect from **Spawn Libera Effect at Location** belongs to the level. It plays on when the actor that made it is gone. Give it an **Owner Actor** when it must end with that actor: when the actor is destroyed, the effect ends at once. In both cases it stays at its place when the actor moves. As with every placed effect, [Owner Matrix](engine-integration.md#place-the-effect-at-its-owner) brings the place into the effect. Neither function removes the component after the effect's end, because your game may still hold it. Set **When Finished** to **Destroy** for an effect that nobody uses again.

A game with many hits need not create an object for each: [one effect can answer many Signals](emit-without-new-effects.md).

## Give it values {#values}

**Set Property** gives an Input Property its value, at any time:

- **Before Play**, the effect starts with it, so a burst at the start has it too.
- **While it plays**, the effect sees it from its next step.

The value stays with the object, also when it stops and plays again, until you call **Clear Property**. Then the start value counts again.

The **start value** is what the designer chose: the Initial value of the effect, or [another one for this object](game-io.md#start-values) in the Inspector or the Details panel.

A game that keeps its own pool of objects calls **Clear Properties** when it puts one back. Otherwise the next user meets the values of the last one.

```csharp
// Unity
fx.SetProperty("Power", 5f);
fx.ClearProperty("Power"); // back to the start value
```

```cpp
// Unreal. In Blueprint: Set Property Float, Clear Property
Effect->SetPropertyFloat(TEXT("Power"), 5.0);
Effect->ClearProperty(TEXT("Power"));
```

```gdscript
# Godot
fx.set_property("Power", 5.0)
fx.clear_property("Power")
```

## Tell it something, and hear from it {#signals}

A **Signal** says that something happened. Send it while the effect plays; before Play nobody is there to hear it.

```csharp
// Unity
fx.BindSignal("Landed", e => audioSource.Play()); // from the effect
fx.SendSignal("Hit", hit.point);                  // to the effect, with a place in the world
```

```cpp
// Unreal. In Blueprint: Bind Signal, Send Signal Location
FLiberaSignalHandler Handler;
Handler.BindUFunction(this, TEXT("OnLanded")); // UFUNCTION() void OnLanded(const FLiberaGameIoEvent& Event);
Effect->BindSignal(TEXT("Landed"), Handler);
Effect->SendSignalLocation(TEXT("Hit"), HitResult.ImpactPoint);
```

```gdscript
# Godot
fx.bind_signal("Landed", func(_event): $Sound.play())
fx.send_signal("Hit", hit_position)
```

In Godot, `send_signal` speaks to the effect. It is not Godot's own `emit_signal`.

What the effect answers comes with its next frame, never inside your call. All the calls, with values of every type, are in [Game I/O](game-io.md#call-from-the-engine).

## Play, pause and end {#play-and-end}

| You want | Unity | Unreal Engine | Godot |
| --- | --- | --- | --- |
| Start it. If it plays already, nothing happens | `Play()` | **Play** | `play()` |
| Start it again from the beginning | `Restart()` | **Restart** | `restart()` |
| Hold it and go on | `Pause()`, `Resume()` | **Set Paused** | `paused = true`, `paused = false` |
| Slower or faster | `TimeScale = 0.5` | **Set Time Scale** | `time_scale = 0.5` |
| No more of it: what is there runs out | `Finish()` | **Finish** | `finish()` |
| The same, but gone after 2 seconds at the latest | `Finish(2f)` | **Finish**, Seconds 2 | `finish(2.0)` |
| Gone at once | `Stop()` | **Stop** | `stop()` |
| The effect has an end of its own, such as an explosion | `Stop("Explode")` | **Stop**, Signal Name `Explode` | `stop("Explode")` |

Which end is right: [Finish and Stop](signals-and-lifecycle.md#finish).

## Know when it is over, and clean up {#over}

The object stays when its effect is over, so that you can play it again. For a copy that you created for one hit, choose what happens then with **When Finished**, in the prefab, the Blueprint or the scene, or in code:

| When Finished | Unity | Unreal Engine | Godot |
| --- | --- | --- | --- |
| Nothing happens (the start value) | **None** | **Nothing** | **Nothing** |
| It goes out of sight, to be used again | **Disable**: the GameObject is switched off. The next Play switches it on again | **Hide**. The next Play shows it again | **Hide**. The next play shows it again |
| It is removed | **Destroy**: the GameObject | **Destroy**: the component, and a Libera Effect actor with it | **Free**: the node |

For another actor in Unreal, turn on the actor's **Auto Destroy When Finished**, or destroy it in the event below.

The game can also be told. The event **Finished** comes once for each Play, as the last thing that the effect says. In it you may play the effect again or destroy anything.

```csharp
// Unity
fx.WhenFinished = LiberaFxWhenFinished.Destroy;
fx.Finished += reason => Debug.Log(reason); // Ended, Stopped or Failed
```

```cpp
// Unreal. In Blueprint: the event On Finished of the component
Effect->WhenFinished = ELiberaWhenFinished::Destroy;
Effect->OnFinished.AddDynamic(this, &AHitSpot::OnHitOver); // UFUNCTION() void OnHitOver(ELiberaFinishReason Reason);
```

```gdscript
# Godot
fx.when_finished = LiberaFxEffect.WHEN_FINISHED_FREE
fx.finished.connect(func(reason: int): print(reason)) # REASON_ENDED, REASON_STOPPED or REASON_FAILED
```

| The reason | It means |
| --- | --- |
| **Ended** | It ran out by itself, also after Finish or a Stop with a Signal. |
| **Stopped** | By **Stop**, or by **Restart**, which ends the play before it. |
| **Failed** | It could not play. The error event says why: `Error` in Unity, **On Error** in Unreal, `failed` in Godot. |

- An effect that repeats for ever never ends by itself. Call **Finish** first.
- The event comes at the end of a frame, never inside your own call of Stop.
- An object that you destroy, or take out of the game, says nothing.
- In Godot, remove the effect's own node with `queue_free()` in the event. Godot refuses `free()` on a node that is sending a signal.

To ask instead, read the state: `State` in Unity, **Get State** in Unreal, `get_state()` in Godot. To hear about every effect in the game at once, listen to the [State Signal](game-io.md#state-signal).

## Act on many effects at once {#many}

"Hide all battle effects during the cutscene" needs no list of your own: give the effects [game tags](game-tags.md), then hide, freeze, show, stop or find them by tag. Wind, the time of day and other values that all effects share are [Global Game I/O](game-io.md#global-game-io).

For effects in an animation or a cutscene, use the [tracks and notifies](animations-and-cutscenes.md) of your engine. How detailed effects are on a weaker machine is set by [Quality and LOD](quality-lod.md).

## When nothing happens {#problems}

Most calls return a result. *Ok* (`0` in Godot) means that the call was taken.
For a wrong name or value the log also has a warning, once in each play: it names the object, the effect and the call, says what is wrong, and lists the names that the effect has. The effect plays on, and no error event comes.

| The result or the state | What to do |
| --- | --- |
| *NotReady* | The effect does not play yet: send Signals after Play. Or Play was called while the object was switched off or outside the scene: call it again once it is back. |
| *NodeNotFound* | The effect has no input of this name. Capital letters count. `GetGameIoPorts()` (Godot: `get_game_io_ports()`) lists the names; export the effect again after a rename. |
| *InvalidValueType* | The value has the wrong number of parts, for example one number for a colour. |
| *Busy* | The call came from another thread. Call from the engine's main thread. |
| The state is **Failed** | The error event and `LastError` (Godot: `failed` and `get_gpu_error()`) say why. |
| The state is **Loading** | It waits for something that is not loaded yet and then starts by itself. `LastError` names a missing library. |

## Next steps

- [Game I/O](game-io.md): how the author makes the inputs and outputs, and every call.
- [SDK and runtime reference](engine-integration.md#prepared-playback): prepare effects while the level loads.
- [Integrate into your own engine](custom-engine.md): the same operations in the C interface.
