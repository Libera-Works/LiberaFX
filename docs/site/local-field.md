---
title: Local Field
---

# Local Field

> **Audience:** Effect Artists & Designers — pass fluid velocity, flow maps and force fields between graphs inside the same effect.

A **Local Field** is spatial data that one effect makes and reads itself, such as the velocity of a fluid that moves the effect's own GPU particles, or a vortex that swirls its own particles. Unlike a [World Field](fields.md), it is not shared with other effects and has no tags.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

- [Open the Local Field screen](#open-the-local-field-screen)
- [Scopes: who can read what](#scopes-who-can-read-what)
- [Add a field](#add-a-field)
- [Local Field graph: force fields](#local-field-graph-force-fields)
- [Read a field from GPU particles](#read-a-field-from-gpu-particles)
- [Flow Map Field](#flow-map-field)
- [Limits](#limits)

</details>

## Open the Local Field screen

1. Open the file. It starts on the overview cards.
2. In the **Effect Graph** card, find the **Local Field** card and click **Edit Graph**.
3. The breadcrumb reads *file › Local Field*. Click the file name to come back.

The screen shows one column per **scope**, side by side, with lines from each parent to its children. Each column lists the fields of that scope as cards.

## Scopes: who can read what

![Local Field scope hierarchy: Root, Spawnable Group A, nested B, and isolated sibling C](images/diagrams/local-field-scopes.png)

The scopes are the root of the effect and every **Spawnable Group** inside it.

- A scope can read its **own** fields and the fields of **every scope above it** (its parent, the parent's parent, up to the root).
- It cannot read a **sibling's** fields or a **child's** fields.

For example, with *Root › A › B* and *Root › C*: particles in B can read fields of B, A and Root; particles in C can read fields of C and Root, but never A's or B's. The column header of a nested scope lists what it also sees ("Also sees: A, Root").

At run time each spawned instance remembers the instance that spawned it, so a child always reads the field of **its own** parent instance, even when the parent template has several live instances.

## Add a field

Everything a scope makes for itself is stored in that scope's **Local Field graph**: its fluids, its Flow Map Fields and the Field kinds of the [next section](#local-field-graph-force-fields). Open it with the column's **Edit Graph** (it is created the first time), right-click empty space and choose **Add Node**:

| Node | Adds |
| --- | --- |
| **Fluid 2D** | A [2D fluid](fluid-2d.md). Publishes Velocity, Density and Temperature. |
| **Fluid 3D** | A [3D fluid](fluid-3d.md). Publishes Volume Velocity, Volume Density and Volume Temperature. |
| **Flow Map Field** | A [Flow Map Field](#flow-map-field) from a texture. Publishes Flow velocity (m/s). |
| **Owner Matrix**, **Transform**, **Matrix Compose**, **Matrix Multiply** | Place a fluid: wire one into the fluid's **Draw Matrix**. Without one, the fluid sits at the world origin; Owner Matrix moves it with the object that plays the effect. |

Fluids and Flow Map Fields can be placed only in a Local Field graph, not in the Effect Graph or a Spawnable Group's graph. A document that still has one there does not build, and the error names the node. When the effect is built, they run as GPU work of their scope, as before.

The columns of the Local Field screen list each scope's fluids and Flow Map Fields as cards: click a fluid card to open its **Fluid Flow**; click a Flow Map card to select it in its Local Field graph and set it in the Inspector. In the Local Field graph, double-click a fluid (or press **Edit Graph** on its card) to open its Fluid Flow.

## Local Field graph: force fields

Each column also has a **Local Field graph** card. Click its **Edit Graph** to open the scope's Local Field graph (it is created the first time). It looks and works like the [World Field](fields.md) graph, top to bottom, and holds the same Field nodes, next to the scope's fluids and Flow Map Fields:

| Kind | What it makes |
| --- | --- |
| **Primitive Field** | A sphere, box or capsule that pulls, pushes along a direction or swirls; Shell, Growth and Delay make shock waves. |
| **Procedural Field** | Noise, a gradient or a radial push. |
| **Composite Field** | Two Fields wired together: Add, Multiply, Blend, Max, Min. |
| **SDF Field** | A signed distance to shapes or a baked SDF. |
| **Derived Field** | Lines of this scope: a CPU particle's ribbon, a topology, a curve Point Set. |
| **Particle Field** | The density, velocity or a custom attribute of one CPU or GPU particle system of this scope, gathered into a grid. A child scope reads its parent's: a parent's explosion sparks can push the child's debris (sample **FieldParentExplosion**). |

Differences from the World Field graph:

- **No tags.** A Local Field never reaches other effects. Physics and Linger (which write to the world) are not allowed: the build stops and says to use a World Field.
- **Field names are unique in the effect**, World and Local together.
- Collect nodes, Scene Depth and Simulation Fields stay in the World Field graph.

**Read a Local Field** by its name, like a World Field:

- **CPU particles:** the **World Field** node in a Spawn or Update stage (Add Node ▸ Field ▸ ◇ name lists the Local Fields this scope can read, then the World Fields).
- **GPU particles:** `worldField("Vortex:force", @Position)` or the World Field operation. The particle's Local Field card lists the Local Field graph Fields it can read.

The same scope rule applies: own scope and the scopes above. Reading a sibling's or a child's Local Field stops the build with the reader's and the Field's names.

**Timing.** Primitive, Procedural, Composite and SDF Fields are read in the same frame. A Derived Field reads the particles as they were at the start of the frame (the previous frame), so it is one frame late; the World Field node shows this. A Particle Field of a CPU system is one frame late the same way; of a GPU system it is gathered on the GPU and read back, 2–3 frames late (the node and the reader show it with the bytes a frame). A Local Primitive's time (Delay, Growth, Burst, Fade) counts from the start of the scope that owns it, so a parent's explosion timing is the parent's even when a child reads it.

## Read a field from GPU particles

1. Open the GPU particle. The **Local Field** card is at the top of its Flow.
2. The card lists every field visible from the particle's scope (its own scope first, then the scopes above). Check the outputs you want.
3. Each checked output becomes a field with a name (for example `velocity`), shown after the arrow.
4. In a kernel, read it with `sampleField("velocity", @Position)` or the **Sample Field** node. **Field Inside** tells whether a point is inside a fluid's grid.

A field name must not be the same as one of the GPU particle's own resources.

Uncheck an output to remove the field.

## Flow Map Field

A Flow Map Field gives particles a fixed velocity field painted in a texture. The texture's RG channels are signed-normalized velocity (0.5 = zero).

Select the node and set, in the Inspector:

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

- Fluids and Flow Map Fields are read by **GPU particles** only (a CPU read would need a GPU → CPU readback). The Local Field graph's Fields are read by CPU and GPU particles.
- A GPU particle reads the fields of at most **one Fluid 3D**.
- **Field Inside** cannot read a Flow Map Field; a flow map covers its whole rectangle.
