---
title: Particle Topology & Ribbons
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Ribbons and trails](ribbon-draw.md)

# Particle Topology & Ribbons

A **topology** joins points into lines. Every CPU and GPU particle has its own **Topology Graph**: it joins the particle's points into a Trail, Chain or Radial and names the result. A [Ribbon Draw](ribbon-draw.md) next to the particle draws it by that name.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Open the Topology Graph

1. Open the particle (double-click a CPU Particle, or a GPU Particle to open its Flow).
2. On the **Topology** card, click **Edit Graph**. The breadcrumb shows `Document › Effect Graph › CPU Particle › Topology Graph`.
3. The graph flows from top to bottom. It starts with a **Source**, which is this particle (its Source name is not used here).
4. Add **Trail**, **Chain** or **Radial** with **+ Add node** (or right-click), then a **Topology Output**. Drag from a node's bottom dot to the next node to connect them: `Source → Trail → Topology Output`.
5. Name the Topology Output, for example `Wake`. Select a node to edit its settings in the Inspector.
6. Back in the Effect Graph, add **Ribbon Draw** with **Add Node ▸ Topology ▸ ◆ Wake**. The Topology card now lists ◆ Wake.

A particle can have several Topology Outputs; each is one ◆ name.

## Rules

| Rule | What it draws | Use it for |
| --- | --- | --- |
| **Trail** | Each particle leaves a line of its recent positions, thinner and fainter toward the tail. | Sword slashes, sparks, missile smoke |
| **Chain** | The live particles joined in the order they were born. **Break longer than** splits it where neighbours are far apart. | Beads, tethers, lightning from spawned points |
| **Radial** | A line from a center to each particle. | Connection lines from a core |

## World Topology

The **World Topology** graph (a card at the top of the file) builds topologies from points a [World Field](fields.md) collected from the world, for example everything a field captured. A particle's own lines belong in its Topology Graph.

## Older drafts

Files from early previews can hold a Trail / Chain *draft* on a particle. A draft cannot be compiled: remove it with **Remove Trail / Chain draft** (Inspector or GPU Flow) and rebuild the line in the Topology Graph.
