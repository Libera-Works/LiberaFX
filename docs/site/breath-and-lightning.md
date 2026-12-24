---
title: Make a fire breath and a lightning strike
---

[Home](index.md) · [Procedural resources](procedural-resources.md) · [CPU particles](cpu-particles.md)

# Make a fire breath and a lightning strike

> **For:** effect artists who want fast, short-lived shapes without painted textures. You see how one baked picture serves many different flames, and how one sprite becomes a bolt that blinks and breaks.

Open one of these in `Assets/Samples` and play it:

| Sample | What it is | How it ends |
| --- | --- | --- |
| `FireBreath.lfxproj` | A stream of fire along the emitter's +Z axis | The game calls **Finish** |
| `LightningStrike.lfxproj` | One strike from the sky, 9 m high, realistic | By itself, after 1.3 s |
| `LightningStrikeToon.lfxproj` | A painted strike, violet with a soft light | By itself, after about 1 s |
| `LightningStrikeInk.lfxproj` | The same painted strike, light blue with a dark line | By itself, after about 1 s |

![Four rows with four moments each: the fire breath, the realistic strike, the violet painted strike and the light blue one with a dark line](images/breath-and-lightning-looks.png)

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

In both effects, everything that does not change is drawn once, when the effect is loaded. Only a few steps are left for each pixel while it plays.

## The fire breath

| Layer | What it does |
| --- | --- |
| **Smoke** | Black smoke that leaves the end of the stream |
| **Light** | Large, faint sprites that add light |
| **Flames** | The body: thrown out fast, then braked, larger and torn |
| **Jet** | Small, bright flames right at the mouth |
| **Embers** | Sparks that fly further than the fire |

### One noise for all flames {#one-noise}

*Flame noise* is a Procedural Texture with a single **Noise**. Nothing in it moves, so it is drawn only once. *Flame material* turns it into a flame:

1. **Own place in the noise** and **A part of the noise** pick a piece of the picture. **Particle Seed** makes it another piece for each particle, so no two flames look the same.
2. **Eaten by age** is a **Curve** of **Particle Normalized Age**. **Less its age** subtracts it. A young flame is whole; an old one has holes, then only shreds.
3. **Eaten at the rim** does the same with the distance from the middle. That takes away the square edge of the sprite.
4. **Colours** is a **ColorRamp**: much left is yellow, little left is red, nothing left is transparent.

A flame therefore does not fade out. It is torn apart, from the rim and from its thin places, as fire is. The smoke uses the same noise with other curves.

### Start and end {#breath-end}

