---
title: Attribute
---

[Home](index.md) · [Point Set](point-sets.md) · [Particle](particle.md) · [Topology](topology.md)

# Attribute

> **For:** effect artists. How to take points from shapes and words, what you can make with them, and what you see when you change the settings.

An **Attribute** is a value that a point carries. Think of the sketch for a picture made of dots: you mark the dots on the paper, and beside each one you write "blue here" or "large here". Particles look at that sketch to know where to start and which colour to take. The set of dots is a **Point Set**; what you write beside them are the **attributes**.

![Coloured points of light scattered over a twisted, waving band](images/point-set-band.png)

The lights sit on the points of a twisted shape. When the shape waves, they wave with it (sample `GpuPointSetBand`).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Which one do I need? {#which}

| I want… | Use |
| --- | --- |
| particles from a ball, a ring or a twisted band | [Points from a shape](#shape) |
| words or a logo made of particles | [Text](#text) |
| particles that run along a curve | [Procedural Spline](#spline) |
| my own model, or points from a scanner | [Point File](#point-file) |
| particles from a character or a weapon of the game | [Engine Mesh and Skeletal Mesh](#engine-mesh) |
| another colour or glow for each point | [Point Attributes](#point-attributes) |
| particles only from the upper half, or from patches | [Point Set Weight](#weight) |

## Make one and use it {#use}

1. **Open the Attribute Graph.** On the first screen of your file, click **Edit Graph** on the **Attribute Graph** card.
2. **Place a source of points,** for example a **Procedural Model** with a sphere as its shape.
3. **Give it a name.** Connect a **Point Set Output** below it and type a **Point Set name**, for example `Ball`.
4. **Emit from it.** In the particles' **Spawn**, add **Emit from Shape** and choose `Ball`.

**Tip:** double-click the Point Set Output to see the points.

More: [The Point Set tutorial](point-sets.md)

## Choose where the points come from {#sources}

### Points from a shape: Procedural Model {#shape}

Turns a shape made in the editor into points.

**Use it for:** the skin of a shield, the ring of a magic circle, a twisted band of light.

| Which points | What you see |
| --- | --- |
| **Surface** | Scattered evenly over the whole shape |
| **Vertex** | Neat rows along the grid of the shape |
| **Inside** | The shape is filled |

**Tip:** bend, twist or move the shape, and the points follow. [Procedural](procedural.md) shows how to make shapes. Sample: `CpuMeshSurface`

More: [Emit from Shape](point-sets.md#emit-from-shape)

### Text {#text}

Turns letters into points.

**Use it for:** lights that gather into a word, letters that fall apart, neon signs.

| Setting | Small | Large |
| --- | --- | --- |
| **Spacing** | More points and letters that are easy to read; many particles | Few points, like a sign made of light bulbs |
| **Letter spacing** | The letters stand close together | They stand apart, and each one counts |

**Tip:** each point also knows the number of its letter. Use it as a delay, and the letters come one after the other. Samples: `CpuTextBurst`, `CpuTextReveal`

More: [Particles form words](point-sets.md#text)

### Procedural Spline {#spline}

A curve through points that you place. Particles start on it or run along it.

**Use it for:** a burning fuse, lights in an orbit, the course of a vine or a lightning bolt.

| **Pick** | What you see |
| --- | --- |
| **Curve sweep (over time)** | One flame runs along the curve |
| **Curve uniform (for bursts)** | Particles at equal distances on the whole curve |
| **Surface (by area)** | Particles at random places on the whole curve |

With few **Sweep seconds** the flame runs fast and leaves gaps between the particles. With many it creeps, and the particles look like one line.

**Tip:** if you see gaps behind a fast flame, emit more particles. Sample: `CpuCurveSweep`

More: [Use a curve](point-sets.md#use-a-curve)

### Point File {#point-file}

Takes the points of a model file or a scan.

**Use it for:** a figure that builds itself from particles, a scanned object that glows.

| **Points** | What you see |
| --- | --- |
| **Vertices of the file** | Points gather where the model is detailed: many in the face, few on the back |
| **Spread over the surface** | The same density everywhere, and you choose the number |

**Tip:** for a figure made of particles, spread the points. Sample: `CpuPointFile`

More: [Use the points of a file](point-sets.md#point-files)

### Engine Mesh and Skeletal Mesh {#engine-mesh}

Emits from the surface of a model or character of your game. With a Skeletal Mesh, the places follow the character's motion.

**Use it for:** a burning sword, an aura that rises from a body, an enemy that dissolves.

| Source | What you see |
| --- | --- |
| **Engine Mesh** | Particles from things that keep their shape, such as rocks and weapons |
| **Skeletal Mesh** | Particles from the skin of a body while it runs and strikes |

**Tip:** to emit only from a hand or the head, choose that part with a [Point Set Weight](#weight).

More: [Use engine meshes](point-sets.md#use-engine-meshes)

## Give the points values {#values}

### Point Attributes {#point-attributes}

Gives each point a colour, another direction (Normal) or a value of your own. A particle takes the values of the point where it is born.

**Use it for:** flames with patches of colour, particles in the colours of a picture, a glow that differs from place to place.

| Setting (Point Noise) | Small | Large |
| --- | --- | --- |
| **Frequency** | Large areas of one colour | Fine spots |

**Tip:** use **Point Texture** to take the colours of a picture. Particles from the picture of a logo then have its colours. Samples: `CpuPointAttributes`, `CpuLogoMorph`

**Tip:** wire a direction into **Normal**, and particles that fly along the Normal go that way, from the same shape. See [Send the particles another way](point-sets.md#write-the-normal). Sample: `CpuPointNormals`

More: [Colour the points](point-sets.md#colour-the-points)

### Point Set Weight {#weight}

Says how likely each point is chosen, so that particles come from a part of the shape.

**Use it for:** the upper half of a ball, patches made with a noise, one hand of a character.

| Setting | Small | Large |
| --- | --- | --- |
| **Low** and **High** at the same value | Many points are left: a wide area | Only the points with high values are left: a small area |
| The distance from **Low** to **High** | A sharp border | A soft border that gets denser step by step |

**Tip:** when the value is so high that no point is left, particles come from the whole shape. If they suddenly do, lower it.

More: [Emit from part of the shape](point-sets.md#emit-from-part-of-the-shape)

## What the points are good for {#who-uses}

| Used by | What it does |
| --- | --- |
| [Particle](particle.md) | Starts on the points, or flies to them |
| [Topology](topology.md) | Joins them with lines: rings and webs |
| [Field](field.md) | Blows a wind along a curve, or lights up what comes near the points |
| [Procedural](procedural.md) | Puts a model, such as a flower or a leaf, on each point |

## Together with the other domains {#together}

| Domain | Example |
| --- | --- |
| [Particle](particle.md) | Gather particles on the points of a word. The places where particles died are points too. |
| [Field](field.md) | A curve becomes a wind tunnel that carries particles. |
| [Topology](topology.md) | Join the points of a circle in order: a glowing ring. |
| [Constraint](constraint.md) | Join points into a chain, and let it hang and swing. |
| [Procedural](procedural.md) | Grow a stem along a curve, with a leaf on each point (sample `DirectVine`). |
| [Renderer](draw.md) | Draw joined points as a Ribbon, without particles. |

## Next steps

- Open the sample `CpuTextBurst`, set **Spacing** to 0.15, and the word looks like a sign made of light bulbs.
- [Point Set](point-sets.md), for every source of points and how to read the values.
