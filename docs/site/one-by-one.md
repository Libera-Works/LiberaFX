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

## The samples

`CpuOneByOne` has 24 lights. They rise one after the other, stand, and leave in the same order. The particles are born once and never die; Update works out
each place from the time and the number.

`CpuTextReveal` does it with the letters of a word, twice. First they stand up one after the other, and after about a second the word can be read. Then they turn
to dust, the last letter first: the points let go at one edge and drift off with a slow swirl. After that everything comes home the way it went. Its
particles are the points of a [Text](point-sets.md#text) card: `Letter` goes into **Number**, and each letter turns around its own `LetterCenter`.
`Letter` does not count spaces, so nothing waits for the gap between two words.

Update reads one number, `Progress`, from a curve: 0 is nothing, 1 the whole word, 2 the word gone. The way back is the same movement with a falling number, for the dust too.

## Other orders

Change what goes into **Number**. For *N* copies:

| Order | Number |
| --- | --- |
| From the first to the last | the number |
| From the last to the first | *N* − 1 − the number |
| From the middle to both ends | **Abs** (the number − (*N* − 1) ÷ 2) |
| At random | a **Random Scalar** from 0 to *N* − 1 |

## Backwards, stop, jump: one number from the game

A game often wants to turn round half way, wait, or begin with everything in place. Give the effect a number instead of the time:

1. Put an [Input Property](game-io.md) in the Effect Graph, a Scalar with the name `Progress`.
2. In Update, put a **Particle Input Scalar** in the place of **Time**. It becomes a pin on the CPU Particle node; wire the property to it.
3. Pull the property's **Initial value** in the Inspector, and the copies come and go.

| The game wants | The game does |
| --- | --- |
| play | raises the number |
| turn back half way | lowers it again from where it is |
| pause, slower, faster | changes it more slowly, or not at all |
| everything in place at once | sets the last number |

The number is in seconds here, as **Time** was. For a number from 0 to 1, multiply it by the length of the whole movement:
(*N* − 1) × **Delay** + **Duration**. Every engine has a tool that moves a number over time and can turn round; the effect only shows the number.

**Dust that comes home.** Dust usually moves by its velocity, and then it cannot go back. In `CpuTextReveal` its place is worked out from the number alone.
Spawn walks three steps through a **Curl Noise**, each step from where the last one ended, and keeps the three places as [custom attributes](cpu-particles.md) of the
particle. Update moves the point along a smooth curve that follows them: a larger number is further along the same way, a smaller one is on the way home.

**A flow that does not change with time is worked out once, at birth.** Asking the noise again in every frame gave the same places, and the whole effect took more than twice as
long. The same goes for everything else that never changes: the second at which a point lets go, and its colour.

In Spawn, the group **When it lets go** has the seconds between two letters, and **Its way with the flow** has the size of the swirls and the distance. Select the group and change
them in the Inspector. With as many seconds between two letters as the whole drift takes, only the last letter goes.

Sparks do not fly back. Give them a second particle system in the same effect, which lives by the time as always.

A value cannot be set before the effect plays, so an effect that begins at the last number shows its first step at 0.

## Keep it free of memory

Work out the place from the time and the number only, and do not add to the last place: no Integrate Motion, no Spring, no Previous Value. Then the
same second always shows the same picture, also after you scrub the timeline, and the same `Progress` too.
