---
title: Local Field
---

[Home](index.md) · [World Fields](fields.md) · [Fluid](fluid.md) · [GPU particles](gpu-particles.md)

# Local Field

> **Audience:** Effect Artists & Designers — make fluids, flow maps and force fields that only this effect uses, and read them from its particles.

A **Local Field** is spatial data that one effect makes and reads itself, such as the velocity of a fluid that moves the effect's own GPU particles, or a vortex that swirls its own particles. Unlike a [World Field](fields.md), it is not shared with other effects and has no tags.

Everything a scope makes for itself lives in that scope's **Local Field graph**: its fluids, its Flow Map Fields and its Field nodes (Primitive, Procedural, Composite, SDF, Derived, Line Velocity, Particle).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

<a id="open-the-local-field-screen"></a>

## The Local Field screen

1. Open the file. It starts on the root cards.
2. The **Local Graph** card sits to the right of the **Effect Graph** card. Its triangle shows the effect's Local Fields, ◆ Local Topologies and Constraint; each tile shows its count, and an arrow turns bright when the effect uses that connection. Press **Edit** on the **Field** tile (or double-click the card), or on the **Topology** tile.
3. If the effect has no Spawnable Group, this opens the root's [Local Field graph](#open-the-local-field-graph) or [Local Topology graph](#local-topology) directly. Otherwise it opens the **Local screen**, with one column per scope.
4. The breadcrumb reads *file › Local Field*. Click the file name to come back to the root cards.

[![The Local Field screen: a column for the Root and one for a Spawnable Group, joined by a line, each with its Local Field graph card](images/editor/local-field-en.png)](images/editor/local-field-en.png)

Each column shows, from the top:

* the scope's name and kind (Root or Spawnable Group); a nested scope also lists the scopes it sees ("Also sees: …");
* the **Local Field graph** card: the scope's Field nodes as ◇ *name · kind*, and **Edit Graph**;
* the **Local Topology** card: the scope's ◆ names, and **Edit Graph**;
* one card per fluid and Flow Map Field of the scope, with the outputs it publishes. Click a fluid card to open its **Fluid Flow**; click a Flow Map card to select it in its Local Field graph and set it in the Inspector.

## Scopes: who can read what

![Local Field scope hierarchy: Root, Spawnable Group A, nested B, and isolated sibling C](images/diagrams/local-field-scopes.png)

The scopes are the root of the effect and every **Spawnable Group** inside it. On the Local Field screen, lines join each parent to its children.

