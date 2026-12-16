---
title: Signals and lifecycle
---

[Home](index.md) · [Graph fundamentals](authoring.md) · [Built-in nodes](node-reference.md)

# Signals, timing and lifecycle

Values say *what* an effect looks like; **Signals** say *when* something happens: a burst fires, a second cue follows half a second later, a loop repeats, the effect ends. This page explains how to start work, put it in order, wait, combine events, use time, split an effect into phases and end it cleanly. Open [Afterimage Gate](afterimage-gate.md) alongside: it uses On Start, Sequence, Delay and Life Time.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Values and Signals

**Parameter** pins carry numbers (Float, Vector, Color, Matrix) and are evaluated every update. **Signal** pins carry events: nothing happens on a Signal wire until an event arrives, and then each node it reaches runs once for that event. One Signal output can only go to one destination; use **Sequence** to fan out. A Signal input can receive any number of wires. See [Connect values and signals](authoring.md#connect-values-and-signals).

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

![Timeline pane showing playback range, transport controls, and Signal keys](images/editor/timeline-en.png)

## Put things in order and wait

* **Sequence** runs its outputs from top to bottom for every event it receives. Set **Output count** for more outputs; each output has one destination. It does not wait for a Delay or a spawned instance further down the line.
* **Delay** passes the event on after **Seconds**, measured in the local time of the effect or Spawnable instance it is in. Waiting events keep their owner alive, so a Spawnable instance does not end while a Delay is pending. Stopping the effect cancels them.

In Afterimage Gate, **Ignite** (On Start) → **Split the cue** (Sequence) → output 1 spawns the violet gate, output 2 goes through **Wait 0.55 seconds** (Delay) and spawns the cyan afterimages.

## Combine and branch

| Node | What it does |
| --- | --- |
| **Signal OR** | Sends one Signal when A or B arrives, at most once per update. **Pulse** is 1 during that update. |
| **Signal AND** | Sends one Signal when both A and B have arrived. **Same Update** needs both in the same update; **Accumulate Until Both** remembers the first until the second comes. **Reset** clears it. |
| **Signal To Number** | Turns events into a number: **Pulse** (1 for one update), **Latch** (1 until Reset) or **Counter** (number of events until Reset). |
| **Compare** | Compares two numbers. **Condition** is 0/1; **Event** fires when the comparison becomes true (**False to True**) or on every update while it is true (**True Each Update**). |
| **Capture Signal Value (Vector4)** | Remembers four numbers at the moment a Signal passes, so the work started by that Signal uses the value of that moment. |
| **Quality Branch** | When a Signal arrives, sends it to **True** or **False** by comparing the game's quality level (Low … Cinematic) with **Quality tier**. See [Limits](#limits). |

To pick a *value* instead of a path, use the **Enum Select** nodes or ordinary math (for example Lerp with a 0/1 Condition).

## Time

| Node | Reads |
| --- | --- |
| **Time** | Seconds since the current scope started: the effect at the root, the instance inside a Spawnable Group. |
| **Effect Age** | Seconds since the whole effect started (scaled and real time). |
| **Instance Age** | Seconds since the current Spawnable instance started (scaled and real). |
| **Instance Normalized Age** / **Instance Remaining** | Age divided by the instance's Life Time, and the time left. Use them in a Spawnable Group that has a Life Time. |
| **Delta Time** | The length of the current update. |
| **Phase Time** | Seconds since the current phase was entered (below). |

"Scaled" time follows the effect's play rate (the editor's **Speed ×**, the engine component's play rate); "real" time does not. To shape a value over time, feed a time into a **Float F-Curve** and edit its keys in the [F-Curve pane](editor-reference.md#f-curve).

## Phases: Start, Loop, End

![Signals, Sequence + Delay timing, Start/Loop/End phases, and natural vs forced end](images/diagrams/signals-lifecycle-timeline.png)

Every effect and every Spawnable instance has one current phase: **Start**, **Loop** or **End**. Phases are a way to organise behaviour; they do not create, end or destroy anything.

* **Enter Start**, **Enter Loop**, **Enter End**: switch phase when a Signal arrives. Entering a phase, even the current one, restarts its **Phase Time**. The switch takes effect at the next update. State, random streams, children and Life Time are kept.
* **Current Phase** outputs the phase; feed it to an **Enum Select** to choose values per phase and skip the branches of the other phases.
* **Loop Clock** turns a time into repeating intervals (time in interval, index, boundaries passed, complete) and sends **Boundary** and **Complete** Signals. Connect **Phase Time** for a loop that restarts with the phase, or leave **Time** at −1 for the instance's age.
* The standard module **Start / Loop / End** (Node List, standard groups) wires these together: Start for a set time, Loop for a count of intervals or until an End request, then End. **End Complete** reports when End has run its length. Clone it to your project library to change it.

## How an effect ends

| How | What happens | Destroy / On Destroy |
| --- | --- | --- |
| **Life Time** in a Spawnable Group | The instance stops emitting when the time is up; its particles finish their lives and its waiting Delays run out, then it is removed. | **Destroy (natural)** fires on the group. |
| Root, **End automatically when idle** (on by default) | When the start signals and the root's waiting work are done and nothing can still emit, the root starts to end. Live Spawnable instances are told (**Owner Destroy (request)**), the effect waits for them and their work, then ends. | **On Destroy** fires. |
| The game asks for a natural end | Same as above, started by the game (see [SDK reference](engine-integration.md)). | Yes |
| **Force Current** / **Force Effect** in the graph | Interrupts this instance (or the whole effect at the root) / the whole effect and all its instances. Waiting Signals and drawing are dropped. | No |
| The game or editor stops it | Immediate (from game code or the preview's **Stop** button). | No |

* **Life Time** goes directly inside a Spawnable Group, at most one per group. Its seconds are read once when the instance starts. Without it, the instance runs until something else ends it. The effect root has no Life Time.
* **End automatically when idle** is in the inspector: click empty space in the root Effect Graph and use the **Effect lifetime** card. Turn it off for a "launcher" effect that sits idle waiting for game signals. An effect whose root keeps emitting never runs out of work, so it does not end by itself. A [Direct Draw](direct-draw.md) is not work: it is drawn until its scope ends and never holds the end back. An effect whose root holds only Direct Draws (nothing that ends by itself, no Spawnable Group) has no end of its own: it stays until the game stops it, with this setting on or off.
* **GPU particles at the root:** GPU particles (and a GPU fluid) live on the GPU, so the runtime cannot tell when the last one dies and cannot wait for them. Unreal, Unity and Godot therefore refuse to play an effect whose root has GPU particles or a GPU fluid with **End automatically when idle** on, unless an emission rate in the root is wired to a value (that keeps the root alive until it is stopped anyway). Turn it off and end the effect with Natural End or Stop, or put the GPU particles in a Spawnable Group with a **Life Time**. The editor's preview turns it off for you, so the preview plays such an effect.
* **On Destroy** goes directly in the root, at most one. It fires after the root has ended naturally and every instance and waiting job has finished.
* **Owner Destroy (request)** goes directly inside a Spawnable Group. It fires once when the owner (the parent) ends naturally or is ended on purpose. It does not stop the instance: use it to start a fade-out, enter End, or wire **Force Current** if the instance should stop at once.
* The End phase does not end anything. Combine Enter End with Life Time or Force Current when the effect should actually go away.

<span id="limits"></span>
## Limits

* Particle stages (Spawn, Update and so on) cannot hold Delay, Life Time or other lifecycle nodes, and a Render Graph cannot hold Signals at all.
* On Start, Life Time, Owner Destroy, Spawn Input/Output and Instance Game I/O must be directly in their scope, not inside an ordinary Graph Group.
* An effect cannot run backwards. When you seek backwards in the editor, the preview replays from the start; signals you sent by hand or that came from an engine are not replayed.
* **Quality Branch** compares the tier the game passes; without one it uses the profile's default tier, then the project's default tier, else High ([Quality and platform limits](scalability.md#provide-the-quality-tier)).

## Next steps

* [Graph Groups and Spawnable Groups](groups.md): instances, Spawn inputs and Destroy routes.
* [Game I/O](game-io.md): signals and values from the game.
* [Built-in nodes](node-reference.md#family-7): every lifecycle node and its pins.
