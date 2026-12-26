---
title: Draw a flame with nodes
---

[Home](index.md) · [Procedural resources](procedural-resources.md) · [CPU particles](cpu-particles.md)

# Draw a flame with nodes

> **For:** effect artists who want fire, smoke or energy without a painted texture. You see what **Displace** does, step by step, in a finished effect.

Both samples are a **flame of darkness**, not a natural fire: magic with a dark body and a torn violet edge that gives the light. It has no yellow, and it is not hot in the middle. How to make an ordinary fire out of it is [at the end](#make-it-your-own).

Open `Assets/Samples/DarkFlame.lfxproj` or `Assets/Samples/ToonFlame.lfxproj` and play it. No image was painted for them: a Procedural Texture draws the flame while the effect plays, and sprites show it. Both flames are built in the same way. They differ in their colours, in the fineness of their noise, and at the foot: the soft one fades out, the toon one ends in short tongues. The soft one also shows its nearer small flames in front of the large one.

![The soft flame in the upper row and the toon flame in the lower row, each at four moments](images/flame-picture-looks.png)

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## What the effect is made of

| Layer | What it does |
| --- | --- |
| **Glow** | One large, faint sprite that adds light behind everything |
| **Small flames** | Small sprites that rise on a ring around its foot |
| **Flame** | One large sprite that stands still |
| **Small flames in front** | Only in the soft flame: the same small flames once more, drawn after the large one |
| **Embers** | Small sparks that rise and drift with a noise |

**Flame** shows the texture *Flame picture*. **Small flames** show a simpler one, *Small flame picture*: one noise instead of three, because the detail of the large picture would shrink to lines and specks there. When you make a flame for small sprites, use fewer **Octaves** and a smaller **Scale**.

The small picture holds four different flames, two by two. The material *Small flame material* picks one for each particle by its **Seed**. If all small flames had the same shape, they would look like stickers.

### Small flames in front of the large one {#in-front}

The engine draws the layers one after the other, so a whole layer is either behind the large flame or in front of it. The soft flame therefore has its small flames twice: *Small flames* before the large flame and *Small flames in front* after it. Both layers have the same settings, so their particles are at the same places. Each layer shows only its half: its sprite renderer asks the camera whether a particle is nearer than the large flame, and gives the others the size 0.

To change the small flames, change both layers in the same way. If you want them only behind the large flame, as in the toon flame, delete *Small flames in front* and connect the particle's **Size** directly to the output in the renderer of *Small flames*.

## How the picture is made

Double-click *Flame picture* and select its steps one after the other, with **Selected** chosen above the preview. The pictures show the soft flame after eight of them:

![Eight steps: a plain bright shape, clouds, the shape bent by the clouds, torn into tongues, frayed, a filled heart, both together, and the coloured flame](images/flame-picture-steps.png)

1. **Body** is a plain shape: bright means hot. One **Curve** of the distance from left to right minus one Curve of the height.
2. **Big clouds** is a **Noise** of the kind **fBm**. A **Scroll UV** before it lets it rise. *Fine wisps* is a second, finer one that rises twice as fast.
3. **Sway** is a **Displace**: the clouds push the body to the left and right.
4. **Tongues** is a second Displace: the fine wisps push the result up and down. This makes the flames.
5. **Frayed flame** adds the wisps and some cells (**Worley F1**) to the brightness, more towards the top. The edges tear. *Light around it* joins here with **Max**: a wider, soft body that is never as bright as the edge.
6. **Frayed heart** is a smaller body, moved in the same way.
7. **Heat** takes the brighter of 5 and 6 with **Max**. The noise can tear the edges now, but never the middle.
8. **Colours** is a **ColorRamp**. Outside there is no opacity. Then come the light, which only grows towards the edge, the bright edge, and the dark body. Edge and light are one curve, so the light belongs to the edge and shows without bloom. *Fade at the edges* makes the picture empty at the top edge, and lets the soft flame start without a line. In the toon flame, *Short tongues* is one more Displace: it bends the line at which the foot is cut. The last step, *Opacity 0 to 1*, is a **Clamp**: the smooth curves go a little above 1, and [LIBERA FX does not cut that by itself](procedural-resources.md#opacity-range).

## Use Displace well {#use-displace}

**Displace** does not move pixels to a new place. For each pixel it asks: *from where do I read the picture?* The **Map** says how far away that is.

- **The middle of the map moves nothing.** A map value of 0.5 leaves a pixel where it is, 1 reads from one side and 0 from the other. A noise around 0.5 therefore bends the picture both ways.
- **Two displacements are better than one.** A slow, large noise gives the whole flame its movement. A fast, fine one gives it tongues.
- **A mask holds the foot.** *Loose at the top* is a Curve of the height in the **Mask** input: 0 at the base, 1 at the top. The flame stands still where it burns and whips where it ends.
- **Mind the edges.** A picture is a tile: above its top edge its bottom begins again. If a Displace reads past the edge at the base, it finds the empty top, and the flame splits there. A mask of 0 at that edge prevents it. The same happens on a sprite: at its top edge the colours of the bottom row shine through. *Not to the very edge* in the material of the toon flame reads a hair less than the whole picture, so its solid foot leaves no dashes above the flame.
- **Displace the shape, then colour it.** The ColorRamp stands after all displacements, so its rim stays sharp. If you displace a coloured picture, its colours smear.

V is 0 at the top of a picture. *UV from the base* turns it over once at the start, so every curve in this sample goes from the base (0) to the tip (1).

## Make it repeat

Everything in the picture that moves comes from **Scroll UV**. It scrolls by whole turns in the **Seconds** you give: *Slow rise* makes one turn in 3 seconds and *Fast rise* one in 1.5 seconds. Noise repeats at the edge of the picture, so the flame is the same again after 3 seconds, without a jump.

If you change these times, choose them so that the longest is a multiple of the others.

## Make it your own

| To get | Change |
| --- | --- |
| Another colour | The keys of *Colours*. Keep their positions to keep the shape |
| An ordinary fire | *Colours* from red at the rim over orange to a bright yellow core, without the dark keys. Do the same in *Small flame picture*, and give **Glow** and **Embers** warm colours |
| Flat colours | Two keys close to each other in *Colours* for each hard border, as in the toon flame, and fewer **Octaves** in both noises so the edges are smooth |
| A calmer flame | A smaller **Strength** in *Tongues* |
| A wider or higher flame | The curves *Side to side* and *Thin upwards* |
| A faster flame | Half of both times in *Slow rise* and *Fast rise* |

## What it costs

The engine draws the picture anew in each frame, at 512 × 512 pixels, once for each playing effect. That needs 2 MiB of graphics memory for each. The small flame has 256 × 256 pixels (0.5 MiB) and two noise samples. The soft flame has five noise samples with up to six octaves, and the mark above the preview tells you that it is heavy. For many flames at once:

1. Lower the **Octaves** of *Big clouds* and *Fine wisps*. The toon flame has two and costs about half.
2. Set the **Resolution** to 256. That is a quarter of the pixels.
3. Play one effect with several flames instead of several effects: all sprites of a layer share one picture.

## Next steps

- [Make a flame from a glow](simple-flame.md), the same idea with half of the nodes.
- [Make a fire breath and a lightning strike](breath-and-lightning.md), for flames that fly and tear.
- [All steps for pictures, and the limits](procedural-resources.md#shape-a-picture).
- [Soften where particles meet the scene](procedural-resources.md#soft-particles), as *Flame material* does.
- [Write the particles around it](cpu-particles.md).
