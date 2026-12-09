---
title: Read Afterimage Gate
---

# Read Afterimage Gate

Open `Assets/Samples/AfterimageGate.lfxproj` to follow a violet ring and later cyan
afterimages. Learn **Sequence, Delay, Spawnable Group, Time and Life Time**.
Try [the fountain](first-fountain.md) first if you are new to particles.

The graph can be read without an engine. Its supplied model references target Unreal;
the rendering steps below use Unreal's dedicated preview.

## 1. Follow the two Signals

1. Open the sample and use **File → Save As** to keep your own copy. On the **Effect Graph** card, choose **Edit Graph**.
2. Find **Ignite** (an **On Start** node), then follow its Signal into **Sequence** (`Split the cue`).
3. One branch spawns `Violet gate`, the ring of 18 segments. The other passes through **Delay**
   (`Wait 0.55 seconds`) before spawning `Cyan afterimages`, 12 streaks.
4. Open each Spawnable Group. **Time** starts when that instance is created;
   **Life Time** sets how long it lives (1.8 s for the ring, 1.05 s for the afterimages).
   Each segment is a **Direct Draw** of an Unreal stock Sphere, moved and tapered over time.

[![Afterimage Gate's graph and timeline in the editor](../images/afterimage-gate-editor.png)](../images/afterimage-gate-editor.png)

This image shows the editor graph, not engine rendering. It was captured with an older layout:
the graph is now reached from the root cards, and the panel names differ.

## 2. Compare the timing

Change only Delay, then replay the same range. The second cue moves while the first
remains unchanged. Undo to compare. Use `Ctrl+P` to find a node if you lose your place.

## 3. Preview in Unreal

Install the [Unreal SDK](production-workflow.md#unreal). In Unreal, open
**Window → LIBERA FX Preview** and select **Connect to Libera**. In LIBERA FX, set **FPS** to `60`
and **Preview range** to `0`–`144`. Play or scrub; around frames **54–63**, both parts can be seen together.
Frame the ring face-on.

The segments are placed with **Transform** nodes in world coordinates; the sample does not use
**Owner Matrix**, so the gate appears near the world origin wherever the effect is played.
To attach it to an actor, multiply each placement by an **Owner Matrix**.

The live preview uses Unreal's stock Sphere and an explicit preview material.
Offline `.lfxp` playback needs engine asset bindings; the transient preview material
is not an exported Unreal asset.

Continue with [Graph fundamentals](authoring.md) or [Connect and deliver](production-workflow.md).
