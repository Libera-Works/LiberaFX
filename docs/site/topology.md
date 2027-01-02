---
title: Topology
---

[Home](index.md) · [Topology Graph](particle-topology.md) · [Ribbon](ribbon-renderer.md) · [Constraint](constraint.md)

# Topology

> **For:** effect artists. What you can make with each way of joining points, when to use it, and what you see when you change its settings.

A **Topology** says which points are joined by lines. Think of the constellations: the stars are only dots, but once you decide which ones to join, you see a bear or a swan. Join the same dots in another way, and you get another figure.

![Six ways to join points: the way they went, the order of birth, from a middle, near neighbours, the shortest way, and light that passes to neighbours](images/diagrams/particle-topology-rules.png)

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Which one do I need? {#which}

| I want… | Use |
| --- | --- |
| a tail behind each flying particle, the trail of a sword | [Trail](#trail) |
| one line through all particles, a rope, a string of beads | [Chain](#chain) |
| rays from the middle to every particle | [Radial](#radial) |
| a web between particles that are close | [Spatial](#spatial) |
| a wire frame of a shape, a net that never changes its lines | [Surface Edges](#surface-edges) |
| lightning with branches, a crack that spreads | [Shortest Path](#shortest-path) |
| colour or light that passes through a swarm | [Neighbor Propagation](#propagation) |
| the rim of a disk or the shape of a letter as a line | [Point Order](#point-order) |
| a round line instead of an angular one | [Interpolate](#interpolate) |
| two of these at once, or no lines that are too long | [Merge and Filter](#combine) |
| my own choice of partners, as in cloth | [Custom Topology](#custom) |

## Make one and use it {#use}

1. **Open the Topology Graph.** In the particles' stage **Connect**, press **+ Add ▸ Topology** and click **Edit Graph** on the card. The **Source** card stands for these particles.
2. **Add a way to join them.** Select Source, right-click, and choose one from **Add Node**, for example **Trail**.
3. **Give it a name.** Add a **Topology Output** at the end and type a **Topology name**, for example `Wake`.
4. **Draw the lines.** They are not visible yet. Add a [Ribbon](ribbon-renderer.md) renderer to the particles, and choose **◆ Wake** for its **Topology**.

**Tip:** to compare the ways, open the sample `CpuRibbonFaceCamera` and put another card in the place of **Chain**.

More: [Open the Topology Graph](particle-topology.md#open)

## Join particles {#join}

### Trail {#trail}

Turns the way that a particle went into a line, one line for each particle. When the particle dies, its line shrinks and is gone.

**Use it for:** sword trails, tails of sparks, missile smoke, shooting stars.

| Setting | Small | Large |
| --- | --- | --- |
| **Length (seconds)** | A short tail close behind the particle | It stays for a long time |
| **Points per trail** | The points run out before the seconds do, and the tail is cut short | The tail reaches the full length |
| **Width at the tail** | At 0 it ends as thin as a needle | At 1 it has the same width to the end |
| **Opacity at the tail** | At 0 it fades out towards the end | At 1 it is just as strong at the end |

**Tip:** each step adds one point. At 60 frames per second a tail of one second needs about 60 points. If a tail is shorter than you expect, give it more points. If fast particles get tails that are too long, stop them with **Length (distance)**. Sample: `CpuGlowTrails`

More: [All rules](particle-topology.md#rules)

### Chain {#chain}

Joins the particles into one line, in the order in which they were born.

**Use it for:** ropes, strings of beads, a winding snake, lightning that runs from particle to particle; with **Points per line**: many strikes, rays, petals or rings from one system.

| Setting | Small | Large |
| --- | --- | --- |
| **Points per line** | Many short lines, each of so many particles in the order of their birth (0: one line through all) | Few long lines |
| **Break longer than** | The line breaks at small gaps, into short pieces (0: it never breaks) | Even particles far apart stay joined |

**Tip:** for many rings, set **Points per line** to the points of one ring and turn on [Loop](ribbon-renderer.md#loop) on the Ribbon renderer: each line closes as soon as all of its points are there.

**Tip:** for a rope, give the same line to a [Constraint](constraint.md) too. Chain only joins the particles; the Constraint below it corrects their distances, and the ribbon draws the line on the corrected particles.

More: [All rules](particle-topology.md#rules)

### Radial {#radial}

Draws a line from one middle to every particle.

**Use it for:** rays from a core, speed lines, light that ties up everything it caught.

| Setting | Small | Large |
| --- | --- | --- |
| **Width at the center** | At 0 the lines are pointed in the middle | At 1 they are as wide as at the particles |
| **Opacity at the center** | At 0 they fade out towards the middle | At 1 the light gathers in the middle |

**Tip:** where many lines meet, the middle gets too bright. Lower the opacity at the center.

More: [All rules](particle-topology.md#rules)

### Spatial {#spatial}

Joins particles that are close to each other. When they move, they find new partners.

**Use it for:** webs, lines like constellations, electricity between sparks, a skin of energy.

| Setting | Small | Large |
| --- | --- | --- |
| **Neighbour radius** | Few lines. Below the distance between the particles there are none | Particles far apart are joined as well |
| **Neighbours per particle** | At 1 only short, loose pieces | A dense net with diagonal lines |

**Tip:** first set the radius a little larger than the distance between the particles. Then try 3 or 4 neighbours for a clean web. Sample: `CpuPointSetTopology`

More: [All rules](particle-topology.md#rules)

### Surface Edges {#surface-edges}

Draws the edges of a surface: the wire frame of a ball, a box or a model. Who is joined to whom comes from the surface, so the lines stay the same however the points move.

**Use it for:** domes and shields of energy, wire frames, holograms, a net that breathes or sways.

| Setting | What you see |
| --- | --- |
| **Surface** | The [Point Set](point-sets.md) whose edges are drawn. Leave it empty when the Source is that Point Set |

**Tip:** the points of a **Sphere** crowd at its poles. Take the shape **Even Sphere** or **Even Hemisphere**: its points have nearly the same distance everywhere, and no place has two points, so the net and its joints are even too. For a net of particles, let them be born on the points of the same shape, one on each ([One particle per point](point-sets.md#one-particle-per-point)). If the shape has seams, as a box has, also set [Merge Distance](point-sets.md#merge-distance).

More: [All rules](particle-topology.md#rules)

### Shortest Path {#shortest-path}

Goes from the oldest particle, from neighbour to neighbour, and draws the shortest way to each of the others. The lines branch like a tree.

**Use it for:** lightning with branches, cracks in glass, roots and veins that spread.

| Setting | Small | Large |
| --- | --- | --- |
| **Reach** | Short branches close to the root (0: no limit) | The branches get to particles far away |
| **Neighbour radius** | It cannot cross the gaps, and branches stop halfway | It crosses wide gaps, and the branches go on |

**Tip:** the more particles you emit, and the less evenly, the more naturally the branches bend. **Fade with distance** lets the ends of the branches fade out.

More: [All rules](particle-topology.md#rules)

### Neighbor Propagation {#propagation}

Passes the colour of each particle on to its neighbours, and then draws the web.

**Use it for:** light that runs through a swarm, poison or heat that spreads.

| Setting | Small | Large |
| --- | --- | --- |
| **Passes** | At 1 the colour reaches the next particles | At 4 it reaches particles four links away |
| **Blend** | At 0 each keeps its own colour | At 1 it takes the colour of its neighbours |

**Tip:** let one particle shine and set **Combine neighbours by** to **Maximum** and Blend to 1. Its light reaches the others without getting weaker.

More: [All rules](particle-topology.md#rules)

## A shape as a line: Point Order {#point-order}

Joins the points of a [Point Set](point-sets.md) in the order in which they are listed. It needs no particles.

**Use it for:** glowing rings, spirals, the lines of a magic circle, outlines of letters.

| **Closed** | What you see |
| --- | --- |
| Off | A line with a beginning and an end |
| On | The end is joined to the beginning: a ring |

**Tip:** if a line crosses the inside of the shape, several rings are joined into one line. Divide them with [Sort Points](point-sets.md#sort-points). Sample: `DirectPointSetRings`

More: [Rings without particles](point-sets.md#rings-without-particles)

## Refine the lines {#refine}

### Interpolate {#interpolate}

Adds new points between the points, so that corners become curves. Put it below the card that joins the points.

**Use it for:** a rope made of few particles, smooth trails.

| **Curve** | What you see |
| --- | --- |
| **Catmull-Rom** | A round line through every point |
| **B-spline** | A softer line. It passes inside the points, so the whole looks a little smaller |
| **Linear** | The same shape. Use it when you want to shake the new points afterwards |

With few **Pieces per link** you still see corners; with many the line is smooth.

**Tip:** to turn a line between two particles into lightning, add 32 pieces with **Linear** and shake them with a noise in the ribbon's [Render Graph](render-graph.md).

More: [Points between the points](particle-topology.md#interpolate)

### Merge and Filter {#combine}

**Merge** puts two ways of joining on top of each other. **Filter** removes lines that are too long.

**Use it for:** a strong stream on top of a fine web, or particles that fly apart without dragging long lines.

| Setting (Filter) | Small | Large |
| --- | --- | --- |
| **Drop segments longer than** | Only short lines between close particles are left | Nearly all lines are left |

**Tip:** with a Filter, a web comes undone by itself while its particles drift apart.

More: [Combine rules](particle-topology.md#combine)

### Your own choice: Custom Topology {#custom}

A small graph decides, for each point, which point it is joined to.

**Use it for:** the threads of a cloth, stars drawn by skipping points, new sparks that hold on to older ones.

**Tip:** the sample `CpuConstraintCloth` shows how to make cloth. One card joins each particle to its right neighbour, one to the particle below, and Merge puts them together.

More: [Custom Topology](particle-topology.md#custom)

## What the lines are good for {#who-uses}

| Used by | What it does |
| --- | --- |
| [Ribbon](ribbon-renderer.md) | Shows the lines, with a width and a texture |
| [Constraint](constraint.md) | Keeps their length: ropes and cloth (lines of Trail and Radial cannot be used) |
| [Derived Field](field.md#derived) | Draws particles to the lines, or lights them up nearby |
| **Topology Points** of a [Point Set](point-sets.md) | Emits new particles from the lines |

Several of them can use the same lines at once.

## Together with the other domains {#together}

| Domain | Example |
| --- | --- |
| [Particle](particle.md) | Give flying sparks a tail. Emit dust from the lines of a web. |
| [Attribute](attribute.md) | Join the points of an Even Sphere with Surface Edges: a glowing cage. |
| [Field](field.md) | The lines of a web attract dust. A fast ribbon drags dust along. |
| [Constraint](constraint.md) | A Chain becomes a rope, a Custom Topology becomes cloth. |
| [Renderer](draw.md) | Draw one line twice, as a wide soft ribbon and a thin bright one, and it has a glowing core. |

## Next steps

- Open the sample `CpuPointSetTopology`, set **Neighbours per particle** of Nearest neighbours to 1, 4 and 16, and watch how the net changes.
- [Topology Graph](particle-topology.md), for every rule, how to open the graph, and how many points there can be.
- [Ribbon](ribbon-renderer.md), for the look of the lines.
