---
title: Signals and lifecycle
---

[Home](index.md) · [Graph fundamentals](authoring.md) · [Built-in nodes](node-reference.md)

# Signals, timing and lifecycle

Values say *what* an effect looks like; **Signals** say *when* something happens: a burst fires, a second cue follows half a second later, a loop repeats, the effect ends. This page explains how to start work, put it in order, wait, combine events, use time, split an effect into phases and end it cleanly. Open [Fireworks](fireworks.md) alongside: it uses On Start, Sequence, Delay and Life Time.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Values and Signals

**Parameter** pins carry numbers (Scalar, Vector, Color, Matrix) and are evaluated every update. **Signal** pins carry events: nothing happens on a Signal wire until an event arrives, and then each node it reaches runs once for that event. One Signal output can only go to one destination; use **Sequence** to fan out. A Signal input can receive any number of wires. See [Connect values and signals](authoring.md#connect-values-and-signals).

## Start something

| Source | When it fires |
| --- | --- |
| **On Start** | Once when the effect starts. Inside a Spawnable Group, once when that instance starts. A new document already has one; if you delete it, add it again from the Node List. One per scope, directly in it (not inside a Graph Group). |
| **Signal** with timeline keys | At the times of its keys (below). |
| **Input Signal** | When the game fires it ([Game I/O](game-io.md)). |
| **Emission Start** | Once when a particle emitter starts, inside its Emission graph. Its **Then** fires the particle's **Initial Burst**; a burst at the particle's start goes there, not on the Effect Graph's On Start ([Continuous, one-shot or on a Signal](cpu-particles.md#continuous-or-burst)). |
| **Spawnable Group → Then (immediate)** | Each time the group spawns an instance ([Groups](groups.md)). |

### Timeline keys

Select a **Signal**, **Input Signal**, **Group Input (Signal)** or **Spawn Input (Signal)** node and add keys in the **Timeline**:

* **+ Preview Signal key**: fires only in the editor preview, standing in for an event that will come from outside (the game, a parent). It is not exported.
* **+ Runtime Signal key**: exported in the package. It fires every time the effect plays, at that many seconds after its scope started (the effect, or the Spawnable instance it belongs to). Runtime keys need an `.lfxp` package.

Drag a diamond to move a key, double-click to add one, press Delete to remove it. A node holds at most 512 keys. Keys trigger events; they do not keep an effect alive.

![Timeline with two Preview keys and one Runtime key of an Input Signal](images/editor/timeline-en.png)

## Put things in order and wait

* **Sequence** runs its outputs from top to bottom for every event it receives. Set **Output count** for more outputs; each output has one destination. It does not wait for a Delay or a spawned instance further down the line.
* **Delay** passes the event on after **Seconds**, measured in the local time of the effect or Spawnable instance it is in. Waiting events keep their owner alive, so a Spawnable instance does not end while a Delay is pending. Stopping the effect cancels them.

In [Fireworks](fireworks.md), **Ignite** (On Start) → **Split the cue** (Sequence) → output 1 spawns the first rocket, output 2 goes through **Wait 0.7 seconds** (Delay) and spawns the second.

## Combine and branch

| Node | What it does |
| --- | --- |
| **Signal OR** | Sends one Signal when A or B arrives, at most once per update. **Pulse** is 1 during that update. |
| **Signal AND** | Sends one Signal when both A and B have arrived. **Same Update** needs both in the same update; **Accumulate Until Both** remembers the first until the second comes. **Reset** clears it. |
| **Signal To Number** | Turns events into a number: **Pulse** (1 for one update), **Latch** (1 until Reset) or **Counter** (number of events until Reset). |
| **Compare** | Compares two numbers. **B** is a wire, or the number on the card. **Condition** is True or False; **Event** fires when the comparison becomes true (**False to True**) or on every update while it is true (**True Each Update**). |
| **Capture Signal Value (Vector4)** | Remembers four numbers at the moment a Signal passes, so the work started by that Signal uses the value of that moment. |
| **Branch** | Sends each Signal to **True** or to **False**, by **Condition** (True or False) at the moment it arrives. Without a wire, the checkbox on the card decides. |

Several Signals in one update each go one way, with the values they carry. A Signal that the game sends arrives between two updates, so it meets the condition of the last update: a property that the game sets just before counts from the next update on. To branch by the game's quality level, wire **Quality Tier** to **A** of a **Compare**, and its **Condition** to **Branch**. An older effect may have a **Quality Branch**: it keeps working as before, and new effects use **Branch**.

To pick a *value* instead of a path, use [**Select**](#select).

### Combine True and False

**And**, **Or**, **Xor** and **Not** work on values that stay True or False, such as the **Condition** of Compare. **Signal AND** and **Signal OR** above work on events. **+** adds inputs; an input without a wire does not count.

| Node | True when |
| --- | --- |
| **And** | every connected input is True. |
| **Or** | at least one connected input is True. |
| **Xor** | an odd number of connected inputs are True; with two, when they differ. |
| **Not** | the input is False. |

The same four nodes work on a Particle card on the GPU.

### Choose one of several values {#select}

**Select** gives one of its inputs. Search for *select*, *if* or *switch*.

- Wire a number to **Choose** to pick by the number on the pin: 0 is the first input, and 1.9 still picks input 1. Wire a **Bool**, such as Compare's **Condition**, and the first two inputs are named **False** and **True**.
- **+** adds inputs, up to 16. An input without a wire is the number typed on its pin.
- The first wire decides the type: Scalar, Vector, Color, Bool or Matrix. Remove the last wire and it can take another type. (On the GPU, **Select** does not take Matrix.)
- **Out of range** says what a number below 0 or past the last input picks: stop at the end, or wrap around.
- A wrong number behind an input that is not chosen is ignored, for example a division by zero. The CPU still spends the time to compute it.

## Time

| Node | Reads |
| --- | --- |
| **Time** | Seconds since the current scope started: the effect at the root, the instance inside a Spawnable Group. A particle's Spawn and Update, a Render Graph and a Custom Topology read the same time. In **Point Attributes** it is 0. |
| **Age** on **Particle Stage Input** | Seconds since the particle was born. In a particle's Spawn and Update (CPU and GPU). |
| **Effect Age** | Seconds since the effect that the game plays started, also inside a Spawnable Group and in an effect that an Effect node plays (scaled and real time). |
| **Instance Age** | Seconds since this part began (scaled and real): the instance inside a Spawnable Group, the effect at the root. In an effect that an [Effect node](groups.md#effect-nodes) plays, it starts at 0 with that effect. |
| **Instance Normalized Age** / **Instance Remaining** | Age divided by the instance's Life Time, and the time left. Use them in a Spawnable Group that has a Life Time. |
| **Delta Time** | The length of the current update. |
| **Phase Time** | Seconds since the current phase was entered (below). |

"Scaled" time follows the effect's play rate (the editor's **Speed ×**, the engine component's play rate); "real" time does not. To shape a value over time, feed a time into a **Scalar F-Curve** and edit its keys in the [F-Curve pane](editor-reference.md#f-curve). An F-Curve without a wire follows **Time**, wherever it stands. For a curve over a particle's life, wire **Particle Age** (keys in seconds) or the normalized age (keys from 0 to 1; the module **Normalize Age**) into it.

In a step, all particles read the same **Time**, also those that are born in it. While an effect warms up, the time runs along.

## Phases: Start, Loop, End

![Signals, Sequence + Delay timing, Start/Loop/End phases, and natural vs forced end](images/diagrams/signals-lifecycle-timeline.png)

Every effect and every Spawnable instance has one current phase: **Start**, **Loop** or **End**. Phases are a way to organise behaviour; they do not create, end or destroy anything.

* **Enter Start**, **Enter Loop**, **Enter End**: switch phase when a Signal arrives. Entering a phase, even the current one, restarts its **Phase Time**. The switch takes effect at the next update. State, random streams, children and Life Time are kept.
* **Current Phase** outputs the phase; feed it to an **Enum Select** to choose values per phase and skip the branches of the other phases.
* **In the Spawn and Update stages**, **Phase Time** and **Current Phase** (CPU and GPU) read the phase of the effect or Spawnable instance the particles belong to, so every particle reads the same values in a step. Enter Start, Enter Loop and Enter End cannot be placed in these stages: enter the phase in the effect or in the Spawnable Group. In a Render Graph, a Custom Topology and Point Attributes the nodes do not follow the phase yet: they always give Start and 0. Pass the value in through the particle instead, for example its colour or a custom value written in Update.
* **Loop Clock** turns a time into repeating intervals (time in interval, index, boundaries passed, complete) and sends **Boundary** and **Complete** Signals. Connect **Phase Time** for a loop that restarts with the phase, or leave **Time** at −1 for the instance's age. In a particle's Spawn and Update on the CPU, −1 is the age of the particle. An **Interval** of 0 without **Limit count** has no loops to count: the clock stands still at 0 and the editor tells you.
* The standard module **Start / Loop / End** (Node List, standard groups) wires these together: Start for a set time, Loop for a count of intervals or until an End request, then End. **End Complete** reports when End has run its length. Clone it to your project library to change it.

## How an effect ends

| How | What happens | Destroy / On Destroy |
| --- | --- | --- |
| **Life Time** in a Spawnable Group | The instance stops emitting when the time is up; its particles finish their lives and its waiting Delays run out, then it is removed. | **Destroy (natural)** fires on the group. |
| **Life Time** at the effect root | The effect starts to end when the time is up, as if the game had called Finish without a time, with **End automatically when idle** on or off. | **On Destroy** fires. |
| Root, **End automatically when idle** (on by default) | When the start signals and the root's waiting work are done, nothing can still emit and no running Spawnable instance can still start something, the root starts to end. Live Spawnable instances are told (**Owner Destroy (request)**), the effect waits for them and their work, then ends. | **On Destroy** fires. |
| The game calls **Finish**, with or without a time | Same as above, started by the game. With a time, what is left is dropped when the time is over ([Finish and Stop](#finish)). | **On Destroy** fires. |
| **Force Current** / **Force Effect** in the graph | Interrupts this instance (or the whole effect at the root) / the whole effect and all its instances. Waiting Signals and drawing are dropped, and so is a Signal it sent just before in the same step that has not arrived yet, an Output Signal to the game too. | No |
| The game or editor calls **Stop** | Immediate (from game code or the preview's **Stop** button). | No |

* **Life Time** goes directly inside a Spawnable Group or at the effect root, at most one in each. Its seconds are read once when the instance (or the effect) starts. Without it, an instance runs until something else ends it, and the effect ends as its **End automatically when idle** says. If nothing in the graph can end a group and it is empty once its particles are gone, **Graph problems** has a note: each instance stays, empty, until the effect ends. A group that goes on emitting, draws something, holds a Field or listens to a Signal has no note. An effect with a Life Time does not end before the time is up just because nothing is left to do, so it can wait for a Signal of the game for a while and then go away. In an Effect node it ends at the same moment.
* **End automatically when idle** is in the inspector: click empty space in the root Effect Graph and use the **Effect lifetime** card. Turn it off for a "launcher" effect that sits idle waiting for game signals, or give the effect a **Life Time**. With the switch on, an effect does not wait for a Signal: one that has only Signals and values ends after its first step, and **Graph problems** says so. An effect whose root keeps emitting never runs out of work, so it does not end by itself. A burst of the root's own particles that **On Start** begins, also through a **Delay** or a **Sequence**, is waited for: the effect ends when its particles are gone. A burst that the game, a **Loop Clock**, a Spawnable Group or other particles start may come again, so the effect stays. The card says whether the effect ends by itself and lists what may go on; click an entry to go to its node. Where only a loop of its own keeps the effect and no Signal of the game can come, **Graph problems** says so: place a **Life Time**. Particles born from [Event Points](point-sets.md#event-points) are over with the events: rockets fired once burst, and the effect ends after the last spark. A [Direct Draw](direct-draw.md) is not work: it is drawn until its scope ends and never holds the end back. An effect whose root holds only Direct Draws (nothing that ends by itself, no Spawnable Group) has no end of its own: it stays until the game stops it, with this setting on or off.
* **An instance that leads on keeps the effect going.** While an instance runs whose **Destroy (natural)** or output Signal is wired to something, the effect does not start to end, and it takes the game's Signals. A group with an **Owner Destroy (request)** inside is not waited for: it is told as soon as the root has nothing left to do.
* **GPU particles at the root:** the runtime cannot count them, so it waits as long as they can live. The compiler works that time out from the Lifetime in Spawn and Update; constants, random ranges, curves and clamps are all fine. When there is no upper limit (a Lifetime that comes from the game, particles whose Age is held, anything over an hour, a GPU fluid), the inspector of the root says so. Such particles are not waited for: **Finish** needs a time, and Unreal, Unity and Godot refuse to play the effect with **End automatically when idle** on, unless something else in the root keeps emitting, or the particles are born from events; such an effect plays until it is stopped. Turn it off and call Finish with a time or Stop, or put the GPU particles in a Spawnable Group with a **Life Time**. A Life Time at the root does not wait for such particles either, and the switch must be off for it too. The editor's preview turns it off for you.
* **On Destroy** goes directly in the root or directly inside a Spawnable Group, at most one in each. At the root it fires after the root has ended naturally and every instance and waiting job has finished. In a group it fires once for each instance that ends naturally (its **Life Time** is over, or it is an Effect node that ends when idle), when its particles, the instances it started and its Delays are gone; GPU particles of an ordinary group are not waited for. What it starts belongs to the instance, and **Destroy (natural)** of the group fires after that. Nothing new is emitted in the ended scope itself: to end with a burst, let On Destroy spawn a group.
* **Owner Destroy (request)** goes directly inside a Spawnable Group. It fires once when the owner (the parent) ends naturally or is ended on purpose. It does not stop the instance: use it to start a fade-out, enter End, or wire **Force Current** if the instance should stop at once. An owner that has ended still acts on the Signals of the instances it waits for, and its own **Destroy (natural)** comes after what they start.
* To send a last Signal and then end, use **Life Time**, or put a short **Delay** before the Force: a Force in the same step takes the Signal back.
* The End phase does not end anything. Combine Enter End with Life Time or Force Current when the effect should actually go away.

<span id="finish"></span>
### Finish and Stop

The game ends an effect in one of two ways. They can look alike and mean different things: Finish leaves the end to the effect, Stop removes it.

| | `Finish()` | `Finish(seconds)` | `Stop()` |
| --- | --- | --- | --- |
| Emission | stops | stops | stops |
| What is alive | lives to its end | lives to its end, at the latest until the time is over; `Finish(0)` ends now | gone at once |
| **Owner Destroy (request)** in live Spawnable instances | fires | fires | does not fire |
| **On Destroy** of the root | fires once, at the end | fires once, at the end | does not fire |
| **On Destroy** inside a live Spawnable instance | fires when the instance ends by itself | the same; not for an instance the time cuts off | does not fire |
| Output Signals wired to those | reach the game | reach the game | none |

* The seconds are effect time: they stand still in a pause and follow the time scale. The effect ends earlier if nothing is left.
* Calling Finish again with a shorter time shortens the wait; it never makes it longer.
* An instance cut off by the time does not fire its group's **Destroy (natural)**, because it did not end by itself.
* `Stop` while an effect finishes is a plain Stop: no On Destroy.
* After the game has heard that an effect is [over](control-from-the-game.md#over), nothing of that play comes any more, and when you restart an effect, the end of the old play is told before the first Signal of the new one.
* Particles that [stay until the effect ends](cpu-particles.md#stay) play the rest of their life and disappear. For particles with an endless Lifetime, give Finish a time, or call Stop.
* Bursts from [Event Points](point-sets.md#event-points) at the root stop too, on the CPU and on the GPU, from the first update after the call: a rocket in the air lives out its life and does not burst. When the effect ends by itself they are still born. To end with a burst, use [a Signal](#end-with-a-signal).
* Spawnable instances that are already running are not stopped by Finish: they get **Owner Destroy (request)**, go on as they are built, and Finish waits for them. Instances that start each other in a ring through **Destroy (natural)** never end this way: give Finish a time.

**Fade while finishing.** The node **Finish State** tells particles that the end has begun: **Is Finishing**, **Time Since Finish** in seconds and **Progress** from 0 to 1. It works in the stages of CPU and GPU particles and in Render Graphs, and every particle reads the same values. Multiply the alpha in a Render Graph by `1 - Progress` and the effect is gone exactly when the time of `Finish(seconds)` is over. Without a time, Progress runs over the longest time the particles at the root can still live; when that is not known it stays 0. Inside a Spawnable Group the values are those of the whole effect.

<span id="end-with-a-signal"></span>
### Ending an effect with a Signal

Finish is the simple end: nothing new starts and the rest runs out. When the end is part of the effect, such as a projectile that explodes, let the game say what happened and let the graph end itself. Ending a loop is mainly the job of a Signal from the game.

| The game wants | Use |
| --- | --- |
| A proper ending: the loop ends, something new plays, the effect is over | An **Input Signal** |
| No more of it: let what is there run out, or fade within a time | `Finish()` or `Finish(seconds)` |
| It gone now: a scene change, a pool taking it back | `Stop()` |

Example, a projectile: launch, flight until the hit, explosion, end.

1. Make three Spawnable Groups: *Launch* (a burst, with a **Life Time**), *Flight* (a continuous rate, no Life Time) and *Explosion* (a burst, with a **Life Time**).
2. Wire **On Start** to a **Sequence**: its first output to *Launch*'s **Spawn**, its second through a **Delay** to *Flight*'s **Spawn**. This is the signal inside the effect. Wiring *Launch*'s **Destroy (natural)** to *Flight*'s **Spawn** works as well: the flight then starts when the launch is over.
3. In *Flight*, add a **Spawn Input (Signal)** and wire it to **Force Current**. *Flight* now has an input that ends it, with its particles.
4. Add an **Input Signal** `Hit` to the root and wire it to a second **Sequence**: first output to *Flight*'s new input, second output to *Explosion*'s **Spawn**.
5. Leave **End automatically when idle** on. When the explosion is over nothing is left to do, and the effect ends naturally: **On Destroy** fires.

The game plays the effect, moves it, and sends `Hit` ([Signals into the effect](game-io.md)).

* If the game can send `Hit` before *Flight* has started, wire the Sequence straight to *Flight*: a Signal does not reach an instance that is not there yet.
* The loop keeps the effect alive because it keeps emitting. When the loop holds nothing that emits, only a model for example, turn **End automatically when idle** off and let the game call `Finish()` right after sending `Hit`: the explosion has started by then and plays to its end.

<span id="limits"></span>
## Limits

* Particle stages (Spawn, Update and so on) cannot hold Delay, Life Time, Enter Start / Loop / End or other nodes that control a lifecycle, and a Render Graph cannot hold Signals at all.
* On Start, Life Time, Owner Destroy, Spawn Input/Output and Instance Game I/O must be directly in their scope, not inside an ordinary Graph Group.
* An effect cannot run backwards. When you seek backwards in the editor, the preview replays from the start; signals you sent by hand or that came from an engine are not replayed.
* **Quality Tier**, and the **Quality Branch** of an older effect, use the tier the game passes; without one it uses the profile's default tier, then the project's default tier, else High ([Quality and platform limits](scalability.md#provide-the-quality-tier)).

## Next steps

* [Graph Groups and Spawnable Groups](groups.md): instances, Spawn inputs and Destroy routes.
* [Game I/O](game-io.md): signals and values from the game.
* [Built-in nodes](node-reference.md#family-7): every lifecycle node and its pins.
