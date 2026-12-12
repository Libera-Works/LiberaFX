---
title: Time and determinism
---

[Documentation home](index.md) · [SDK and runtime reference](engine-integration.md)

# Time and determinism

This page is the promise LIBERA FX makes about time and repeatable results.

## How time reaches an effect

Each frame the engine calls the effect with two numbers:

* **time**: the seconds since the effect started, never going back. A frame
  whose time is earlier than the last one is refused.
* **frame delta**: the length of the frame. It may be 0 (a paused frame).

Effect time is built from the change in **time**, multiplied by the effect's
time scale. Nothing in the runtime caps a long frame: a one-second hitch is one
one-second step. Fluids split a long frame into equal substeps up to their
substep limit and drop the rest; warmup runs in 1/60 s chunks.

## What is promised

![Time and determinism: identical steps produce bit-identical CPU results, seeks replay from t=0, timeline loops do not rewind effect time](images/diagrams/time-determinism-steps.png)

| Promise | Scope |
|---|---|
| **Same steps, same result** (promised) | The same package, the same game inputs and the same sequence of (time, delta) give identical CPU results: particles, effect graph values, Signals, spawned instances. |
| **Replay reproduces a frame** (promised) | Starting again from zero and repeating the same steps reproduces any frame exactly. A seek in the editor works this way. |
| **Worker threads do not change results** (promised) | Running effects on multiple worker threads gives the same results as running them one by one. |
| **Effect time does not rewind on a loop** (promised) | When the editor timeline loops, only the displayed time goes back; the effect keeps running. See [Timeline and transport](editor-reference.md#timeline-and-transport). |
| **Instance seeds are stable** (promised) | Each spawned instance gets a stable seed, so a replay spawns the same random values. |
| **Time does not drift** (promised) | Time is counted in exact ticks. A Delay, a timeline key or a Life Time that is a whole number of frames ends on that frame after any length of play, and ages and phase times stay exact. See [Long play](large-worlds.md#long-play). |
| **Position does not change the result** (promised) | An effect far from the world origin gives the same CPU results as at the origin. See [Large worlds](large-worlds.md). |

## What is not promised

* **Different steps give different results.** 60 frames of 1/60 s and
  30 frames of 1/30 s cover the same second but are not equal. A frame rate
  change, a hitch or a different preview speed changes the result slightly.
* **The editor's continuous play and a seek use different steps.** Continuous
  play uses the real frame lengths; a seek replays in 1/60 s steps. They agree
  closely but not bit for bit.
* **GPU particles** repeat on the same GPU and driver, but their random values
  also depend on the frame count, and they do not match CPU particles.
* **Across platforms and compilers** minor numerical differences can occur.
* **Inputs the replay cannot know**: Signals sent by hand from the editor,
  values sent by the game, the camera, scene depth and engine physics are not
  recorded. A replay without them can differ.

## For game code

* Pass a time that only goes forward, and the real frame delta.
* For a repeatable effect (a replay system, a cutscene), feed the same steps
  and the same inputs; a fixed frame rate makes this easy.
* To restart an effect, play it again; do not move time backwards.
