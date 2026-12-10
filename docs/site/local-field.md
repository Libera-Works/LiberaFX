---
title: Local Field
---

# Local Field

> **Audience:** Effect Artists & Designers — pass fluid velocity or flow maps between graphs inside the same effect.

A **Local Field** is spatial data that one effect makes and reads itself, such as the velocity of a fluid that moves the effect's own GPU particles. Unlike a [World Field](fields.md), it is not shared with other effects.

![Local Field scope hierarchy: Root, Spawnable Group A, nested B, and isolated sibling C](images/diagrams/local-field-scopes.png)

<details class="page-toc" markdown="1">
<summary>On this page</summary>

- [Open the Local Field screen](#open-the-local-field-screen)
- [Scopes: who can read what](#scopes-who-can-read-what)
- [Add a field](#add-a-field)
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

The scopes are the root of the effect and every **Spawnable Group** inside it.

- A scope can read its **own** fields and the fields of **every scope above it** (its parent, the parent's parent, up to the root).
- It cannot read a **sibling's** fields or a **child's** fields.

For example, with *Root › A › B* and *Root › C*: particles in B can read fields of B, A and Root; particles in C can read fields of C and Root, but never A's or B's. The column header of a nested scope lists what it also sees ("Also sees: A, Root").

At run time each spawned instance remembers the instance that spawned it, so a child always reads the field of **its own** parent instance, even when the parent template has several live instances.

## Add a field

Under each column:

| Button | Adds |
| --- | --- |
| **+ Fluid 2D** | A [2D fluid](fluid-2d.md). Publishes Velocity, Density and Temperature. |
| **+ Fluid 3D** | A [3D fluid](fluid-3d.md). Publishes Volume Velocity, Volume Density and Volume Temperature. |
| **+ Flow Map** | A [Flow Map Field](#flow-map-field) from a texture. Publishes Flow velocity (m/s). |

The new node goes into that scope's graph (the root Effect Graph or the Spawnable Group). Each addition is one undoable step. Click a fluid card to open its **Fluid Flow**; click a Flow Map card to select it and set it in the Inspector.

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

**Baking the texture from a World Field.** Set **Bake from World Field** to the name of a World Field of this effect (wind, a vortex, a Simulation Field…), choose the time and the plane height (the axis that is neither U nor V), and press **Bake Texture** in Node Properties. The editor runs the effect from 0 s to that time, samples the field's push on the world rectangle, writes `Baked/<node name>.png` next to the saved project (RG = U, V, 0.5 = zero; the first image row is V minimum) and an `.lfxbake` file with the exact values, and sets **Scale** to the strongest push it found. Import the PNG into the engine as a linear (not sRGB) texture and point **Texture** at it. The command line does the same with `LiberaFxConverter bake <project> <out.png> --flow-map <node name>`, and the assistant with `libera_field_bake`. Something in the effect must read a Field while baking.

When the effect is built, each particle that reads a Flow Map Field gets the texture as its own flow map resource, with the same name as the field. Runtimes see an ordinary flow map, so nothing extra is needed in the engine.

## Limits

- Only **GPU particles** read Local Fields. CPU particles cannot (that would need a GPU → CPU readback).
- A GPU particle reads the fields of at most **one Fluid 3D**.
- **Field Inside** cannot read a Flow Map Field; a flow map covers its whole rectangle.