- A scope can read its **own** fields and the fields of **every scope above it** (its parent, the parent's parent, up to the root).
- It cannot read a **sibling's** fields or a **child's** fields.

For example, with *Root › A › B* and *Root › C*: particles in B can read fields of B, A and Root; particles in C can read fields of C and Root, but never A's or B's. Reading a sibling's or a child's field stops the build with the reader's and the field's names.

At run time each spawned instance remembers the instance that spawned it, so a child always reads the field of **its own** parent instance, even when the parent template has several live instances.

<a id="add-a-field"></a>

## Open the Local Field graph

Press **Edit Graph** on a column's **Local Field graph** card (with no Spawnable Group, on the Local Field card of the root cards). The graph is created the first time. It flows from top to bottom like the [World Field](fields.md) graph. Right-click empty space and choose **Add Node**:

| Node | Adds |
| --- | --- |
| **Fluid 2D**, **Fluid 3D** | A [fluid](fluid.md). Fluid 2D publishes Velocity, Density and Temperature; Fluid 3D publishes Volume velocity, Volume density and Volume temperature. Double-click it to open its Fluid Flow. |
| **Flow Map Field** | A [Flow Map Field](#flow-map-field) from a texture. Publishes Flow velocity (m/s). |
| Field nodes | The [Field kinds](#local-field-graph-force-fields) below. |
| **Owner Matrix**, **Transform**, **Compose Matrix**, **Matrix Multiply** | Place a fluid: wire one into the fluid's **Draw Matrix**. Without one, the fluid sits at the world origin; Owner Matrix moves it with the object that plays the effect. |

Fluids and Flow Map Fields can be placed only in a Local Field graph, not in the Effect Graph or a Spawnable Group's graph. A document that still has one there does not build, and the error names the node. When the effect is built, they run as GPU work of their scope.

<a id="local-field-graph-force-fields"></a>

## Field kinds

A Local Field graph holds the same Field nodes as the World Field graph:

| Kind | What it makes |
| --- | --- |
| **Primitive Field** | A sphere, box or capsule that pulls, pushes along a direction or swirls; Shell, Growth and Delay make shock waves. |
| **Procedural Field** | Noise, a gradient or a radial push. |
| **Composite Field** | Two Fields wired together: Add, Multiply, Blend, Max, Min. |
| **Carry Field** | A Field carried along by the flow of another, such as a fluid. |
| **SDF Field** | A signed distance to shapes or a baked SDF. |
| **Derived Field** | Lines of this scope: a CPU particle's ribbon, a topology, a curve Point Set. |
| **Line Velocity Field** | How fast the lines of a topology of this scope move ([example](fields.md#carried-by-a-ribbon)). |
| **Particle Field** | The density, velocity or a custom attribute of one CPU or GPU particle system of this scope, gathered into a grid. A child scope reads its parent's: a parent's explosion sparks can push the child's debris (sample **FieldParentExplosion**). |

Differences from the World Field graph:

- **No tags.** A Local Field never reaches other effects. Physics and Linger (which write to the world) are not allowed: the build stops and says to use a World Field.
- **Field names are unique in the effect**, World and Local together.
- **Collect Libera Particles** collects only this effect's own tagged Point Sets and particle systems (see [Collect this effect's points](#local-collect)). The other Collect nodes, Scene Depth and Simulation Fields stay in the World Field graph.

**Timing.** Primitive, Procedural, Composite and SDF Fields are read in the same frame. A Derived or Line Velocity Field reads the particles as they were at the start of the frame (the previous frame), so it is one frame late; the World Field node shows this. A Particle Field of a CPU system is one frame late the same way; of a GPU system it is gathered on the GPU and read back, 2–3 frames late (the node and the reader show it with the bytes a frame). A Local Primitive's time (Delay, Growth, Burst, Fade) counts from the start of the scope that owns it, so a parent's explosion timing is the parent's even when a child reads it.

<a id="read-a-field-from-gpu-particles"></a>

## Read a Local Field

A reader sees the Local Fields of its own scope and the scopes above it.

**Field nodes, by name.** They are read like a World Field:

- **CPU particles:** the **World Field** node in a Spawn or Update stage. **Add Node ▸ Field ▸ ◇ name** lists the Local Fields this scope can read, then the World Fields.
- **GPU particles:** `worldField("Vortex:force", @Position)` or the World Field operation. The particle's **Local Field** card lists the Field nodes it can read.

**Fluids and Flow Map Fields, through slots.** GPU particles read them:

1. Open the GPU particle. The **Local Field** card is at the top of its Flow and shows the slots in use (for example *1 / 4*).
2. Click the card. The Inspector shows four **Slots**. In a slot, pick an output (*node · output (scope)*) of a fluid or Flow Map Field this scope can see.
3. The slot becomes a field with a name such as `velocity`; change it under **Name**. Set **Sampling**, **Outside the area** and **Time** if needed.
4. In a kernel, read it with `sampleField("velocity", @Position)` or the **Sample Field** node. **Field Inside** tells whether a point is inside a fluid's grid.

A field name must not be the same as one of the GPU particle's own resources. Set a slot back to **(None)** to remove its field. See [Drive another GPU particle system](fluid.md#drive-another-gpu-particle-system) for an example.

<a id="local-collect"></a>

## Collect this effect's points

A **Collect Libera Particles** card in a Local Field graph collects the points of this effect that carry one of its tags: a tagged **Point Set Output** of the Attribute Graph, and the effect's tagged particle systems. Other effects' points are never collected, even with the same tag, and this effect's points never reach other effects.

1. In the Attribute Graph, select the Point Set Output and add a tag with **Tags…** (for example `Libera.Body`).
2. In the Local Field graph, add **Collect Libera Particles**, select it, and right-click ▸ **Tags…** to give it the same tag.
3. Read it by name like any Field. With **Remember** on it keeps the points it collected; a [Local Topology](#local-topology) Source can name it to join them into lines.

<a id="local-topology"></a>

## Local Topology

Each scope can also hold a **Local Topology graph**: the same cards as [World Topology](particle-topology.md) (a **Source**, rules such as Spatial, Trail or Chain, and a **Topology Output** with a ◆ name), used only inside this effect.

* Open it with **Edit** on the Topology tile of the root's Local Graph card, or **Edit Graph** on a column's Local Topology card. It is created the first time.
* A **Source** names a Point Set, a remembering Field this scope can read (Local or World), or a particle system of the effect.
* A **Ribbon renderer** of this scope or a scope below draws its ◆ names; the topology menu lists only the names the scope can see. A sibling or a parent drawing it stops the build with both names: move the topology up to a scope both share, or use World Topology.
* **Topology Points** in the Attribute Graph turn a ◆ name of the **root's** Local Topology back into a Point Set, so particles can be born along its lines: *Attribute → Local Field → Local Topology → Emission*.
* ◆ names are unique in the effect, World and Local together. A Local Topology costs the same as the same World Topology, and nothing when there is none.

**Order in a frame.** Fields are filled at the start of the frame, then the effect steps, then topologies are built. A Field that reads a topology (Derived Field, Line Velocity Field) sees the previous frame's lines.

## Flow Map Field

A Flow Map Field gives particles a fixed velocity field painted in a texture. The texture's RG channels are signed-normalized velocity (0.5 = zero).

Select the node (or click its card on the Local Field screen) and set, in the Inspector:

| Setting | Meaning |
| --- | --- |
| **Texture** | The engine texture asset. Required: the build stops without it. |
| **U axis / V axis** | Which effect axes the texture's U and V follow: 0 = X, 1 = Y, 2 = Z. Default X and Z (a ground plane). |
| **World minimum / maximum (U, V)** | The world rectangle the texture covers. Default (−1, −1) to (1, 1). |
| **Scale (m/s at full)** | The velocity a full RG value means: the flow is the texture's signed-normalized RG times Scale. Default 1. |
| **Bake from World Field, Bake at time, Bake plane height, Bake resolution** | Settings for **Bake Texture** (below). |

**Baking the texture from a World Field.** Set **Bake from World Field** to the name of a World Field of this effect (wind, a vortex, a Simulation Field…), choose the time and the plane height (the axis that is neither U nor V), and press **Bake Texture** in Node Properties. The editor runs the effect from 0 s to that time, writes `Baked/<node name>.png` next to the saved project, and sets **Scale** to the strongest push it found. Import the PNG into the engine as a linear (not sRGB) texture and point **Texture** at it. You can also run this bake from the command line ([Batch conversion](batch-conversion.md)). Something in the effect must read a Field while baking.

No extra engine setup is needed to play a Flow Map Field.

## Limits

- Fluids and Flow Map Fields are read by **GPU particles** only (a CPU read would need a GPU → CPU readback). Field nodes are read by CPU and GPU particles.
- A GPU particle has at most **four** slots, and reads the fields of at most **one Fluid 3D**.
- **Field Inside** cannot read a Flow Map Field; a flow map covers its whole rectangle.
