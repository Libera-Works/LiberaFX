---
title: Read Fireworks
---

# Read Fireworks

Open `Assets/Samples/Fireworks.lfxproj` to follow two rockets and their bursts.
Learn **On Start, Sequence, Delay, Spawnable Group and Life Time**.
Try [the fountain](first-fountain.md) first if you are new to particles.

You can read the graph without an engine, and the sample needs no imported assets. The editor draws no particles itself: to see the
fireworks, [connect an engine](production-workflow.md) and open its preview.

## 1. Follow the two Signals

1. Open the sample and use **File → Save As** to keep your own copy. On the **Effect Graph** card, choose **Edit Graph**.
2. Find **Ignite** (an **On Start** node), then follow its Signal into **Sequence** (`Split the cue`).
3. Output 1 spawns `Launch` at once: the first rocket. Output 2 passes through **Delay**
   (`Wait 0.7 seconds`) and spawns `Launch` again: the second rocket. Both are instances of the same Spawnable Group.
4. `Launch` sends **Destroy (natural)** when it ends. That Signal spawns `Burst`, so every rocket gets a burst of its own,
   without a second Delay. `Burst centre`, the group's matrix output, tells the burst where the rocket ended.
5. Open each Spawnable Group. **Life Time** sets how long an instance lives (1.2 s for `Launch`, 2.5 s for `Burst`).

## 2. Compare the timing

Set **FPS** to `60` and **Preview range** to `0`–`270`, and play. The rockets start at frames 0 and 42; they burst at
frames 72 and 114.

Change only the Delay, then replay the same range. The second rocket and its burst move together, while the first
remains unchanged. Undo to compare. Then change the Life Time of `Launch`: both bursts move, because they wait for the
end of the rocket and not for a time. Use `Ctrl+P` to find a node if you lose your place.

The stars of the two bursts are not the same: every instance of a Spawnable Group has random numbers of its own.

Continue with [Graph fundamentals](authoring.md), [Signals and lifecycle](signals-and-lifecycle.md) or
[Connect and deliver](production-workflow.md).
