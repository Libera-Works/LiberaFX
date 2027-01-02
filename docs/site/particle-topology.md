---
title: Topology Graph
---

[Home](index.md) · [Topology](topology.md) · [Point Set](point-sets.md) · [Ribbon](ribbon-renderer.md)

# Topology Graph

> **For:** effect artists who join points into lines. How to open the Topology Graph, every rule and how many points it can take, and rules of your own. To see what you can make, start with [Topology](topology.md).

Every **Particle** card (CPU or GPU) has a stage **Connect**. Each **Topology** card in it has a **Topology Graph**. There you join the particles and give the result a ◆ name. Whatever uses lines reads it by that name.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Open the Topology Graph {#open}

1. Open the particle (double-click the **Particle** card to open its Flow).
2. In the stage **Connect**, press **+ Add ▸ Topology**, then click **Edit Graph** on the card. The breadcrumb ends in **Topology Graph**.
3. The graph flows from top to bottom. It starts with a **Source**, which is this particle (its Source name is not used here). A particle Source needs a rule (Trail, Chain, Custom Topology and so on) between it and the Topology Output.
4. Select **Source**, right-click and choose **Add Node ▸ Trail** (or another rule below). A new node is connected below the selected one, so with Trail selected, **Add Node ▸ Topology Output** gives `Source → Trail → Topology Output`. To connect by hand, drag from a node's bottom dot to another node, or from its top dot to the node it should come from. The same menu has **Delete** (or press Delete), **Copy** and **Paste** for the selection. Drag on empty space to box-select nodes and wires (hold Ctrl to add to the selection).
5. Name the Topology Output (**Topology name**), for example `Wake`. Select a node to edit its settings in the Inspector.
6. Back in the particle's Flow, the Topology card says **Joins: ◆ Wake**.

To draw it, choose **+ Add Renderer → Ribbon Renderer**, select the new card and pick **◆ Wake** under **Topology** in the Inspector; or draw it with a Direct Draw's [Direct Ribbon Renderer](ribbon-renderer.md) in the Effect Graph (**Add Node ▸ Topology ▸ ◆ Wake** adds one). See [Draw particles as a ribbon](cpu-particles.md#draw-particles-as-a-ribbon).

A card can have several Topology Outputs; each is one ◆ name. You need a second Topology card only to join particles again [below a Constraint](constraints.md#connect); a Ribbon draws every ◆ at the final places anyway. ◆ names are shared by the whole file (every particle's Topology Graph and the World Topology graph), so each name must be unique.

A Ribbon renderer with no topology picked draws nothing. If its ◆ topology uses a Merge, each branch is drawn with the same settings.

## Rules {#rules}

What each one is good for, and what its settings do to the picture, is in [Topology](topology.md).

| Rule | What it draws |
| --- | --- |
| **Trail** | Each particle leaves a line of its recent positions (**Points per trail**, 2–4096, over **Length (seconds)**), thinner and fainter toward the tail. **Length (distance, 0 off)** also caps how long the line may be: whichever limit is reached first wins, and the tail is cut smoothly between two points. When a particle dies, its trail shrinks away. An effect or a group that ends with its last particle takes the trail with it: see [The last trail](#last-trail). |
| **Chain** | The live particles joined in the order they were born. **Points per line** makes a line of each so many births; **Break longer than** splits it where neighbours are far apart. On a Point Set it is one line through every strip and every Point Source; use Point Order to draw them apart. |
| **Radial** | A line from **Center** (a position in effect space; with a Field Source, an offset from the Field's center) to each particle. |
| **Spatial** | Joins particles that are close: each links to its nearest neighbours (**Neighbours per particle**, 1–64) within **Neighbour radius**. |
| **Surface Edges** | The edges of a surface: every side of every triangle once, so a four-sided face shows its diagonal too. Points at the same place (the seam of a sphere, the edges of a box) count as one. **Surface** names the [Point Set](point-sets.md): a shape, a mesh or a spline. It may stay empty when the Source is a Point Set. With particles, put [one on each point](point-sets.md#one-particle-per-point): **Particle ID** into the **Index** of Point Set Sample, and as many particles as the surface has points. When more are born, they start a new round, and only particles of one round are joined. Not for a Field source, for GPU particles born from Event Points, or for a Surface made of particles. A closed surface has about three lines for each point; on the GPU a ribbon has room for that many. |
| **Shortest Path** | From the oldest particle, follows neighbour links and draws the shortest route to every particle it reaches. **Reach** limits the distance (0 unlimited); **Distance by** counts length or steps; **Fade with distance** dims far ends. |
| **Neighbor Propagation** | Spreads particle colours to their neighbours over 1–4 **Passes** (average, maximum, minimum or sum, mixed in by **Blend**), then draws the neighbour links in the spread colours. |
| **Sequential** | Every live particle joined in birth order, red (oldest) to blue (newest). |
| **Point Order** | The points of a [Point Set](point-sets.md) joined in the set's own order, one strip for each strip [Sort Points](point-sets.md#sort-points) made. A point at the same place as the one before it (a circle's seam) is joined once. **Closed** makes every strip a ring. On [shared points](point-sets.md#shared-points) that [Constrain Points](constraints.md#shared-chains) owns, each Point Source is a strip of its own; without Constrain Points all sources are one strip. Only for Point Set sources. |

### Choose the neighbours {#neighbours}

Spatial, Shortest Path and Neighbor Propagation look for neighbours within **Neighbour radius**. Two settings say which particles can be neighbours:

* **Min Distance** (0 off): particles nearer than this get no line, and they take no place in **Neighbours per particle**. It must be less than the radius.
* **Group**: a custom attribute of the particles with one number. Particles with the same number are one group. **Connect** is **Different groups only** (for example lines between two swarms, but not inside one) or **The same group only**. An attribute that nothing writes is 0, so all particles are one group.

Group works with the particles of a CPU or GPU Particle. The points of a Field or a Point Set have no custom attributes, and the export says so. When you rename the attribute, choose it again on the card.

### The last trail {#last-trail}

An effect that ends by itself, and a Spawnable Group, end with their last particle. Then nothing draws the trail any more, and it is gone at once. Give the effect or the group a **Life Time**: the life of the particles plus the **Length (seconds)** of the Trail. Particles that live 0.9 s with a Trail of 0.5 s need 1.4 s. The **Destroy (natural)** of the group then comes at that time, too. When the next part must start with the death of the particle, use its [Event Points](point-sets.md#event-points) and not the end of the group.

### Combine rules {#combine}

These nodes go below the cards of the rules:

| Node | What it does |
| --- | --- |
| **Merge** | Draws the topologies connected to **A** and **B** together, for example a Spatial web and a Chain. |
| **Filter** | Removes segments longer than **Drop segments longer than** from everything above it. |
| **Interpolate** | Puts points between the points of every line above it, along a curve. See [Points between the points](#interpolate). |

For example: `Source → Spatial → Merge (A)`, `Source → Chain → Merge (B)`, `Merge → Filter → Topology Output`.

### Points between the points (Interpolate) {#interpolate}

A rule joins the points it gets with straight links. **Interpolate** divides every link into **Pieces per link** (2 to 64):

| **Curve** | The line |
| --- | --- |
| **Catmull-Rom** | Goes through every point. For trails and ropes that should look round. |
| **B-spline** | Softer. It passes near the points; the two ends of an open line stay on theirs. |
| **Linear** | Keeps its shape and only gets more points, for example to move them. |

The new points are points like the others. Their width, color and particle values lie between those of the two points beside them. The Render Graph of the Ribbon renderer runs for each of them, so it can move them: `Source → Chain → Interpolate (Linear, 32 pieces) → Topology Output`, with noise added to **Position** in the Ribbon Renderer's Render Graph, turns the line between two particles into lightning. Topology Points and a Derived Field see the new points too, where Interpolate puts them (not where a Render Graph moves them).

* Put a **Filter** above Interpolate. Below it, it would measure the short pieces, so the effect does not compile.
* Below a **Merge**, Interpolate works on both branches. A path can have one Interpolate.
* A line is cut first (Filter, Break longer than, broken [Constraint](constraints.md) links) and then rounded, so no curve reaches over a cut.
* With **Closed** or **Loop**, the join is rounded too.
* Constraints still hold the particles, not the new points.
* Select the node: Node Properties shows how many points it makes at most.

Most rules also have **Width at the tail** and **Opacity at the tail** (1 keeps the line constant). **Interpolate** makes a line round.

A topology's lines are open strips: a Chain round a circle ends one link short of its first particle. **Point Order** has its own **Closed** setting, so every renderer that draws it gets rings. For the other rules, turn on **Loop** on the Ribbon renderer that draws the topology; each strip of three or more points then joins its last point to its first ([Close a ring](ribbon-renderer.md#loop)). Interpolate then also rounds the join. A strip that Filter or Break longer than cuts stays open, and so does a line of **Points per line** that is not full yet.

Every rule except Point Order runs on CPU particles, on what a World Field remembers, on [Point Sets](point-sets.md) and on GPU particles; Point Order is for Point Sets (particles have Chain for their birth order). Limits:

* A topology of particles supports systems with a capacity of 1 to 65,536.
* On the GPU, a particle using Spatial, Shortest Path, Neighbor Propagation or Custom Topology can hold at most 8192 particles, and Shortest Path connects particles up to 128 links away from the start. Particles further away get no line.
* On the GPU, **Points per line** of a Chain needs a capacity that is a multiple of it.
* On the GPU, capacity × **Points per trail** of a Trail must be at most 2,097,152.
* On the GPU, a ribbon has at most 1,048,576 points after **Interpolate**, counted for a full system: capacity × points of the rule × **Pieces per link**. More does not compile. A Trail has **Points per trail** + 1 points per particle, a Chain 1, a Radial 2. When the ribbon has a Render Graph of its own, it needs memory for every one of these points too, and the effect must stay within the [GPU work budget](limits-and-costs.md). The error names the **Interpolate** node.

### Build CPU particle topologies on the GPU {#topology-backend}

A CPU particle's topology is built on the CPU by default. The game can have it built by the GPU's compute shaders
instead, with the **Topology Backend** setting of the runtime (it is not part of the effect):

* **Parent** (default): follow the particle type. CPU particles build their topology on the CPU, GPU particles on the GPU.
* **ComputeOnly**: CPU particle topologies run the same compute kernels as GPU particles. The particles stay on the
  CPU; each update sends them to the GPU and reads the built lines back in the same frame, so the Ribbon renderer shows
  the same lines as with Parent, with no frame of delay.

GPU particles always build their topology on the GPU, whichever value is set. Where to set it in each engine:
[Topology backend](engine-integration.md#topology-backend).

With ComputeOnly the CPU still builds a topology when the GPU cannot give the same lines. The engine logs the reason
once: Custom Topology, more than 8192 live particles in Spatial, Shortest Path or Neighbor Propagation, a Trail whose
capacity × **Points per trail** is over 1,048,576 (or whose particles outnumber its GPU history), no compute shaders
(for example Godot's Compatibility renderer), or a GPU error. Point Set topologies always run on the CPU.

## Custom Topology {#custom}

When none of the rules fits, write your own. Add **Custom Topology** and click **Edit Graph** on its card. Its graph runs once for every live point and says which point it connects to:

- **Topology Point** gives the point: **Index** (its place in birth order; 0 is the oldest), **Count** (how many points are alive), **Position**, **Color**, **Size**, **Age** and **Life** in seconds, and **Normalized Age** (0 at birth, 1 at the end). The points of a Point Set have no age: there the three are 0.
- **Nearest Point** gives the index of the nearest other point within **Radius** (or -1) and its **Distance**. **Pick** limits it to older or younger points.
- **Point By Birth Offset** gives the point born **Offset** places later (-1 is the previous point), or -1.
- The output takes **Link To** (the index to connect to; -1 or out of range draws nothing), **Width** (times the point's size) and **Color**. Turn on **Wrap Link To around** on the card's node to wrap indices past the end back to the start.

A new Custom Topology links each point to the previous one, the same strip as Chain. Some ideas: `Link To = Index + 3` with wrapping joins every third point in a ring; Nearest Point with **Pick: Older points** joins each spark to the closest one born before it. To let the lines of old points go, set Link To to -1 when **Normalized Age** is above 0.5.

Custom Topology runs wherever the other rules run (CPU particles, a remembering World Field, Point Sets, GPU particles). On the GPU, the graph runs in a compute shader every step, a particle using it can hold at most 8192 particles, and the graph can use the nodes a GPU Render Graph can.

## World Topology

The **World Topology** graph (a card on the file's overview) builds topologies from points that are not one particle's own. A particle's own lines belong in its Topology Graph. Its **Source** looks up its **Source name** among:

| Source | Notes |
| --- | --- |
| A **Ribbon Point List** or **Ribbon Point History** with that **Source name** | Already a line: connect the Source straight to the Topology Output (no rule, no Filter, no Interpolate). |
| A **Particle** card with that **Source name** | Needs a rule in between. The particle system must be in the same graph as the Ribbon renderer that draws the ◆ name. |
| A [World Field](fields.md) with that name | The field must have **Remember what comes in** on, needs a rule in between, and the Ribbon renderer needs a CPU particle system beside it (Fields run with the CPU particles). |
| A [Point Set](point-sets.md) with that name | Needs a rule in between. If a Field and a Point Set have the same name, rename one of them. No particle system is needed: a Direct Ribbon Renderer alone draws it. While the set does not change, the topology is built once; the rule runs in the set's own space and the Direct Draw's **Draw Matrix** moves, turns and scales the result every frame, so several Direct Ribbons can draw one ◆ name in different places. On the file's overview an arrow from the Attribute Graph card names the Point Sets a World Topology Source reads. |

The bundled `CpuRibbonFaceCamera.lfxproj` (particles), `CpuPointSetTopology.lfxproj` (a Point Set for the ball, a remembering Field for the ring) and `DirectPointSetRings.lfxproj` (a Point Set with Point Order, no particles) samples show these Sources. The World Topology card on the overview also lists the particle systems that have a Topology Graph of their own. **Topology Points** in the Attribute Graph turn a ◆ topology back into a Point Set; see [Point Sets](point-sets.md).

### A net that moves {#moving-net}

Open `CpuScanDome.lfxproj`: about 800 points on a ball, joined by thin lines, open around the player and sway. Its lines never come or go while it moves:

![CpuScanDome: a dome of thin blue lines and small lights stands on a grey floor](images/samples/CpuScanDome.jpg)

1. The points rest. The shape is an **Even Sphere** that a **Noise** makes uneven, and **Surface Edges** joins its points along its edges. No line crosses another.
2. The movement is in the Render Graphs. Each point is moved as it is drawn, by a function of its **Local Position** and the **Time**.
3. A Direct Ribbon draws the lines, and one CPU particle for each point draws the joints. The nodes that move a point are the same in both Render Graphs. Change them in both, or the lines leave their joints.

**How long it stays.** The effect graph has one number, **Gone**: 0 while the dome is open, then up to 1 in 2 seconds. It is wired to the materials, to the Draw Matrix and to the joints, whose **Age** it sets. The Age stands at 0 while the dome is open, so the joints need no long life, and when they are over the effect ends. Two Input Properties change the time:

| Input Property | What it does |
| --- | --- |
| **Seconds** (Scalar) | The time of the whole effect, with the 2 seconds in which it goes dark. Its Initial value is 7. |
| **Stay Until Finished** (Bool) | The dome sways without end. Turn it off or call **Finish**, and it goes dark in 2 seconds. **Stop** takes it away at once. |

## Older drafts

Files from early previews can hold a Trail / Chain *draft* on a particle. A draft cannot be compiled: remove it with **Remove Trail / Chain draft** in the Inspector and rebuild the line in the Topology Graph.
