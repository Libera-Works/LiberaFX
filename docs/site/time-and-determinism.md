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
substep limit and drop the rest. Water first takes longer
substeps, so it keeps its speed at 30 frames per second with the settings of the presets. An effect with a
[fixed step](#fixed-step) instead runs whole steps of its own length.

### When the first particles appear {#start-step}

Play runs a **start step** at time 0 with a frame delta of 0. Everything the
effect does at time 0 happens there: a burst at time 0 is born, on CPU and GPU
particles alike, and no time passes, so the particles stand where they were
spawned. Each engine frame after Play then advances by its own delta. Unreal,
Unity and Godot all do this, so the first particles appear in the Play frame
in every engine, at the same place, and move by the same amount each frame
after it. In Unreal and Unity an effect that reads skinned-mesh sources runs its
start step in the first frame instead, once the source has published its first
pose.

### Start as if it had already played: Effect Warmup {#effect-warmup}

Smoke that already stands, rain that already falls: click empty space on the
root and set **Effect Warmup** in the Inspector. With a warmup of 3 s the
effect shows at any time what it shows 3 s later without one: the same
particles, groups, Delays and Life Time.

* **It normally runs in the first frame**, in steps of 1 / **Subdivisions (FPS)**,
  or of the [fixed step](#fixed-step) when the effect has one. At most 1200
  steps are allowed (20 s at 60). An effect with 900 CPU
  particles needs about 3 ms for 3 s on a desktop PC.
* **Slow things need few steps.** The snow of the sample `WeatherSnow` falls and lies for 16 s before the first frame, with 5
  steps a second: 80 steps instead of 960.
* **The game hears nothing of it.** Signals to the game that fall into the
  warmup are not sent. The owner stands at its starting place, and the game's
  values are those of the start. Fields of other effects are not felt yet.
* **Particles on the GPU are warmed up too.** When that is a lot of work, such as
  1200 steps, it goes on over the next few frames so that the game does not
  stop. The effect is not shown until it is ready, and begins then. Signals that
  you send in the meantime wait until then.
* **Fluids are not warmed up.** They start at the beginning, and **Graph problems**
  names them. The same goes for the line of a **Trail** ribbon: it remembers only
  the frames that were drawn, so it grows from the start.
* A Spawnable Group has no warmup of its own, and an Effect node plays its
  effect from the beginning.

## What is promised

![Time and determinism: identical steps produce bit-identical CPU results, seeks replay from t=0, timeline loops do not rewind effect time](images/diagrams/time-determinism-steps.png)

| Promise | Scope |
|---|---|
| **Same steps, same result** (promised) | The same package, the same game inputs and the same sequence of (time, delta) give identical CPU results: particles, effect graph values, Signals, spawned instances. |
| **Replay reproduces a frame** (promised) | Starting again from zero and repeating the same steps reproduces any frame exactly. A seek in the editor works this way. |
| **Worker threads do not change results** (promised) | Running effects on multiple worker threads gives the same results as running them one by one. |
| **Effect time does not rewind on a loop** (promised) | When the editor timeline loops, only the displayed time goes back; the effect keeps running. See [Timeline and transport](editor-reference.md#timeline-and-transport). |
| **Instance seeds are stable** (promised) | Each instance has a seed: a play gets one from [Use Seed](#seeds), and what it spawns gets others made from it. The same seed gives the same random values, so a replay spawns the same effects, and instances with other seeds vary. See [GPU random numbers](gpu-particles.md#random). |
| **Time does not drift** (promised) | Time is counted in exact ticks. A Delay, a timeline key or a Life Time that is a whole number of frames ends on that frame after any length of play, and ages and phase times stay exact. See [Long play](large-worlds.md#long-play). |
| **Position does not change the result** (promised) | An effect far from the world origin gives the same CPU results as at the origin. See [Large worlds](large-worlds.md). |

## Fixed step {#fixed-step}

An effect can choose to run its simulation in fixed steps, so the same effect
looks the same at any frame rate. It is **off by default**; turn it on in the
effect's settings (**Fixed Step** card in the Inspector of the effect root) or
with the MCP tool `libera_fixed_step`.

| Setting | Values |
|---|---|
| **Simulation rate** | Off (one step per frame, the default), 30, 60 or 120 Hz. |
| **Max steps per frame** | 1 to 16 (default 4). |

* Each frame adds its time (times the time scale) to an account, and the
  simulation runs as many whole steps of 1/rate s as the account holds. 60 Hz at
  144 fps runs a step on some frames and none on others; at 30 fps it runs two
  per frame. After the same total time the result is the same, bit for bit.
* A frame that would need more steps than the maximum runs the maximum and
  **drops** the rest of its time: after a long hitch the effect falls behind
  instead of making the frame slower still.
* Drawing is **interpolated** between the last two steps, so motion stays
  smooth when the step rate is below the display rate (a 30 Hz effect on a
  144 Hz display). The price is a constant delay of one step: what you see is
  one step behind the simulation (33.3 ms at 30 Hz, 16.7 ms at 60 Hz, 8.3 ms at
  120 Hz). Without interpolation the delay jumps between 0 and one step and
  motion stutters. Positions, age, colour, size and rotation are mixed; a
  particle born or reused in the last step is drawn as it is. Ribbons on CPU
  and GPU particles follow the mixed positions; ribbons on a Field or a
  Point Set draw the last step. Only drawing
  changes: the simulation is the same either way.
* **Trails between steps**: the newest point of a Trail follows its particle
  every frame; **Length (seconds)** shortens the tail once per step. A GPU
  ribbon keeps the links of the last step (**Break longer than**, neighbours,
  Custom Topology) until the next one, and its trail holds the position of
  every step. A CPU ribbon finds its links again every frame, and its trail
  holds the positions that were drawn, so the two can differ a little in sharp
  turns and where a link is about to break.
* An effect **attached to a moving owner** stays on it while interpolating:
  a renderer whose Draw Matrix is the Owner Matrix, or the Owner Matrix times a
  matrix that does not read the owner (Matrix Multiply or Transform with the
  Owner Matrix in **Parent**), is drawn at the owner's present pose every
  frame, with its particles still mixed between steps inside it. A Draw Matrix
  built from part of the owner (its position only, say) keeps the pose of the
  last step. Particles **emitted** at the owner in world space are
  [spread along its way](cpu-particles.md#births-along-the-way), also when one
  frame runs several steps; only a **Burst** is placed once per step.
* A game can turn interpolation off per effect, to draw the last step:
  Unreal `ULiberaEffectComponent::SetRenderInterpolation(false)` (C++),
  Unity `LiberaFxEffect.RenderInterpolation = false`, Godot
  `LiberaFxEffect.render_interpolation = false`, custom engines
  `libera_spawnable_host_set_render_interpolation(host, 0)`. An attached effect
  then follows its owner only on the frames that run a step. Without interpolation, choose a step rate at or above
  the frame rate you show, or motion moves in steps.
* Everything runs in fixed steps: CPU particles, CPU topologies and
  constraints, the World Field, the effect graph, Signals, the timeline, Delays,
  spawned instances, and on the GPU the **particles**, their topologies and
  Field reads and the **fluids**. The engine runs the GPU once per step with
  that step's spawns, bursts and emitter position, so a burst in the middle of
  a 30 fps frame is born in the same step as at 60 fps. The results (CPU
  particles and the GPU particle buffer) are bit-identical at 30, 60 and
  144 fps in Unreal, Unity and Godot.
* To see an effect at a game's frame rate, type it in **Game FPS** on the
  timeline (for example 30): the preview then plays in whole frames of that
  rate. Leave it empty to play at the editor's own rate.
* The effect root's setting covers the whole effect, its Spawnable Groups
  included.
* Real Time nodes read the simulation's clock, which runs behind the engine's
  clock by the time not yet stepped and by any dropped time.

## Looks that repeat, looks that vary {#seeds}

All random numbers of a play come from one number, its **seed**. The effect says where the seed comes from. Click the empty space of the Effect Graph and look for **Random numbers** in the Inspector (MCP: `libera_seed`):

| Setting | Each play | Use it for |
|---|---|---|
| **Use Seed** on (the default), **Seed** 0 | looks the same; another number gives another look | cutscenes, effects you tune by eye |
| **Use Seed** off, **Random from**: **Shared (game)** | takes the next seed of the running game | explosions and hits that should vary, and still repeat in a replay |
| **Use Seed** off, **Random from**: **Truly Random** | gets a seed that nobody can predict | menus, decoration |

Spawnable Groups and effects inside the effect get seeds of their own, made from the seed of the play. So ten sparks from one group differ, and all ten repeat with the play. A group or an Effect node can choose otherwise with its own **Random from**: **Always the same (its Seed)** makes all its copies alike, at every play, and **Truly Random** makes them differ at every play.

**One particle system can differ from the rest.** Each Particle card has **Random from** beside its **Seed**:

| **Random from** | The particles, and the Random nodes of their Emission |
|---|---|
| **Effect** (the default) | follow the seed of the play |
| **Always the same (its Seed)** | look the same at every play and in every copy of the effect; only the system's own **Seed** counts |
| **Truly Random** | change at every play, also in an effect with a fixed seed |

**One random value can differ too.** The Random nodes (Random Float, Random Int and the others) have **Random from** under Details:

| **Random from** of a Random node | The value |
|---|---|
| **As what it is in** (the default) | follows the effect, or the system or group it is in |
| **Always the same** | is the same at every play |
| **Shared (game)** | changes at every play, and comes back in a replay |
| **Truly Random** | changes at every play, and nobody can predict it |

So an effect with a fixed seed can keep its look and only pick another colour each time. In the Spawn and Update of a Particle every particle still has a value of its own. With **Shared (game)** in a Spawnable Group, all copies of one play get the same number. In a Render Graph, a Custom Topology and Point Attributes the choice is not there: make the number in Spawn and pass it on as an attribute.

**Noise** keeps the pattern of the **Seed** you type. For another pattern at each play, wire a **Random Int** into its Seed. The **Seed** of a Procedural Field takes one as well, in the Field graph. The noise in the forces of a fluid has a check box for it: **Another pattern at each play**.

Two systems with the same **Seed** and the same **Random from** draw the same numbers. A system you add or paste therefore gets a **Seed** that no other system of the effect has. Type the same one twice if two systems should match.

A **Truly Random** system reaches further than its own particles. What reads them (Particle Points, Event Points, a Particle Field) or their Signals changes at every play too. The Inspector names those cards. A part of the effect that reads GPU particles does not repeat exactly even with fixed seeds, because the values arrive a few frames late.

A placed effect can decide for itself: turn on **Override Seed** and type a **Seed**. It wins over the setting of the effect, and its **Truly Random** systems then repeat with that seed too. A cutscene can place one effect three times with the seeds 1, 2 and 3.

| | Unreal | Unity | Godot |
|---|---|---|---|
| Set a seed (turns **Override Seed** on) | `SetSeed(7)` | `Seed = 7` | `seed = 7` |
| Back to the effect's own setting | `ClearSeed()` | `ClearSeed()` | `clear_seed()` |
| The seed of the play | `GetInstanceSeed()` | `InstanceSeed` | `get_instance_seed()` |

You like one look of a **Shared** or **Truly Random** effect? Read the seed of that play and set it as the override: the look comes back.

### The seeds of the game {#game-seed}

The running game has one shared source. Each **Shared** effect, and each effect with a **Shared** Random node, takes one number from it at the Play call that starts it. No other effect takes one. So with the same game seed, fire, ice, lightning always look the same; lightning, ice, fire looks different, and repeats too.

| | Unreal | Unity | Godot |
|---|---|---|---|
| Object | `ULiberaRandom` (**Libera Random**) | `LiberaFxRandom` | `LiberaFxRandom` |
| Start from a seed | `SetGameSeed(5)` | `SetGameSeed(5)` | `set_game_seed(5)` |
| Read and set the state | `GetState()`, `SetState(...)` | `State` | `get_state()`, `set_state(...)` |
| **Truly Random** repeats too | `SetRepeatEverything(true)` | `RepeatEverything = true` | `repeat_everything = true` |
| Use your own generator | `SetSource(...)`, `ClearSource()` | `Source = ...`, `Source = null` | `set_source(...)`, `clear_source()` |

* **You set no seed**: the game always starts from the same one. Two starts of the game that play the same effects in the same order look the same. If you want each start to differ, set a seed of your own at the start, and write it to your log: with it the same run comes back.
* **A replay** stores the game seed at its start. If it starts in the middle, it stores the state. The state also belongs in a save game that should go on with the same looks.
* **To reproduce a bug**, also turn on Repeat Everything. **Truly Random** effects then come from the game seed too. They never move the shared source.
* **Your own generator**: does your game already have a random generator that its replays save? Hand over a function that returns a whole number from 0 to 4294967295. LIBERA FX then calls it once for each play that needs a shared number, in place of its own source. Give effects a generator of their own, or an added effect changes the numbers of your gameplay too. Your game saves the state of the generator: it is not in the state above. Do not start an effect inside the function; that Play is refused. If the function fails, a warning appears once and the built-in source gives the number.
* What counts is the order of the Play calls, not how long an effect loads. Play on an effect that already plays takes no seed; Restart takes the next one.
* **Play On Start and Shared**: when a level starts, the engine decides which effect plays first. Godot goes through the scene tree in order. Unity and Unreal promise no order. For a repeatable start, play **Shared** effects from your own code, or give the placed ones an **Override Seed**.
* Previews in the editor never take a seed from the game. A **Shared** effect uses 0 there, and a **Truly Random** system repeats, so you can compare your edits.

## What is not promised

* **Different steps give different results.** 60 frames of 1/60 s and
  30 frames of 1/30 s cover the same second but are not equal. A frame rate
  change, a hitch or a different preview speed changes the result slightly,
  unless the effect uses a [fixed step](#fixed-step) (then only a dropped
  hitch changes it).
* **The editor's continuous play and a seek use different steps.** Continuous
  play uses the real frame lengths; a seek replays in 1/60 s steps. They agree
  closely but not bit for bit.
* **GPU particles** repeat on the same GPU and driver. They draw the same
  random numbers as CPU particles born in the same order with the same Seed
  ([GPU random numbers](gpu-particles.md#random)), but the math after them is
  32-bit, so GPU and CPU results differ slightly.
* **Across platforms and compilers** minor numerical differences can occur.
* **Inputs the replay cannot know**: Signals sent by hand from the editor,
  values sent by the game, the camera, scene depth and engine physics are not
  recorded. A replay without them can differ.

## For game code

* Pass a time that only goes forward, and the real frame delta.
* For a repeatable effect (a replay system, a cutscene), feed the same steps
  and the same inputs; a fixed frame rate makes this easy. An effect that must
  look the same on machines with different frame rates can use a
  [fixed step](#fixed-step) instead.
* Set the [seed of the game](#game-seed) before the first effect plays.
* To restart an effect, play it again; do not move time backwards.
