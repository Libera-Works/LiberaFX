---
title: Make a hit effect
---

# Make a hit effect

Make a short burst for the moment when something is hit: it plays once and is gone after a third of a second.
Start from a template, change its colour, size, amount and time, then see what makes it play only once. No code is needed.

[Connect an engine](production-workflow.md) first: the editor itself draws no particles.

## 1. Start from the template

1. Choose **File → New from template → Simple burst (to learn with)**. The graph opens with one **Particle** card, `HitImpact`, and the material of its glow.
2. Choose **File → Save As** and name it `MyHit.lfxproj`.
3. In the transport bar, set **Preview range** to `0`–`60` without **Auto**, and play. With the loop button on, the hit comes back once a second.

![The template Simple burst in the editor](images/editor/first-hit-en.png)

## 2. Change what you see

Double-click `HitImpact` to open its Flow. Each card has **Edit Graph**; the breadcrumb leads back.

| You want | Card | Node | Value | Try |
| --- | --- | --- | --- | --- |
| More or fewer pieces | **Emission** | `Initial Burst` | Value | `96` → `30` |
| Faster or slower pieces | **Spawn** | `Outward speed` | **B** | `3, 3, 3` → `6, 6, 6` |
| Bigger pieces | **Spawn** | `Glow diameter` | Value (metres) | `0.12, 0.12` → `0.3, 0.3` |
| A longer or shorter hit | **Spawn** | `Particle lifetime` | Value (seconds) | `0.3` → `0.15` |
| Another colour | **Update** | `Tint and opacity` | R, G, B | `1.8, 1.5, 0.55` → `2, 0.35, 0.03` |

Change one value at a time and play. **Edit → Undo** brings the last one back.
A colour value above 1 glows: engines with bloom make it shine.

**Check:** with a lifetime of `0.15` the hit feels like a slap, with `0.6` like a firework. Most hits in games last 0.1 to 0.4 seconds.

## 3. Why it plays only once

Open **Emission**. `Emitter Rate` is `0`, so nothing comes out over time. `Emission Start` fires once when the effect starts,
and `Initial Burst` then makes all particles in the same moment. The effect ends by itself when the last one is gone.

To make any other particle play once, for example [the fountain](first-fountain.md), do the same: set **Particles / second** to `0`
and give `Initial Burst` a number.

## 4. Put it in the game

Choose **File → Export VFX...** and import the `.lfxp` into your engine ([Play a first effect](engine-integration.md#play-a-first-effect)).
The burst goes out from the actor or node that plays it, so place that one at the point of the hit and play it once for each hit.

## Go on

- The templates **Hit mark**, **Fire hit** and **Critical hit** are finished hit marks: a core, a light, sparks and smoke, each with its own time.
- The same menu has an explosion, a fire, a magic circle, lightning, rain and snow. In Godot, the fire and the aura need the Forward+ or Mobile renderer ([Compatibility renderer](godot-compatibility.md)).
- [Make a fire](first-fire.md), with several layers in one effect.
