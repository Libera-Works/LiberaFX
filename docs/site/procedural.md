---
title: Procedural
---

[Home](index.md) · [Procedural Resources](procedural-resources.md) · [All kinds of noise](noises.md) · [Draw a flame with nodes](flame-picture.md)

# Procedural

> **For:** effect artists. How to make models, pictures and materials with nodes, and what you see when you change the settings.

**Procedural** means that you make a model or a picture by steps. Think of a recipe: you do not keep the finished dish, you write down "mix, roll out, bake". Change an ingredient or the time, and you have another dish at once. In the same way one number changes how a flame flickers or how wide a tornado is.

![How the picture of a flame is made: a soft shape gets noise, is bent, and its rim begins to glow, in eight steps](images/flame-picture-steps.png)

A soft shape gets some noise, is bent upward, and takes its colours at the end: a flame (sample `DarkFlame`, [how it is made](flame-picture.md)).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Which one do I need? {#which}

| I want… | Use |
| --- | --- |
| a petal that bends, a band that twists, a skin that waves | [Change a shape](#deform) |
| petals in a ring, thorns on a surface | [Array and Copy to Points](#repeat) |
| a tornado, a tentacle, a neon tube, a vine that grows | [Sweep](#sweep) |
| a shock wave ring, a dome, a shield, a vase | [Revolve](#revolve) |
| a plate, a sign, a star, a ring from lines you draw | [Fill](#fill) |
| clouds, smoke, spots | [Noise](#noise) |
| tongues of fire, shimmer, ripples | [Displace](#displace) |
| the colours of fire or poison on a grey picture | [ColorRamp](#color-ramp) |
| something that glows, is transparent, or has a hard edge | [Blend](#blend) |
| only the rim of a shield or a bubble to glow | [Fresnel](#fresnel) |
| light and shadow that you paint yourself, in clear tones | [Surface Normal](#surface-normal) |
| bumps that are painted, not modelled | [The Normal slot](#normal-slot) |
| a pattern that grows by itself: frost, spots, cracks | [Repeat and Last Picture](#repeat-picture) |
| snow crystals, each one different | [Snow crystals](#snow-crystals) |
| fine details that do not glitter when they get small | [Pixel Size](#pixel-size) |
| no hard line where smoke meets the ground | [Depth Fade](#soft) |

## Make one and use it {#use}

1. **Choose what to make.** Put a **Procedural Model** (a shape), a **Procedural Texture** (a picture) or a **Procedural Material** (the look of a surface) into the Effect Graph, and double-click it.
2. **Add steps.** Right-click and add cards from top to bottom. Each card can show its own result.
3. **Connect it.** A texture goes into a material; materials and models go into the pins of a renderer.
4. **Play it.** Put it on particles, or place a single one with [Direct Draw](direct-draw.md).

**Tip:** you can switch between **Stack** and **Nodes**. Stack is quick for steps in a row; Nodes is clearer when the steps branch.

More: [Create and connect resources](procedural-resources.md#create-and-connect-resources) · [Stack and Nodes](procedural-resources.md#stack-and-nodes)

## Make a model {#models}

### Change a shape: Bend, Twist, Noise {#deform}

Start with a **Shape** such as a sphere, a plane or a leaf, and put changes below it.

**Use it for:** petals that open, a twisted band of light, a trembling ball of energy.

| Setting | Small | Large |
| --- | --- | --- |
| **Angle** (Bend) | It lies open and flat | It closes like a bud |
| **Amplitude** (Noise) | At 0 the shape stays as it is | It leans and sways far |
| **Frequency** (Noise) | The whole shape bends slowly | A rough, ragged surface |

**Tip:** give it a **Speed**, and the shape keeps moving by itself. If a bend shows corners, give the Shape more segments.

More: [Build a model from several shapes](procedural-resources.md#merge-and-copy-to-points)

### Array and Copy to Points {#repeat}

Make many out of one. **Array** puts copies in a row or a ring; **Copy to Points** puts them onto another shape.

**Use it for:** flowers, ornaments of a magic circle, ice thorns, scales.

| Setting | Small | Large |
| --- | --- | --- |
| **Count** (Array) | You see each one by itself | They overlap without a gap |
| The difference between **Scale from** and **Scale to** (Copy to Points) | All have one size | Large and small are mixed, which looks natural |

**Tip:** put petals in a ring, and copy that flower to the points of a sphere: a bouquet. Sample: `DirectPetals`

More: [Copy to Points](procedural-resources.md#merge-and-copy-to-points)

### Sweep {#sweep}

Moves a section along a path and makes a tube or a band of it.

**Use it for:** tornadoes, tentacles, neon letters, vines that grow.

| Setting | Small | Large |
| --- | --- | --- |
| **Radius** | A thin string | A thick tube |
| **Segments**, **Sides** | It has corners, like folded paper | It is smooth |
| **End** | Near 0 you see only the root | At 1 you see all of it |

**Tip:** move **End** from 0 to 1 over time, and it grows. A curve along the path makes it thicker or thinner from place to place. Samples: `DirectTornado`, `DirectVine`

More: [Sweep](procedural-resources.md#sweep)

### Revolve {#revolve}

Turns a line around the up axis and makes a skin of it.

**Use it for:** shock wave rings, domes, shields, vases.

| Setting | Small | Large |
| --- | --- | --- |
| **Radius** | A thin column | A wide dome |
| **Segments around** | It has corners, like a cut gem | It is round |
| **Angle** | A slice | At 360 it is closed |

**Tip:** choose the profile **Flat** and let its curve rise and fall: the ring gets a crest, like a wave. Sample: `DirectDomeBurst`

More: [Revolve](procedural-resources.md#revolve)

### Fill {#fill}

Makes a flat surface inside closed lines. A line inside another can be a hole.

**Use it for:** signs, plates, stars, flat rings, pieces that break off.

| Setting | Small | Large |
| --- | --- | --- |
| **Precision** | The edge follows the line closely, with more points | The edge gets corners |
| **Distance** (with **Inner points**) | A fine net that bends well | A coarse net |

**Tip:** put **Solidify** after it, and the plate gets thickness.

More: [Fill](procedural-resources.md#fill)

## Make pictures and materials {#pictures}

### Noise {#noise}

A random pattern in which everything still flows together. Smoke, fire and water begin here.

**Use it for:** clouds, smoke, fire, edges that dissolve, cracks.

| Setting | Small | Large |
| --- | --- | --- |
| **Scale** | A few large, calm shapes | Many small ones, close together |
| **Octaves** | Smooth, blurred shapes | Fine, frayed detail on top of the large shapes |

| 1 | 3 | 7 |
| --- | --- | --- |
| ![Noise with 1 octave: blurred](images/editor/noise-value-octaves-1.png){: width="192"} | ![Noise with 3 octaves](images/editor/noise-value-octaves-3.png){: width="192"} | ![Noise with 7 octaves: fine, frayed detail](images/editor/noise-value-octaves-7.png){: width="192"} |

Only the number of octaves is different here.

**Tip:** the left edge meets the right one, so it can flow for ever without a seam. If you cannot decide on a kind, begin with **Presets**.

More: [All kinds of noise](noises.md) · [Make a noise](procedural-resources.md#noise)

### Displace {#displace}

Shifts a picture by the brightness of another one.

**Use it for:** tongues of fire, heat haze, ink that bleeds.

| Setting | Small | Large |
| --- | --- | --- |
| **Strength** | The shape stays and trembles a little | The shape is torn, and pieces fly off |

**Tip:** shift a soft shape by a noise that flows upward, and you have a flame. With too much, nobody can see the shape any more.

More: [Colours, curves and displacement](procedural-resources.md#shape-a-picture)

### ColorRamp {#color-ramp}

Says which colour each brightness gets, from dark to light.

**Use it for:** fire, poison, ice, flat colours as in a comic.

| Between the keys | What you see |
| --- | --- |
| **Smooth**, **Linear** | The colours flow into each other |
| **Step** | The colours have hard borders: a toon look |

**Tip:** bring only the bright end close to white, and the core looks hot. One and the same flame can look quite different with other colours (samples `DarkFlame` and `ToonFlame`).

More: [Colours, curves and displacement](procedural-resources.md#shape-a-picture)

### Blend {#blend}

Chooses how the picture mixes with what is behind it.

| **Blend** | What you see | Good for |
| --- | --- | --- |
| **Alpha** | The colour lies on top, and thin places let you see through | Smoke, dust, spray |
| **Additive** | It gets brighter where it overlaps; black is invisible | Sparks, magic, beams |
| **Opaque** | You cannot see through it | Debris, stones |
| **Masked** | Either solid or nothing, with a sharp edge | Toon flames, torn cloth |

For Masked, a small **Cutoff** leaves a full shape, and a large one eats it away until it is thin.

**Tip:** Additive is hard to see in front of a bright sky. For a light in daytime, put a strong colour with Alpha under it.

More: [Blending](procedural-resources.md#blending)

### Fresnel {#fresnel}

Lights only the rim of a model, where its surface turns away from you.

**Use it for:** shields, bubbles, ghosts, balls of energy.

| Setting | Small | Large |
| --- | --- | --- |
| **Exponent** | The light reaches far inward | A thin line at the rim |

**Tip:** use it on round models. A flat picture that faces the camera has no rim, so nothing glows.

More: [Light the rim of a surface](procedural-resources.md#fresnel)

### Surface Normal {#surface-normal}

Tells for each pixel in which direction the surface looks, as three numbers from -1 to 1.

**Use it for:** toon smoke with a light and a dark side, a rock that is lit from above, snow on everything that looks up.

| Space | X | Y | Z | Use it for |
| --- | --- | --- | --- | --- |
| **World** | Right | Up | Forward | Light and snow: they stay where they are when the camera moves |
| **Camera** | Right in the picture | Up in the picture | Towards you, the viewer | A light rim on one side, shine that follows the eye, bending what lies behind |

For light, connect it to a **Dot** with the direction to your light, and the result to a **Color Ramp**: 1 looks at the light, 0 is seen from the side by it, -1 looks away. A ramp with hard steps gives the clear tones of a drawing.

**Tip:** when the model turns, its light side stays where the light is. Like Fresnel, it needs a round model. With **Camera**, each view has its own directions: both halves of a split screen are right. In a shadow, the light is the viewer.

### The Normal slot {#normal-slot}

Bends the direction in which the surface seems to look, without more triangles. The slot is the input **Normal** on the **Image Result** of a Procedural Material.

**Use it for:** lumps on a round puff of smoke, grain on a stone, waves on a shield, light on a flat picture.

| Normal is | What to connect | Use it for |
| --- | --- | --- |
| **Picture** | A **Normal Map** node, or a Texture Sample of a normal picture | Bumps that are fixed to the surface |
| **World direction** | A direction that you calculate, X right, Y up, Z forward, each from -1 to 1 | A surface that looks where you want, and metaballs |

LIBERA's materials know no light, so the slot alone changes nothing that you see. **Fresnel** and **Surface Normal** look at it: build the light from them. Their setting **Normal** chooses what they see, **After bending** or the **Surface itself**.

**There are two normals.** The slot changes the look only. Particles that leave the model follow the model's own normals. To make them follow the bumps too, put the bumps into the model, with a Noise or Wave modifier.

**Tip:** a node that feeds the slot sees the surface's own normal, and its card says so. Bumps look the same from both sides of a surface.

**Limits:**

- Metaballs have no UV, so a Picture does nothing on them, and the list of problems says so. World direction works.
- A Transform UV that turns the picture does not turn the direction of its bumps.
- A normal picture must have X in red, Y in green and Z in blue, with green towards V = 1. That is what Normal Map makes.
- A Normal Map calculates its height four times. Put a heavy height into a Procedural Texture.

### Repeat and Last Picture {#repeat-picture}

Runs the graph of a Procedural Texture again and again. Each step looks at the picture of the step before, so a pattern grows out of a simple rule.

**Use it for:** frost and ice, spots that spread, mazes, the game of life.

Turn on **Repeat** on the **Image Result** of the texture. Two inputs appear, and the node **Last Picture** has something to read.

| Input of the Result | What to connect |
| --- | --- |
| **Start** | The picture before the first step |
| **Next** | One step: what each cell becomes. It reads the step before with Last Picture |
| **Color** | What you see at the end. Here Last Picture is the finished picture |

| Setting | Meaning |
| --- | --- |
| **Steps** | How often Next runs. It ends early when nothing changes any more |
| **Cells** | How fine the pattern is, a side. With the six-fold mirror: from the middle to a tip |
| **Mirror** | **Six-fold** calculates a twelfth on hexagons and mirrors the rest, for ice and flowers |
| **Around the picture** | What a cell at the edge sees beside it: **The picture again**, so that it tiles, or the **Start**. With the six-fold mirror it is always the Start |
| **Pictures** | Makes several at once. The output **Number** of Last Picture tells them apart, and its input **Picture number** chooses one at the end |

In Next, each Last Picture reads one cell: its own, or the one so many **Cells right** and **Cells up**. On hexagons, up is the direction 60 degrees from right.

**Try it:** a crystal of frost.

1. Repeat on, Steps 60, Cells 80, Mirror Six-fold.
2. **Start:** a small white dot in the middle.
3. **Next:** six Last Pictures, with the cells (1, 0), (-1, 0), (0, 1), (0, -1), (1, -1) and (-1, 1). Add them: that is the number of frozen neighbours. A cell freezes when it is 1: a **Step** at 0.5 minus a **Step** at 1.5. Take the **Max** of that and a Last Picture of the cell itself, so that ice stays ice.
4. **Color:** a Last Picture.

**Tip:** the steps run when the effect is exported, and in the editor while you work. While the effect plays they cost nothing: the finished picture is part of the texture. LIBERA FX keeps finished pictures, so only a change of the steps calculates again.

**Limits:**

- Nothing in Start and Next can change while the effect plays: no Time, and no wire from the effect graph.
- At most 256 cells a side, 100,000 steps and 64 pictures. Many cells with many channels can be too large for one texture; the message then says how much Last Picture takes. The outputs X, Y, Z and W read one channel each, and only what is read is kept.
- A Procedural Material does not repeat. Read the texture in it.

### Snow crystals {#snow-crystals}

Two ready-made [groups](groups.md#where-a-group-can-be-used) in the Node List of a picture's **Nodes** view. Their rule is the one above with weather added, and every crystal becomes a different one.

**Use them for:** falling snow, ice magic, frost on a window, ornaments.

1. In a Procedural Texture, place **Snow Crystal** and wire its **Color**, **Start** and **Next** to the same pins of the Image Result.
2. On the Image Result turn on **Repeat**, with Steps 100,000, Cells 162, Mirror **Six-fold** and Pictures 4. They end by themselves when a crystal is complete. **Crystals** and **Cells** of the group are the same numbers as Pictures and Cells.
3. In a Procedural Material, place **Snow Crystal Look**, wire its **Color** to the Image Result, and the texture to **Texture 0** of the material. Blend is **Alpha**.
4. To let the crystals grow, wire **Particle Normalized Age** through a **Curve** to **Growth**.

| Setting | Small | Large |
| --- | --- | --- |
| **Changes of weather** (Snow Crystal) | Simple, clear shapes | Fine, rich detail |
| **Cells** (Snow Crystal and Result) | Ready sooner and smaller, with fewer details. 96 is enough for falling snow | Fine arms, for a crystal that fills the picture |
| **Soft dot below** (Snow Crystal Look) | Crystals stay crystals until far away, and their thin arms may glitter | They become soft dots sooner |

**Kind** makes only plates, stars or ferns; **Seed** makes other crystals. Each particle picks a crystal, a turn and a mirror image by its Particle Seed.

**Tip:** turn the crystals with **Turn**, not with the sprite: then the light stays where it is. Samples: `SnowCrystals`, `WeatherSnow`

Crystals are calculated once, on the first export: one or two seconds each with 162 cells. After that they come from the store.

### Toon Shading {#toon-shading}

A ready-made [group](groups.md#where-a-group-can-be-used) for flat tones of light and shadow with a clean edge. It looks a little towards the light: where the smoke is thicker here than there, the place is lit.

**Use it for:** toon smoke, dust, clouds and ground smoke. It is the same node for a sprite and for a [fluid](fluid.md#toon).

1. Wire how thick the smoke is at each place to **Density**: a noise, a picture, or a fluid.
2. Wire **Color** to the Image Result.
3. Set Blend of the material to **Masked** for a hard cut, or to **Alpha** for a soft one.

| Setting | Small | Large |
| --- | --- | --- |
| **Steps** | 2: light and shadow | More tones between them, up to 8 |
| **Light distance** | Thin shadows at the edges | Wide shadows, and large forms |
| **Relief** | Flat | Every small change of the thickness becomes light or shadow |
| **Cut out below** | The smoke reaches far | Only its thick middle is left |
| **Edge softness** | Hard edges | Soft edges between the tones and at the cut |

**Light angle** turns the light: 0 right, 90 above, 180 left. **Shadow color** and **Light color** are the two ends; the tones between them are mixed evenly. For tones of your own, wire **Light steps** to a [Color Ramp](#color-ramp) instead.

**On a model:** leave **Density** empty and wire your own light, 0 to 1, to **Light**: [Surface Normal](#surface-normal) and a Dot with the direction to the light.

**Cost:** it calculates the picture on Density twice. Make a large noise a texture first.

### Pixel Size {#pixel-size}

Gives how much of the picture one pixel of the screen covers: X across, Y up. 1 divided by it is the size of the picture on the screen, in pixels.

**Use it for:** details that fade before they get too small, lines that stay one pixel wide.

**Tip:** a **Smoothstep** of Pixel Size from 1/32 to 1/16 is 0 on a large sprite and 1 on a tiny one. Blend with it from the fine picture to a soft dot.

In a Procedural Texture it is the size of a pixel of that texture.

### Depth Fade {#soft}

Softens the place where a picture of smoke meets the ground or a wall.

**Use it for:** smoke along the ground, fog, flames at the feet.

| Setting | Small | Large |
| --- | --- | --- |
| **Fade distance** | You see a line where they meet | The line is gone; with too much, all of the smoke gets thin |

**Tip:** if the camera goes through the smoke, add **Camera Fade** as well. Then the pictures do not vanish suddenly before your eyes.

More: [Soften where particles meet the scene](procedural-resources.md#soft-particles)

## Together with the other domains {#together}

| Domain | Example |
| --- | --- |
| [Particle](particle.md) | Put noise smoke on particles, and let each one show another part of the noise. |
| [Attribute](attribute.md) | Emit from the surface of your model. Sweep a tube along a curve. |
| [Field](field.md) | Make a picture of a flow from a Field. |
| [Topology](topology.md) | Let a noise flow along the Ribbon that draws the joined lines. |
| [Renderer](draw.md) | Bring your model and material to the screen. |

## Next steps

- Open the sample `DarkFlame`, set the **Strength** of Tongues to 0 and to 1, and compare the flames.
- [Draw a flame with nodes](flame-picture.md), to make one flame step by step.
- [All kinds of noise](noises.md), to choose a noise by its picture.
- [Procedural Resources](procedural-resources.md), for every part and setting.
