---
title: Particle Topology & Ribbons
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Ribbons and trails](ribbon-draw.md)

# Particle Topology & Ribbons

A **topology** joins points into lines. Every CPU and GPU particle has its own **Topology Graph**: it joins the particle's points into a Trail, Chain or Radial and names the result. The particle's **Ribbon** renderer draws it by that name.

To compare the rules, open the bundled `CpuTopologyRibbons.lfxproj` sample. It places five CPU particle systems side by side (Chain, Trail, Spatial, Shortest Path and Propagation), each drawn by its own Ribbon Draw through the World Topology graph.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Open the Topology Graph

1. Open the particle (double-click a CPU Particle, or a GPU Particle to open its Flow).
2. On the **Topology** card, click **Edit Graph**. The breadcrumb shows `Document › Effect Graph › CPU Particle › Topology Graph`.
3. The graph flows from top to bottom. It starts with a **Source**, which is this particle (its Source name is not used here).
4. Select **Source**, right-click and choose **Add Node ▸ Trail** (or another rule below). A new node is connected below the selected one, so with Trail selected, **Add Node ▸ Topology Output** gives `Source → Trail → Topology Output`. To connect by hand, drag from a node's bottom dot to another node. The same menu has **Delete** (or press Delete), **Copy** and **Paste** for the selection. Drag on empty space to box-select nodes and wires (hold Ctrl to add to the selection).
5. Name the Topology Output, for example `Wake`. Select a node to edit its settings in the Inspector.
6. Back in the particle's Flow, the Topology card lists ◆ Wake. Choose **+ Add Renderer → CPU Ribbon Renderer** (GPU: **GPU Ribbon Renderer**), select the new card and pick **◆ Wake** under **Topology** in the Inspector. See [Draw particles as a ribbon](cpu-particles.md#draw-particles-as-a-ribbon).

You can also draw a ◆ name with a standalone [Ribbon Draw](ribbon-draw.md) in the Effect Graph (**Add Node ▸ Topology ▸ ◆ Wake**).

A particle can have several Topology Outputs; each is one ◆ name.

## Rules

| Rule | What it draws | Use it for |
| --- | --- | --- |
| **Trail** | Each particle leaves a line of its recent positions, thinner and fainter toward the tail. | Sword slashes, sparks, missile smoke |
| **Chain** | The live particles joined in the order they were born. **Break longer than** splits it where neighbours are far apart. | Beads, tethers, lightning from spawned points |
| **Radial** | A line from a center to each particle. | Connection lines from a core |
| **Spatial** | Joins particles that are close: each links to its nearest neighbours (**Neighbours per particle**, 1–64) within **Neighbour radius**. | Webs, nets, sparks arcing to each other |
| **Shortest Path** | From the oldest particle, follows neighbour links and draws the shortest route to every particle it reaches. **Reach** limits the distance (0 unlimited); **Distance by** counts length or steps; **Fade with distance** dims far ends. | Branching lightning, spreading cracks |
| **Neighbor Propagation** | Spreads particle colours to their neighbours over 1–4 **Passes** (average, maximum, minimum or sum, mixed in by **Blend**), then draws the neighbour links in the spread colours. | Glow passing through a swarm |
| **Sequential** | Every live particle joined in birth order, red (oldest) to blue (newest). | Checking the spawn order |

Two more nodes combine rules:

| Node | What it does |
| --- | --- |
| **Merge** | Draws the topologies connected to **A** and **B** together, for example a Spatial web and a Chain. |
| **Filter** | Removes segments longer than **Drop segments longer than** from everything above it. |

For example: `Source → Spatial → Merge (A)`, `Source → Chain → Merge (B)`, `Merge → Filter → Topology Output`.

Every rule runs on CPU particles (and on what a World Field remembers) and on GPU particles. On the GPU, a particle using Spatial, Shortest Path or Neighbor Propagation can hold at most 8192 particles, and Shortest Path connects particles up to 32 links away from the start.

## Custom Topology

When none of the rules fits, write your own. Add **Custom Topology** and click **Edit Graph** on its card. Its graph runs once for every live point and says which point it connects to:

- **Topology Point** gives the point: **Index** (its place in birth order; 0 is the oldest), **Count** (how many points are alive), **Position**, **Color** and **Size**.
- **Nearest Point** gives the index of the nearest other point within **Radius**, or -1. **Pick** limits it to older or younger points.
- **Point By Birth Offset** gives the point born **Offset** places later (-1 is the previous point), or -1.
- The output takes **Link To** (the index to connect to; -1 or out of range draws nothing), **Width** (times the point's size) and **Color**. Turn on **Wrap Link To around** on the card's node to wrap indices past the end back to the start.

A new Custom Topology links each point to the previous one, the same strip as Chain. Some ideas: `Link To = Index + 3` with wrapping joins every third point in a ring; Nearest Point with **Pick: Older points** joins each spark to the closest one born before it.

Custom Topology runs on CPU particles (and on what a World Field remembers) and on GPU particles. On the GPU, the graph runs in a compute shader every step, a particle using it can hold at most 8192 particles, and the graph can use the nodes a GPU Render Graph can.

## World Topology

The **World Topology** graph (a card at the top of the file) builds topologies from points a [World Field](fields.md) collected from the world, for example everything a field captured. A particle's own lines belong in its Topology Graph.

## Older drafts

Files from early previews can hold a Trail / Chain *draft* on a particle. A draft cannot be compiled: remove it with **Remove Trail / Chain draft** (Inspector or GPU Flow) and rebuild the line in the Topology Graph.
