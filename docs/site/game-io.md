---
title: Game I/O
---

[Home](index.md) · [Graph fundamentals](authoring.md) · [SDK and runtime reference](engine-integration.md)

# Game I/O: control an effect from the game

> **Audience:** Effect Artists (authoring named ports) & Game Programmers (driving ports from C# / C++ / GDScript).

Game I/O is how a game and an effect talk to each other. The game can set a value (a charge level, a colour), fire an event ("Impact"), and hear back from the effect ("Started", a value that changed). You will add named inputs and outputs to an effect, try them in the editor, and call them from Unity, Unreal Engine or Godot.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## The four Game I/O nodes

![Game I/O contract: Input Property, Input Signal, and Output Property/Signal between Game Code and Effect Graph](images/diagrams/game-io-contract.png)

The nodes are in the **Game I/O** group of the Node List. Each one has a **Name**; the game finds the port by that name, so the name is the contract between the effect artist and the programmer.

| Node | Direction | Use it for |
| --- | --- | --- |
| **Input Property** | game → effect | A value the game sets. **Type** is Float, Vector2, Vector3, Vector4, Color, Matrix, Bool or World Position. Its **Value** pin feeds the graph. |
| **Input Signal** | game → effect | An event the game fires. Its **Then** pin starts graph work, for example a Spawnable Group's **Spawn**. |
| **Output Property** | effect → game | A value the game receives. The game is told when it changes. |
| **Output Signal** | effect → game | An event the game receives each time a Signal reaches the node. |

**Owner Matrix** and **Current Camera** also come from the game, but the engine fills them in for you: see [Place the effect in the world](authoring.md#world-placement) and [Render Graph](render-graph.md#camera-matrix-in-simulation-graphs).

## Rules

* Put Game I/O nodes **directly in the root Effect Graph**. The editor refuses them inside a Graph Group or a Spawnable Group ("Game I/O nodes must be placed directly in the root graph."). To pass a value into a Spawnable Group use a **Spawn Input** ([Groups](groups.md)); to talk to one spawned instance use [Instance Game I/O](#talk-to-one-spawned-instance).
* Every Game I/O node needs a name: 1–128 bytes of UTF-8, no control characters, no leading or trailing space. Names are unique across all Game I/O nodes of the effect, inputs and outputs together. `OwnerMatrix` is reserved when the effect uses Owner Matrix.
* An effect has at most 256 Game I/O ports.
* An Input Property starts at its type's default (0, false, or white for Color) and keeps the last value the game set. The game must send exactly the number of values the type has: 1 for Float and Bool, 2, 3 or 4 for the vectors, 4 for Color, 16 for Matrix and 3 for World Position. Values must be finite numbers.
* **World Position** is a point in world coordinates. The game sends and receives absolute positions; inside the effect the value is relative to the effect's origin, so it stays precise far from the world origin. See [Large worlds and long play](large-worlds.md#world-position-properties).
* Game I/O is part of the compiled `.lfxp` package (**File → Export VFX...** or the converter). Export again after renaming a port; the engine only knows the names that were exported.

## 1. Add inputs and outputs (5 minutes)

This example fires a burst when the game says "Impact" and reports back when it started.

1. In the **Effect Graph**, add an **Input Signal** and set **Name** to `Impact`.
2. Connect its **Then** to the **Spawn** of a Spawnable Group that makes the burst. (Any Spawnable sample works; [Afterimage Gate](afterimage-gate.md) has two.)
3. Add an **Output Signal** named `ImpactStarted` and connect the Spawnable Group's **Then (immediate)** to it. It fires once for every Spawn.
4. Add an **Input Property** named `Charge`, **Type** Float. Wire its **Value** wherever the game should steer the effect, for example into a **Spawn Input (Float)** pin of the Spawnable Group to give each burst the charge it was fired with.
5. If the game needs a value back, add an **Output Property**, choose its **Type** and connect the value to its **Value** pin.

A Spawnable Group's **Destroy (natural)** can only start a sibling Spawnable Group. To tell the game that a spawned instance finished something, put a **Group Output (Signal)** inside the group and connect the new pin on the group to an Output Signal.

## 2. Try it in the editor

* **Input Signal with timeline keys.** Select the Input Signal, then in the **Timeline** use **+ Preview Signal key**. The preview fires the signal at that time, as if the game had sent it. Preview keys are not exported. (**+ Runtime Signal key** is different: it is exported and fires on its own every time the effect plays; see [Signals and lifecycle](signals-and-lifecycle.md).)
* **Send button.** With an engine viewer connected through the engine connection, the ▶ button on an Input Signal (or Signal) node sends it once at the current playhead, also while paused. It does not change the project. Without a connected viewer the Signal is not sent. It is not available inside a Spawnable Group.
* **Input Property.** The editor has no control that sets an Input Property during preview; it uses the type's default. Wire a test value into the graph temporarily, or try values from the engine.

## 3. Call it from the engine

| | Unity (`LiberaFxSpawnableComponent`) | Unreal (`ULiberaEffectComponent`) | Godot (`LiberaEffectPlayer`) |
| --- | --- | --- | --- |
| Fire an Input Signal | `FireGameSignal("Impact")` | **Fire Game Signal** (Blueprint category *Libera Runtime \| Game I/O*) | `fire_game_signal("Impact")` |
| Set an Input Property | `SetGameProperty("Charge", new double[] { 0.8 })`, or `SetGameProperty(name, bool)` | **Set Game Property** with an array of doubles | `set_game_property("Charge", PackedFloat64Array([0.8]))`, `set_game_bool_property(name, value)` |
| Set a position, direction or transform in engine coordinates ([converted to metres, Y up](engine-differences.md#units)) | `SetGameSpatialProperty(name, SpatialValueKind.Position, values)` | **Set Game Spatial Property**, **Set Game Location Property**, **Set Game Transform Property** | `set_game_spatial_property(name, kind, values)` |
| Receive outputs | `GameIoEventReceived` event (`GameIoEvent`: `PortName`, `Values`, `ContainerId`, `InstanceId`) | **On Game Io Event** | `game_io_event(event)` signal (dictionary: `name`, `kind_name`, `values`, `container_id`, `instance_id`) |
| Turn an output position, direction or transform into engine coordinates | `ConvertEffectToWorld(kind, values, out world)`, `EffectPositionToWorld(position)` | **Convert Effect To World** (kind, values), **Effect Location To World** | `convert_coordinates(values, kind, true)`, then add `get_effect_origin()` to a position |
| List the ports | — | — | `get_game_io_ports()` |

```csharp
// Unity
var fx = GetComponent<LiberaFxSpawnableComponent>();
fx.GameIoEventReceived += e =>
{
    if (e.PortName == "ImpactStarted") Debug.Log("Impact started");
};
fx.SetGameProperty("Charge", new double[] { 0.8 });
fx.FireGameSignal("Impact");
```

```gdscript
# Godot
$LiberaEffectPlayer.game_io_event.connect(func(e):
    if e.name == "ImpactStarted":
        print("Impact started"))
$LiberaEffectPlayer.set_game_property("Charge", PackedFloat64Array([0.8]))
$LiberaEffectPlayer.fire_game_signal("Impact")
```

Each call returns a result. Anything other than OK means nothing was applied: an unknown name returns *NodeNotFound*, a wrong number of values *InvalidValueType*, and an effect that is not playing *NotReady*. Events are delivered on the engine's main/game thread while the effect advances. In Godot, wait for the first process tick after `play_package` before firing an input signal; the events it causes arrive on the next advance.

An **Output Property** sends an event the first time it is evaluated and then whenever its value changes, not every frame.

Output values are what the effect computed: metres, Y up, and positions relative to the effect's origin (see [Units](engine-differences.md#units)). Numbers that are not positions or directions need nothing. In Unreal, **Effect Location To World** turns a position into a world location in cm, and **Convert Effect To World** does the same for a Position, Vector, Direction or Transform (16 values, row-major): positions and transforms get the effect's origin back, vectors and directions only turn. Unity has the same pair (`ConvertEffectToWorld`, `EffectPositionToWorld`). In Godot, `convert_coordinates(values, kind, true)` converts the basis; add the first three values of `get_effect_origin()` to a position.

## Call game code from the effect (script actions)

An Output Signal at the root whose name starts with `action.` (for example `action.Shake`) can run a handler in the game:

* Unity: `BindScriptAction("action.Shake", e => { /* … */ return new double[] { 1 }; }, "ShakeResult")`
* Godot: `bind_script_action("action.Shake", callable, "ShakeResult")`

The handler runs on the main thread. When you give a result property, the values it returns are written to that Input Property for the next evaluation. An `action.` signal with no handler bound is only reported as a warning. Unreal has no script-action binding; handle the Output Signal in **On Game Io Event** instead. See [Extend an effect](engine-integration.md#extend-an-effect) for project C++ nodes.

<span id="talk-to-one-spawned-instance"></span>
## Talk to one spawned instance (Instance Game I/O)

The **Instance Game I/O** group has the same four nodes for a single spawned instance: **Instance Input Property**, **Instance Input Signal**, **Instance Output Property** and **Instance Output Signal**. Place them directly inside a Spawnable Group (not at the root, not inside a Graph Group). Every running instance has its own copy.

* **Outputs** arrive through the same event as root outputs, with the Spawnable's container ID and the instance ID filled in.
* **Inputs** need those two IDs. Take them from a spawn event (Unity `HostEventReceived`, Unreal **On Host Event**) or from an instance output event.
  * Unity and Unreal: `GetInstanceTarget(container, instance, out generation)`, then `SetInstanceProperty`, `GetInstanceProperty` or `FireInstanceSignal` with that generation.
  * Godot: `set_instance_property(container_id, instance_id, name, values)` and `fire_instance_signal(container_id, instance_id, name)`, with the UUID string from `game_io_event`.
* Once the instance has ended, calls for it return *InvalidHandle*.
* Instance Game I/O needs an `.lfxp` package.

## Owner discontinuity (cuts, switches, teleports)

Sometimes the thing an effect follows jumps: a camera cut, a switch from one
camera (or bone) to another, a teleport. Whether that means "same place,
new angle" or "meanwhile, elsewhere" only the game knows, so Libera sends
one general signal and the graph decides what to do.

Add an **Owner Discontinuity** node (Game I/O group) to the effect. On the
frame of a jump it fires **Then** and sets **Happened** to 1; **Kind**,
**Offset** (new minus previous position), **Distance**, **Delta Matrix**
(new × previous⁻¹), **Previous Matrix** and **New Matrix** describe it and
keep their values until the next one.

Who reports a jump:

| | Unity (`LiberaFxSpawnableComponent`) | Unreal (`ULiberaEffectComponent`) | Godot (`LiberaEffectPlayer`) |
| --- | --- | --- | --- |
| The game, with both transforms | `ReportOwnerDiscontinuity(previous, next, kind)` | **Report Owner Discontinuity** | `report_owner_discontinuity(previous, next, kind)` |
| The game, from where the owner was and is | `ReportOwnerJump(kind)` | **Report Owner Jump** | `report_owner_jump(kind)` |
| Re-attached to another parent (Kind −1) | `detectReattach` | **Detect Reattach** | `detect_reattach` |
| Moved further than a distance in one frame (Kind −2) | `teleportDistance` (0 = off) | **Teleport Distance** | `teleport_distance` |
| The Game camera cut (Kind −3) | `detectCameraCut` | **Detect Camera Cut** | `detect_camera_cut` |

The game's own Kind is 0 or more; pick your own meaning (for example 0 =
same place, 1 = far away). Auto-detection is switched per effect.

What to do is ordinary graph work, no hidden policy:

- **Keep**: do nothing.
- **Prefill**: wire Then into the Emission's external **Burst** pin.
- **Kill**: wire Happened into a particle Float input; in Update, lerp Life
  to 0 by it × (Step Delta > 0), so particles born this step survive.
- **Relocate**: in Update, Transform Point the position by the Emitter Delta
  Matrix (or add Offset) the same way.
- **Branch**: Step or Compare on Distance or Kind first.

The samples show three contrasting set-ups: `CameraRainVolume` (a
[Camera Wrap](render-graph.md#camera-wrap-rain-snow-dust) volume that needs
no reaction), `CameraSnowFollow` (a **Camera Anchor** keeps the emitter at
the camera; a jump under 5 m keeps the flakes, a far one kills them and
bursts new ones) and `CameraDustAhead` (Camera Anchor 6 m ahead following
position and yaw; any jump relocates the motes). **Camera Anchor** turns a
Current Camera matrix into an emitter matrix: Follow = Position (world
axes), Position and yaw (no pitch or roll), or Full rotation, plus an Offset
in its own axes.

**GPU particles** react the same way. Besides the Emission burst, a GPU
Particle has Discontinuity inputs (**Happened**, **Kind**, **Distance**,
**Offset**, **Delta Matrix**) that reach its Spawn and Update programs every
frame as `discontinuity`, `discontinuityKind`, `discontinuityDistance`,
`discontinuityOffset` and `discontinuityDeltaMatrix` (a Matrix: move a point with
`transformPoint(discontinuityDeltaMatrix, @Position)`). An input you leave
unconnected takes Owner Discontinuity's own value when the program reads it;
wire your own value to gate or change it (for example the far-jump gate).
Update ages a particle before its program runs, so a particle born this step
has `@Age == dt`: gate with `greaterthan(@Age, dt)` to spare it, as on CPU.
`GpuCameraSnowFollow` and `GpuCameraDustAhead` are the GPU twins of the
two samples above; the dust's Delta Matrix is the anchor's change (the Camera
Anchor of the new matrix × the inverse of the one of the previous matrix).
A GPU program also reads the Emitter Delta Matrix (`emitterDeltaMatrix`), the
change of the Emitter Matrix since the previous step, as on CPU.

## Limits

* The editor cannot set Input Properties or target a spawned instance while previewing.

See [Engine differences](engine-differences.md) for what differs between engines.

## Next steps

* [Signals and lifecycle](signals-and-lifecycle.md): what an incoming Signal can start and how an effect ends.
* [Graph Groups and Spawnable Groups](groups.md): pass values into spawned instances.
* [Connect and deliver](production-workflow.md): install the engine SDK and play the package.
