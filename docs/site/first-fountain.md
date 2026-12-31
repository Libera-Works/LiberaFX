---
title: Build your first fountain
---

# Build your first fountain

Make small glow particles rise, curve downward under gravity and disappear.
First explore the bundled sample, then build a simple version from an empty graph. Neither route requires code.

## Before starting

- Finish the [engine connection walkthrough](production-workflow.md) so you can see rendered particles.
- Keep [Your first tour of the editor](workspace-tour.md) nearby if the panels are unfamiliar.

## Route A: explore the sample

### 1. Open your own copy

Choose **Window → Local projects**, double-click `CpuFountain`, then **Save As** `MyFountain.lfxproj`.
The document opens on its root cards; on the **Effect Graph** card, choose **Edit Graph**.
The Effect Graph contains `Fountain` (a **Particle** card), `Glow texture`, `Glow material`, `Owner Matrix` and a guide comment.

![CpuFountain Effect Graph in the editor showing Fountain, Glow texture, Glow material, and Owner Matrix](images/editor/workspace-graph-en.png)

### 2. Change the amount

1. Double-click `Fountain` to open its Flow.
2. On the **Emission** card, choose **Edit Graph**.
3. Select **Emitter Rate** and change **Particles / second** from `300` to `60`.
4. In the transport bar, set **Preview range** to `0`–`600` and **FPS** to `60`, then play.

**Check:** fewer particles are born and individual paths become easier to follow.
The particle's **Particle capacity** is a limit, not an emission rate; raising it alone does not create more particles.

The same graph has **Emission Start → Then → Initial Burst**, with Count `0`: the fountain is continuous and never emits a batch at once.
For one burst when the particle starts, set **Particles / second** to `0` and the Initial Burst **Count** to, say, `200`, or open `CpuRadial`, which is built that way.
See [Continuous, one-shot or on a Signal](cpu-particles.md#continuous-or-burst).

### 3. Change the upward speed

1. Use the breadcrumb to return to the Flow, and choose **Spawn → Edit Graph**.
2. Select the node named `Upward velocity`.
3. Change the Y component of **B** from `7.4` to `5`; keep X and Z at `0`.

**Check:** the fountain reaches a lower height. Y is up in the effect, for every engine.
`Spread` controls how far the particles fly apart: X and Z sideways, Y up and down. Change one setting at a time.

### 4. Change gravity

1. Return to the Flow and choose **Update → Edit Graph**.
2. Select `Velocity + gravity` (an **Integrate Motion** node).
3. Change **Acceleration** Y from `-9.81` to `-4`.

**Check:** particles fall more gently. Zero disables gravity.

### 5. Change size, lifetime and fade

Return to Spawn. On `Glow diameter`, change the value from `(0.2, 0.2)` to `(0.1, 0.1)`.
On `Particle lifetime`, change the value from `1.6` to `0.8`.
In Update, `Fade out curve` fades each particle over its life.

**Check:** the particles are smaller and disappear sooner.
Spawn settings apply to particles born after the edit. Stop and replay for a clean comparison.

### 6. Find the glow texture

Back in the Effect Graph, double-click `Glow texture`. It generates a soft round glow, so no image file is needed.
`Glow material` turns it into a material, which is connected to the Fountain's Sprite renderer.

### 7. Inspect timing and movement

Set **Speed ×** to `0.25`, inspect the arc and fade, then restore `1`.
Under **Preview motion**, select **Circle** or **Sphere** to see the effect while its owner moves, or **Drag by hand** to move it yourself ([Preview motion](editor-reference.md#preview-motion)).
This works because `Owner Matrix` is wired to the Fountain's **Emitter Matrix**: particles are born at the moving owner and then fly on in world space. Save your work.

You have now found the controls for emission, initial velocity, gravity, size, lifetime and appearance.

## Route B: build from an empty graph

![Anatomy of CpuFountain: Emission, Spawn, Update, Render and parabolic trajectory](images/diagrams/first-fountain-anatomy.png)

### 1. Add Particle

Choose **File → New**, then on the **Effect Graph** card choose **Edit Graph**. Search the Node List for **Particle** (or choose **New CPU Particle** in the canvas menu) and drag it into the graph.
A new **Particle** already works: it emits 30 particles per second that rise at 2.5 m/s, fall under gravity and live 1.5 seconds.

### 2. Change the amount

Double-click it, choose **Emission → Edit Graph**, and set **Particles / second** on **Emitter Rate** to `120`.

### 3. Change speed, lifetime and size

Return to the Flow and choose **Spawn → Edit Graph**. The values connected to **Spawn output** set each new particle:

- Velocity: add a **Random Vector3** node, set **Min XYZ** to `(-0.7, 4.5, -0.7)` and **Max XYZ** to `(0.7, 5.5, 0.7)`, and connect it to **Velocity** in place of the Vector3 node. Each particle then flies in a direction of its own. With one fixed value they all follow each other in a line and look like a still post.
- Life: `2`
- Size: `(0.1, 0.1)`

### 4. Check gravity

Open **Update → Edit Graph**. **Integrate Motion** moves the particles; its **Acceleration** `(0, -9.81, 0)` is gravity.

### 5. Choose the appearance and play

In the Effect Graph, add a **Procedural Texture** and a **Procedural Material**. A new texture is already a round glow; double-click it to change the picture. Connect its output to the material's **Texture 0**. Connect the material to the Particle's **Sprite Renderer: Material** pin. Renderers have no texture pin; textures always reach them through a material.

To make the fountain follow the actor that plays it, add an **Owner Matrix** node and connect it to the Particle's **Emitter Matrix**. Without it, the particles are born at the world origin.
Save, then play in the connected engine preview.

**Check:** 120 small particles per second travel upward, curve downward and disappear after two seconds.
They do not fade out: compare Route A's sample, whose Update graph lowers the opacity over the lifetime.

Next: [make a hit effect](first-hit.md) that plays once, or [your first fire](first-fire.md), with numbers for flames, sparks and smoke.

## If the result is unexpected

| Symptom | Check |
| --- | --- |
| The graph opens but nothing is drawn | Engine connection, preview window and playback state. |
| The fountain stays at the world origin | **Owner Matrix** is connected to **Emitter Matrix**. |
| The Emission, Spawn and Update cards are missing | Double-click **Particle** from its parent graph. |
| A new node has no effect | Its output is connected to **Spawn output** / **Update output**. |
| Particles do not rise | Spawn velocity has positive Y. |
| Particles never fall | Update acceleration has negative Y. |
| Particles disappear too early | Spawn Life; this is different from the timeline's End. |
| Particles look like plain squares | The renderer has no material connected. |
| Capacity is exceeded | Reduce rate or lifetime, or increase capacity. A useful estimate is rate × lifetime. |

Continue with the [Particles guide](cpu-particles.md), [window tour](workspace-tour.md) or [node reference](node-reference.md).
