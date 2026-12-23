---
title: One after the other
---

# One after the other

Letters that come in one by one, a row of lights that rises like a wave, logos that leave in order: many copies of one thing do
the same movement, each a little later than the one before it. The standard module **One by One** gives each copy its own part of the time.

## The module

Add **One by One** from the node menu (**Standard Modules**). It is a [group](groups.md) of ordinary math nodes, so it works in the Effect Graph, in particle stages, in GPU
kernels and in a CPU Render Graph.

| Pin | Meaning | At first |
| --- | --- | --- |
| **Time** (in) | seconds since the movement began. Wire it: **Time**, or a time you made | 0 |
| **Number** (in) | which copy this is, from 0: **Particle ID** − 1, or the attribute `Letter` of a text | 0 |
| **Delay** | seconds between one copy and the next | 0.1 |
| **Duration** | seconds that each copy takes | 0.5 |
| **Amount** (out) | 0 before its turn, 1 after it, and in between while it moves | |

Use **Amount** as the last input of a **Lerp**: from the place where the copy waits to the place where it stands. An **Ease** node or an F-Curve
between the two gives the movement its character.

## The sample

`CpuOneByOne` has 24 lights. They rise one after the other, stand, and leave in the same order. The particles are born once and never die; Update works out
each place from the time and the number.

## Other orders

Change what goes into **Number**. For *N* copies:

| Order | Number |
| --- | --- |
| From the first to the last | the number |
| From the last to the first | *N* − 1 − the number |
| From the middle to both ends | **Abs** (the number − (*N* − 1) ÷ 2) |
| At random | a **Random Float** from 0 to *N* − 1 |

## Keep it free of memory

Work out the place from the time and the number only, and do not add to the last place: no Integrate Motion, no Spring, no Previous Value. Then the
same second always shows the same picture, also after you scrub the timeline.