The breath burns for as long as the game wants. Call `Finish()` to end it: nothing new leaves the mouth, the last flames burn out and the smoke follows, about one and a half seconds in all. `Stop()` would remove everything at once ([Finish and Stop](signals-and-lifecycle.md#finish)).

Fix the effect to the mouth with its +Z axis pointing out ([the axes in each engine](engine-integration.md)). Flames that are already in the air keep their way when the head turns.

The stream is made to be seen from the side or at an angle. If the camera looks exactly along it, the long flames turn into round ones.

## The lightning strikes

There are three. All stand on the place of the effect and are over by themselves: nothing repeats, so the effect ends with its last particle. In all of them the clock matters more than the shape.

**Use Seed** is off and **Random from** is **Shared (game)**, so each strike in a game is another one ([Use Seed](time-and-determinism.md#seeds)).

### The realistic strike {#bolt}

| Time | What happens |
| --- | --- |
| 0 s | A thin leader runs from the sky to the ground |
| 0.1 s | The strike: the bolt at its brightest, a flash at its foot, light on the ground, sparks |
| 0.1–0.5 s | Two more flashes; each time other branches stand on the trunk, and the trunk moves a little |
| 0.5–1.3 s | The bolt is gone; the ground smokes |

![The distances to one set of branches, and the finished strike at three moments](images/breath-and-lightning-bolt.png)

1. *Bolt path* is a Procedural Texture with one bolt in every column: how far it stands beside the middle at each height. *Bolt material* takes one column, by the particle's **Seed**. Another column is another bolt.
2. *Branches* has four sets of drawn lines in one **Distance to Lines** node. It does not store the lines but how far each pixel is from their edge. **Which branches** takes another set at each flash.
3. The light comes from this one distance: a white core, then the colour, then a haze that only gets darker. The farther out, the fewer of the sharp kinks it has, so no hard border shows.

### The painted strike in two looks {#painted}

`LightningStrikeToon` is violet with a soft light. `LightningStrikeInk` is light blue with a dark line around it. Shapes, rhythm and layers are the same. Only the material of the bolt and the colour of the light on the ground differ, and the second look has a few thin curls more.

*Bolt lines* has four drawn shapes. A strike takes one of them, or its mirror image, and keeps it to the end. It never jumps to another shape: it blinks.

**The time sheet.** *Time sheet* in the Effect Graph is a Curve with **steps**. It says which drawing is on show in each 24th of a second:

| Number | Drawing |
| --- | --- |
| 0 | Dark: nothing at all, the light on the ground included |
| 1 | A first sign |
| 2, 3, 4 | The strongest, the one in another colour, the full one |
| 5 | A little thinner |
| 6, 7, 8 | In pieces, smaller pieces, the last ones |

Each second of the Curve is one row. Rows 0 to 3 are four strikes with other pauses, and each strike picks one. Change the keys to change the rhythm. Bolt, flash and both lights read this one number, so they always blink together.

**Vanishing.** The bolt does not fade. From drawing 5 on, no place gets wider or brighter again:

![The full bolt, then three drawings of pieces that get shorter and thinner](images/breath-and-lightning-vanish.png)

*Bolt pieces* has the same lines, cut into pieces with a point at both ends. The material takes with **Min** what is inside of both, the line and the piece. A piece therefore starts exactly as wide as the line was there. The next drawings only take something off: *Thicker or thinner* and *How much of a piece is left*. If you change them, let their values only fall from 5 to 8.

### Quick flashes and players {#steady-light}

Quick flashes that fill much of the screen can cause seizures in people with photosensitive epilepsy. The painted strikes have an input for the game, **Flicker**, which is on at first. When it is off, the strike plays row 4 of the time sheet: it stays lit and only breaks into pieces at the end. Offer it in the options of your game, and turn it off where many strikes come one after another ([values from the game](game-io.md)).

### They stand on the ground {#on-the-ground}

- The bolt turns to the camera only around the vertical axis. In the Render Graph of its renderer, a **Facing** node is set to **Axis**. If it turned fully, a camera that looks down would see it tip over.
- *Light on the ground* does not turn at all: **Right** and **Up** are two fixed directions along the ground.

## Make them your own

| To get | Change |
| --- | --- |
| Other colours of the fire or the bolt | The keys of *Colours* (*Colours from left to right* in the violet strike, *From outside to inside* in the light blue one). Keep their positions to keep the shape. Give the layers *Light*, *Flash* and *Light on the ground* the same tint |
| A longer or wider stream | The random velocity *Out of the mouth* in *Flames* and *Jet*: Z is the speed, X and Y the width |
| A thinner fire | A lower rate in *Flames* |
| Flames that tear earlier | Larger values in *Eaten by age* |
| Other branches or another bolt | The lines in *Branches*, or in *Bolt lines* and *Bolt pieces* for the painted strikes |
| Another rhythm of the painted strikes | The keys of *Time sheet* |
| More or less bloom | The last key of *Colours* in *Bolt material*, or *White core* in the violet strike. Above 1 it shines in a game with bloom |
| A calmer realistic bolt | Smaller values in *How far* in *Bolt path*, but keep the 0 at the end |
| Another flicker of the realistic bolt | *Which branches* and *Flicker* together: the same times in both |
| A higher bolt | The sizes of the layer *Bolt*, and half of the height in *Its place* |

## What it costs

The pictures are drawn once, and all effects that play share them. The noise of the breath takes 512 × 512 pixels, about 2 MiB of graphics memory. The realistic strike has three pictures of this size. The painted strikes have a finer one of 1,024 × 1,024 pixels for the lines, about 8 MiB, and some smaller ones. While they play, no noise and no distance is computed; the materials only read the pictures.

For the breath, the number of pixels counts: about 60 flames are alive at a time and lie over each other. If it is too heavy near the camera, lower the rate of *Flames* first and make them a little larger. A bolt is one large sprite, mostly empty.

## Next steps

- [Draw a flame with nodes](flame-picture.md), for a flame that burns in one place.
- [All steps for pictures, and the limits](procedural-resources.md#shape-a-picture).
- [Turn sprites with the Render Graph](render-graph.md).
