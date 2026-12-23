---
title: Emit without new effects
---

[Home](index.md) · [Game I/O](game-io.md) · [Signals and lifecycle](signals-and-lifecycle.md)

# Emit without new effects

> **For:** game programmers and effect artists who play an effect for every hit, shot or attack. You do not need to know LIBERA FX to follow this page.

In many engines, playing an effect means creating it: every hit spawns a new effect component, and creating one costs time on the frame it happens (a hitch when many fire at once). In LIBERA FX creating an effect and emitting particles are two separate things. **Create the effect once, ahead of time, and make it emit with signals.** The effect can take time to create; it never does so while the game is busy.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## The launcher pattern {#launcher}

A *launcher* is an effect that sits in the level, idle and cheap, and emits whenever the game sends it a signal.

1. **Place the effect once**, when the level or the actor that owns it is created (or take it from a prepared pool: [Prepare playback](engine-integration.md#prepared-playback)).
2. **Turn End automatically when idle off.** Click empty space in the root Effect Graph; in the inspector's **Effect lifetime** card, clear **End automatically when idle**. Without this, the effect ends as soon as nothing is alive, and the next signal finds no effect. With it off, the effect stays even when all its particles and instances are gone, and keeps taking signals until the game calls **Stop** or **Finish**. The root page shows such an effect with the badge **Waits for signals (no auto end)** on its Effect card.
3. **Add an Input Signal with a Value Type** for each thing that can happen, for example `HitFire` with Value Type **World Position** ([Signals with a value](game-io.md#signal-values)).
4. **Put what one firing shows in a Spawnable Group.** Wire the signal's **Then** to the group's **Spawn**, and its **Value** to a **Spawn Input** of the group. Inside the group, use that Spawn Input where the particles start (for example as the emitter position). Every firing then starts its own instance with its own position, even several in one frame.
5. **From the game, fire the signal** with the hit's position: Unity `SendSignal("HitFire", hit.point)`, Unreal **Send Signal Location**, Godot `send_signal("HitFire", position)`.

The effect never ends by itself; remove it with **Stop** when its owner goes away.

## Examples {#examples}

### Hits with every element in one effect

Open the **ElementHits** sample. It has three signals, `HitFire`, `HitIce` and `HitThunder`, each with a World Position value, and one Spawnable Group per element with its own look: a burst of fire, a star of ice, a cross of light. One effect holds every element: the game fires the signal of the element that hit. The sample shows the steps above, End automatically when idle off included.

### Flamethrower

A flamethrower is one effect on the weapon. Wire the weapon's transform to the effect (Owner Matrix) and keep the flame's CPU or GPU particles at the root with an emission rate driven by an Input Property (`Firing`, 0 or 1). The game sets the property while the trigger is held; there is nothing to create per shot. For projectiles that live on after they leave the nozzle, give each burst its own Spawnable instance through a valued signal, as for hits.

### Bullet hell

When the game owns hundreds of bullets (it moves them and tests collisions), do not fire a signal per bullet. Send their positions to the effect as **points** every frame and let one particle follow each point. Open the **BulletHell** sample:

* The Attribute Graph has an **External Points** source on the slot `Bullets`, published as a Point Set.
* One CPU Particle system with a capacity of 2048 keeps its particles alive. In Update, particle *n* reads point *n − 1* (**Point Set Sample**, index = Particle ID − 1) and moves there; a particle past **Point Set Count** shrinks to size 0.
* The game sends the bullets' world positions each frame: Unity `SetPointSetPoints("Bullets", positions)`, Unreal **Set Point Set Points**, Godot `set_point_set_points("Bullets", positions, colors)` ([Points from the game](point-sets.md#points-from-the-game)).

One effect and one draw then carry every bullet. Signals with a value are for events the effect owns (a muzzle flash, an impact); points are for objects the game owns.

### Enemy-specific moves

Do not spawn an effect when an enemy starts a move. When the enemy is created, create its effect too, with one Spawnable Group per move and one signal per move (`Slash`, `Roar`, `Charge`). The move's animation fires the signal at the right time, with a position or a transform as its value. The effect lives as long as the enemy and is stopped with it.

## What it costs {#costs}

Timings are CPU time per frame in a steady state, from the native test `liberafx_emit_pattern_tests --timings` (one Windows desktop, Release build, no worker threads). They show proportions, not a promise for your hardware.

| Case | ms per frame |
| --- | --- |
| 100 waiting launchers, nothing alive | 0.08 |
| 1000 waiting launchers, nothing alive | 0.86 |
| 4 hits a frame, one launcher (≈140 live instances, a small hit of 48 sparks each) | 0.43 |
| 4 hits a frame, one prepared effect per hit (≈140 live effects) | 0.57 |
| 16 hits a frame, one launcher (≈560 live instances, ≈20,000 sparks) | 2.1 |
| 16 hits a frame, one prepared effect per hit (≈560 live effects) | 3.1 |
| BulletHell, 2048 bullets sent every frame | 0.27 |

With the game's threads, a launcher's hits advance in groups on them (#264, results identical): 16 hits a frame drop from
1.7 to 1.0 ms per frame on 8 threads, 64 hits (≈80,000 sparks) from 11.6 to 5.6 ms (`liberafx_instance_group_tests
--timings`). Effects at different time scales are not split apart: per spark they cost the same as at one speed.

A waiting launcher costs under a microsecond a frame in the runtime. While hits play, a launcher costs less than the same hits as separate effects, and it allocates nothing when a hit happens: an ended hit's particle storage is reset and used by the next one. Most of the time goes into the sparks themselves.

In the engines the frame also pays for each component's own work (its transform and camera, the hand-off to the renderer). 1000 waiting launchers in one scene, measured by each engine's test (`emit_idle_smoke`, `LiberaEmitIdleVerification`, `Libera.Runtime.EmitIdle`), cost about 4 ms per frame in Godot 4.8, 5 ms in Unity 6.3 and 3 ms in Unreal 5.9: for hundreds of waiting launchers, prefer fewer launchers with more variants each.

## Limits {#limits}

* **Signal firings with a value per frame.** An effect accepts 256 firings with a value each frame (root and instance signals together). Raise it in the platform profile with `signalValuesPerFrame` (1 to 65536; [Quality and platform limits](scalability.md)): firings are not queued, so a larger number costs no memory. A firing over the limit returns *QueueRejected*, runs nothing, is counted (`signalValueRejects` in the statistics) and the engine logs one warning; in the live preview LIBERA FX shows the count as a warning too. For hundreds of objects a frame, use points as in the bullet-hell example.
* **Instances per Spawnable Group.** A group has at most **Max Active Per Template** running instances in one effect (4096; the component's setting or the profile's `maxActivePerTemplate` can make it lower). A spawn past it is left out: that instance does not exist, nothing waits for it and none of its Signals fire. Everything else goes on, and the statistics count it (`groupInstanceRejects`). The usual causes are a group that never ends and is spawned again and again (give it a **Life Time**), a life that is long for the rate at which it is spawned, groups inside groups (10 that each start 10 that each start 10 make 1000), and a game that sends a Signal every frame. Each running instance costs memory and time, a group with CPU particles far more than one without, so set a lower limit on platforms that need one ([its settings and the warning](scalability.md#group-limits)).
* **Where an instance is.** Every Spawnable Group has an **Instance Matrix** pin. Each instance's level of detail distance, draw-order point and bounds centre come from the matrix wired there: wire the hit's position (through a Transform) for a hit, Owner Matrix for a piece that stays with the owner. A pin left unconnected is identity, the effect's world origin, so an instance far from the origin whose pin is empty is measured at the wrong place. Inside the group, the **Instance Matrix** node reads the same matrix (Capture at spawn by default, or Live).

## Next steps

* [Game I/O](game-io.md): signals, values and the engine calls.
* [Signals and lifecycle](signals-and-lifecycle.md): how an effect ends, and End automatically when idle.
* [Graph Groups and Spawnable Groups](groups.md): Spawn Inputs and instances.
* [Limits and costs](limits-and-costs.md): every limit and counter.
