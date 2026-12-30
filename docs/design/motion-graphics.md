# Motion graphics: letters, logos and UI that move by the clock (#138)

Status, 2026-12-24: One by One with the sample `CpuOneByOne`, Preview Value, the manual section on `Progress` with its test, and the sample `CpuTextReveal` are written. The decisions are in §7. Statements marked **[code]** were read in this
repository at `4babe265c` or, for the Text card, on the branch of #116.

## In short

- **Most of what the issue asks for works today** with Point Sets, CPU particles, Fields and curves. `CpuTextBurst` (#116) lets a word gather and burst letter by letter.
- **What is missing is small:** a short way to say "one after the other", and a way to try a value of the game in the editor.
- **Playing backwards, stopping and jumping need no new system.** The game gives the effect one number, `Progress`. When the number falls, the movement runs back.
- So the earlier plan of #138 (Motion cards, play heads, clips, markers, a second clock) **should not be built**. §5 says why.
- **First stage:** a ready-made group **One by One**, and a sample in which the letters of a word come one after the other and go back.

## 1. The idea in LIBERA FX's words

| The idea | In LIBERA FX |
| --- | --- |
| Many copies of one thing | a Point Set, and one particle for each point |
| Something that moves, turns or colours all copies | nodes in the particle's Update |
| How strongly, by place | a Field's Influence as the weight of a Lerp |
| How strongly, by order | the number of the point or of the letter |
| Later for each copy | time − number × delay |
| Keys and curves | F-Curve, Ease |
| Drawing a line on | Start and End of a Sweep; the width or the material of a ribbon |
| From order to chaos | the same particle leaves its place: a formula, a Spring, or gravity |

**The one rule that makes it seekable:** the particle's Update works out its place from the *time* (or `Progress`) and its *number*, and never adds to its last place.
No Integrate Motion, no Spring, no Previous Value. Such an effect shows the same picture for the same number, however it got there.

## 2. What works today

| Wish | The graph | Seen in |
| --- | --- | --- |
| Letters that come one after the other | Text → Point Set; Emission: Point Set Count → Initial Burst; Update: Particle ID → Point Set Sample (Vertex) → Read Point Attribute `Letter` → × delay → Time − that → Smoothstep → Lerp | `CpuTextBurst` (#116) |
| Turn or throw a letter as a whole | Read Point Attribute `LetterCenter`; turn (Position − LetterCenter), then add it again | `CpuTextBurst` throws |
| Line by line, or across the word | `Line`, or UV0.x, in the place of `Letter` | – |
| A random order | Random Scalar with `Letter` wired into Seed, as the delay | – |
| Only a part of the letters | Step or Smoothstep on the number, or Select | – |
| Stronger near a moving place | World Field or Local Field → Influence → Lerp | `FieldActorSwarm` |
| From one shape to the next, with a delay for each | one Point Set for each shape, a Lerp for each step | `CpuDroneShowBreak`, `CpuLogoMorph` |
| A line that grows | Sweep, *End* as a pin, driven by a time | `DirectVine` |
| A ribbon that is drawn on | the ribbon's Render Graph: Step on Normalized Age against a time → Size | [Ribbon](../site/ribbon-renderer.md) thins a trail the same way |
| Order that breaks | the particle changes from its place to gravity | `CpuDroneShowBreak` |
| On a button or a result screen | a View Place | [ui-effects.md](ui-effects.md) |

The movement stands in the particle's Update and not in the Attribute Graph: a Point Set is built once, and Time is 0 there. The points are the places to go to.

### Backwards, stop, jump: one number from the game

An **Input Property** `Progress` (Float) goes into the CPU Particle through a **Particle Input**, and takes the place of Time in Update.

| The game wants | The game does |
| --- | --- |
| play | raises `Progress` from 0 to 1 |
| cancel half way and go back | lowers it again from where it is |
| pause, slow, fast | changes it more slowly, or not at all |
| begin on page 2 | sets it to 1 |
| know when it has arrived | it knows: it owns the number |
| from page 1 to 3 | its own decision: two numbers, or another effect |

Every engine already has a tool that moves a number over time and can turn round, with its own curves, states and events. The effect only shows the number. This keeps to the
rule that the game holds the states.

**Sparks do not run back**, and should not: a second particle system in the same effect lives by the effect's clock as always. **Compare** on `Progress` gives the Signal that starts it.

**One limit today:** a value cannot be set before Play ([game-api.md](game-api.md), stage A3). An effect that has to *begin* at `Progress` 1 shows its first step at 0.

## 3. What is really missing

| | What | How much it hurts | Answer |
| --- | --- | --- | --- |
| 1 | **"One after the other" is five math nodes**, built again in each graph. `CpuTextBurst` has the pattern twice | every such effect | a ready-made group, stage 1 |
| 2 | **An Input Property cannot be tried in the editor.** Its value is always the type's default ([Game I/O](../site/game-io.md)) | nobody can author by `Progress` without an engine | **Preview Value**, as Input Signal has it, stage 2 |
| 3 | **Letters are dots.** A solid letter cannot be drawn | the most visible difference to a real title | [text-points.md](text-points.md) stages 2 and 3, not here |
| 4 | **Solid letters that each move for themselves** | follows from 3 | stage 3 |
| 5 | **The number of letters** is no value: "from the last to the first" needs a number typed by hand | small | stage 3, with 4 |

**Not missing, although the issue lists it:**

- *Trim:* a Sweep has Start and End, a ribbon has its Render Graph. No setting is added to the ribbon.
- *Effector nodes (Plain, Random, Step, Delay, Target):* each is a Lerp with another weight. One by One gives the weight that is hard to build; the others are one or two nodes.
- *Range by letter, word or line:* attributes of the text. A `Word` number can join `Letter` and `Line` when someone needs it.

## 4. Stages

| | Content | Size | Needs |
| --- | --- | --- | --- |
| **1** | The group **One by One** and the sample **CpuTextReveal** | one module file, one sample, one section of the docs in EN and JA, tests; no engine code | the group: nothing. The sample: Text (#116, stage 1) |
| **2** | **Preview Value** on Input Property, with a slider for a Float | editor and converter, about 200 lines; no engine code **[code]** | nothing |
| 3 | **Solid letters that move one by one**, and the count of letters | own design first | letters as a shape (#116, stage 3) |

### Stage 1: One by One

A standard module, as *Start / Loop / End* is. It is a locked group of existing nodes: no new node, no new operation, and anyone can open it and look.

| Pin | Meaning | At first |
| --- | --- | --- |
| Time (in) | seconds, or `Progress` × the whole length; it must be wired | 0 |
| Number (in) | which one: `Letter`, Particle ID, Index | 0 |
| Delay (in) | seconds between one and the next | 0.1 |
| Duration (in) | seconds that each one takes | 0.5 |
| **Amount** (out) | 0 before its turn, 1 after it, in between while it moves | |

    Amount = saturate((Time − Number × Delay) ÷ max(Duration, 0.001))

- **Ease** or an F-Curve after Amount gives the character of the movement. It is not inside: this is where authors differ.
- *From the last to the first*, *from the middle* and *at random* are other numbers wired into Number. The docs show the three.
- It is pure math, so it works in Effect Graphs, particle stages and Render Graphs, on letters, models and ribbons alike.

**The sample CpuOneByOne** needs no text: 24 lights rise one after the other, stand, and leave in the same order. It does not use `Progress`.

**The sample CpuTextReveal** (last, with `Progress`; it needs the Text card of #116). The words LIBERA FX as points. From 0 to 1 each letter turns up around its own centre; from 1 to 2 the letters
turn to dust, the last one first, and drift off with a slow curl noise; then all of it goes back the way it came. Update reads only `Progress`; in the
sample a curve makes `Progress` from Time (up, wait, on, back, down), and its comment says what a game puts there instead. The user asked for the dust and chose, from two films (2026-12-24), that every letter goes and not only the last.

The dust needs no velocity. Its way is three steps through a **Curl Noise** that does not change with time: each step reads the flow where the last one ended. Each point enters the flow a little
beside its place, so neighbours leave together and part later. Spawn works the way out once and keeps the three places, the second at which the point lets go, and its colour as custom attributes
(14 numbers, 56 bytes a particle); Update moves the point along one smooth curve by `Progress`. So the same number gives the same place, and a falling `Progress` brings the dust home. The first form
asked four noises in every Update: 3.6 ms a frame for 3640 particles against 1.5 ms now (2026-12-24, median of 690 frames, Release, simulation only, other work on the machine).

**Tests:** Amount against numbers written by hand, before, during and after each turn, with Duration 0; the same `Progress` reached from below and from above gives the same
places, bit for bit (written with the lights of `CpuOneByOne`, `--common-modules`); the sample becomes a past asset.

`CpuTextBurst` should then use the group too, so the two samples do not teach two ways.

### Stage 2: Preview Value

**Since #424 (2026-12-24) this is the Initial value:** the preview and the game start with the same number, and it is exported. How a change reaches the preview
is as below.

Input Signal already has a **Preview Value** that is never exported. Input Property gets the same: the value it has in the preview until the game sets one. For a Float the Inspector shows a
slider, so the author pulls `Progress` to and fro and sees the letters come and go.

How a changed number reaches the running preview:

- Without extra work the editor compiles and sends a new package. That works in every engine, but the preview starts over with every step of the slider.
- So `PackageParameterDelta` has one more case: the Preview Value of a root Input Property is the value of the node the property becomes. The node keeps its ID, so the
  message that carries other changed numbers can carry it. A card inside a group still sends a new package.
- The value is written to the same place as a value the game sets: the last one wins.
- **A fault that was there already is repaired with it.** The engines start over with the last package they got, and a number that was changed after it is not in that package. So
  when the preview looped or was scrubbed back, the old number came back; this was read in the code and not seen in an engine. The editor now sends a package, not only the time, when the time
  goes back after such a change.
- **A limit:** a slider in the Inspector gives its value when the mouse is let go, so the preview changes then and not during the drag. This is so for every slider.

It does not run by itself in this stage. The Motion graph ([motion-graph.md](motion-graph.md)) could move it later; that would be decided when it is missed, and then as the only way.

## 5. What should not be built

| Earlier idea (#138, 2026-12-11) | Why not |
| --- | --- |
| **A Motion card and graph in each scope**, with a Point Set as output | A second place that moves points, beside particles. What it adds, a movement that depends only on the time, is a way to write Update (§1) |
| **A play head of its own, "direction and dt", seek, stop at a marker** in the C ABI and three engines | One Input Property does all of it. The game API was decided without seek (#290); a second clock beside it would have to be explained, tested and kept in step for ever |
| **Clips and markers in the effect** | The game's own animation tools have both, and #370 already puts effects on their timelines. Two lists of the same names would drift apart |
| **A table of transitions, or a state machine** | The game holds the states |
| **"Evaluation without state" as a mode** that the compiler guarantees | No author asked for it, and it splits every node into two kinds. If a warning is ever wanted, one sentence on the particle is enough: "This Update remembers something, so it cannot run back" |
| **Effector cards** beside Attribute cards | A third kind of card for what a Lerp does |
| **Velocity that is handed over** from the ordered to the free particle by a derivative | The author can give the speed. `CpuDroneShowBreak` breaks convincingly without it |

A stage that is not built costs nothing later: none of the above needs a place kept in the file format or the ABI.

## 6. How it meets other work

- **#116:** gives letters and their attributes. Stage 1 here is the first use of them that is not a burst.
- **#125:** a View Place shows the result in a UI. Nothing here knows about UI.
- **#290 (game API), stage A3:** values before Play remove the limit in §2.
- **#76 (long preview and seeking):** the editor still plays an effect again from the start after a seek back. An effect that follows `Progress` does not need it.
- **#370:** a clip may start and end such an effect. Moving `Progress` from the engine's timeline needs the initial values of A3 as well ([clips.md](clips.md)).

## 7. Questions and what was decided

These are decisions of the coordinating agent, taken by the recommendation while the user was away (2026-12-23). They are not the user's words; the user may change them.

1. **May `Progress`, one number from the game, replace the plan with play heads, "direction and dt", clips and markers?** Decided: yes, as recommended. This replaces a part of the
   user's own plan of 2026-12-11, so it is built last and in commits of its own, which can be dropped without touching the rest.
2. **One by One as a ready-made group and not as a node?** Decided: a group with a sample. Shown to the user on 2026-12-23, no objection. If authors open it again and again to change it, it can become a node.
3. **Should Preview Value for Input Property come before the release candidate?** Decided: yes.
4. **Close #138 after stages 1 and 2**, and let solid letters that move one by one be an issue of its own once letters are shapes? **Open.** Only the user closes #138.
