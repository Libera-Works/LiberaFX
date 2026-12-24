---
title: Make your first fire
---

[Home](index.md) · [Build your first fountain](first-fountain.md) · [CPU particles](cpu-particles.md)

# Make your first fire

> **For:** anyone who has made [the fountain](first-fountain.md) and wants a fire next. You need no texture and no code: this page gives you numbers to start from.

A fire is three simple particle systems on top of each other: **flames**, **sparks** and **smoke**. Each has a few numbers that make it what it is. Start with the numbers below, look at the result, and change one at a time.

## Look at the finished one

Open `Assets/Samples/ReferenceFire.lfxproj`, save it under another name and play it. It has the three layers *Flames*, *Embers* (the sparks) and *Smoke above the fire*, and a fourth one, *Flame body*: one standing sprite that fills the middle. Press **Solo** or **Mute** of a layer in the **Outliner** to see it alone, or the others without it.

## Numbers to start from {#numbers}

These are the numbers of the sample, for a fire about 1.5 m high. Lengths are in metres, times in seconds.

| | Flames | Sparks | Smoke |
| --- | --- | --- | --- |
| **How many** (Emitter Rate) | 11 a second | 12 a second | 7 a second |
| **Life** | 0.6 to 1.1 | 1.2 to 2 | 2 to 3 |
| **Alive at once** (rate × life) | about 9 | about 19 | about 18 |
| **Born on** | a circle of radius 0.22, at height 0.62 | a circle of radius 0.3, near the ground | a circle of radius 0.15, at height 1.7 |
| **Speed upwards** | 0.5 ± 0.25 | 2.2 ± 0.6 | 1 ± 0.2 |
| **Speed sideways** | ± 0.05 | ± 0.5 | ± 0.15 |
| **Acceleration** | 2.8 upwards | 0.3 upwards | none |
| **Drag** | none | 0.3 | 0.2 |
| **Noise Force**: Strength / Frequency / Flow Speed | 1.2 / 1.4 / 0.8 | 4 / 1 / 0.5 | 0.8 / 0.7 / 0.3 |
| **Size** | 0.6 wide, 1.1 high, ± 25 % | 0.03 | 0.9, ± 20 % |
| **Size over the life** | from 1 to 0.3 times | stays | from 0.7 to 1.9 times |
| **Colour** | from the material: yellow inside, red at the edge | (4, 1.6, 0.4) to (2, 0.4, 0.05): above 1, so it glows | (0.45, 0.42, 0.4) to (0.8, 0.8, 0.8) |
| **Opacity** | fades in during the first 30 % | full, fades out in the last 30 % | up to 0.5 after a quarter of the life, 0.3 at the end |
| **Blending** of the material | Additive | Additive | Alpha |

Why these numbers look like fire:

- **Flames speed up and shrink.** They start slowly, are pulled upwards, and get smaller. That makes the fire wide at its foot and pointed at its top.
- **Sparks are few, small and bright.** They are much faster than the flames, and a strong noise bends their way.
- **Smoke is slow and grows.** It starts above the flames and lives longest. It never reaches full opacity, so one still sees through it.

## Where the numbers go {#wiring}

**How many** is on the **Emission** card. Everything a spark has when it is born belongs in **Spawn**, everything that happens to it later in **Update**.

[![Spawn of the layer Flames: a point on the circle, the start velocity, and Initialize Particle, wired to Spawn output](images/editor/first-fire-spawn-en.png)](images/editor/first-fire-spawn-en.png)

In **Spawn**, **Emit from Shape** gives the place, a **Random Vector3** and an addition give the velocity, and **Initialize Particle** gives life, size and colour. All of them end at **Spawn output**.

[![Update of the layer Flames: Drag, Noise Force, Integrate Motion, Size over Life and Color over Life, wired to Update output](images/editor/first-fire-update-en.png)](images/editor/first-fire-update-en.png)

In **Update**, the velocity goes through **Drag** and **Noise Force** into **Integrate Motion**, which also takes the acceleration. **Size over Life** and **Color over Life** set the look. All of them end at **Update output**. The settings of a module are in the Inspector when you select it.

## Build it yourself

1. Add a **CPU Particle** and name it *Flames*. Set the rate on **Emission → Edit Graph → Emitter Rate**.
2. Wire **Spawn** and **Update** as in the pictures, with the numbers of the column *Flames*.
3. Give it a material: copy *Flames material* from the sample, or wire a round **Procedural Texture** into a **Procedural Material** with **Additive** blending.
4. Play. Change the rate and the size until the flames touch each other but do not become one white spot.
5. Copy the particle twice for sparks and smoke, and change the numbers. Smoke needs a material of its own with **Alpha** blending.
6. Wire **Owner Matrix** to the **Emitter Matrix** of all three, so that the fire stands where the game plays it.

Draw the smoke behind the flames, or it makes them grey: see [Draw order](draw-order.md).

## A fire that already burns {#warmup}

When the effect starts, there is no smoke yet: the first puff needs 2 to 3 seconds to rise. For a campfire that burns when the player arrives, set the **Effect Warmup**: click empty space on the root and give it **3** seconds in the Inspector. The effect then starts as if it had already played for 3 seconds.

Choose a time as long as the longest **Life**: after that, as many particles die as are born, and more warmup changes nothing. All of it is computed in the first frame, so do not make it longer than needed. For a fire that is lit in front of the player, leave it at 0. [What the warmup does and does not do](time-and-determinism.md#effect-warmup).

## Let an AI do it

An [AI client](mcp-guide.md) can append this fire with the tool `libera_create_particle_sample` and the style `ReferenceFire`, and set several of the numbers in one step with `libera_graph_apply_plan`. Ask, for example: "Add the reference fire, make it half as high, and give it twice as many sparks."

## If it does not look like fire

| You see | Change |
| --- | --- |
| Single balls instead of a flame | More flames a second, or larger ones |
| One white spot | Fewer flames, or a darker colour: Additive adds them all up |
| A column instead of a flame | A smaller end size, and more acceleration instead of more speed |
| Smoke like cotton wool | Less opacity, and a larger end size |
| Sparks like rain | Fewer, smaller, and more **Strength** in the Noise Force |

## Next steps

- [Make a flame from a glow](simple-flame.md), for a torch or a candle out of one small material.
- [Draw a flame with nodes](flame-picture.md), for one large flame with a shape of its own.
- [Make a fire breath and a lightning strike](breath-and-lightning.md).
- [All stages of a CPU particle](cpu-particles.md).
