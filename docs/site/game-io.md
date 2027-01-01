---
title: Game I/O
---

[Home](index.md) · [Graph fundamentals](authoring.md) · [SDK and runtime reference](engine-integration.md)

# Game I/O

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
| **Input Property** | game → effect | A value the game sets. **Type** is Scalar, Vector2, Vector3, Vector4, Color, Matrix, Bool or World Position. Its **Value** pin feeds the graph. |
| **Input Signal** | game → effect | An event the game fires. Its **Then** pin starts graph work, for example a Spawnable Group's **Spawn**. With a **Value Type** it also has a **Value** pin: the value the game sent with that firing ([Signals with a value](#signal-values)). |
| **Output Property** | effect → game | A value the game receives. The game is told when it changes. |
| **Output Signal** | effect → game | An event the game receives each time a Signal reaches the node. With a **Value Type** the event also carries the value of its **Value** pin. |

**Owner Matrix** and **Current Camera** also come from the game, but the engine fills them in for you: see [Place the effect in the world](authoring.md#world-placement) and [Render Graph](render-graph.md#camera-matrix-in-simulation-graphs).

## Rules

* Put Game I/O nodes in the root Effect Graph, in a **Graph Group** or in a **Spawnable Group**, not in a particle, a renderer or one of their stages. Wherever it sits, the node is an entry of the effect: the game uses the same name and the same calls. [Inside a Spawnable Group](#inside-a-spawnable-group) says what that means for several instances. To talk to **one** instance use [Instance Game I/O](#talk-to-one-spawned-instance).
* Every Game I/O node needs a name: 1–128 bytes of UTF-8, no control characters, no leading or trailing space. A name stands for one kind and one Value Type, inputs and outputs together. In the root, each node needs a name of its own; nodes in groups may [share a name](#inside-a-spawnable-group). `OwnerMatrix` is reserved when the effect uses Owner Matrix.
* An effect has at most 256 Game I/O ports.
* An Input Property starts with its **Initial value**, in the preview and in the game, and keeps the last value the game set. Nodes that share a name need the same Initial value. A Matrix starts as the identity. The game must send exactly the number of values the type has: 1 for Scalar and Bool, 2, 3 or 4 for the vectors, 4 for Color, 16 for Matrix and 3 for World Position. Values must be finite numbers.
* **World Position** is a point in world coordinates. The game sends and receives absolute positions; inside the effect the value is relative to the effect's origin, so it stays precise far from the world origin. See [Large worlds and long play](large-worlds.md#world-position-properties).
* Game I/O is part of the compiled `.lfxp` package (**File → Export VFX...** or the converter). Export again after renaming a port; the engine only knows the names that were exported.

## 1. Add inputs and outputs (5 minutes)

This example fires a burst when the game says "Impact" and reports back when it started.

1. In the **Effect Graph**, add an **Input Signal** and set **Name** to `Impact`.
2. Connect its **Then** to the **Spawn** of a Spawnable Group that makes the burst. (Any Spawnable sample works; [Fireworks](fireworks.md) has two.)
3. Add an **Output Signal** named `ImpactStarted` and connect the Spawnable Group's **Then (immediate)** to it. It fires once for every Spawn.
4. Add an **Input Property** named `Charge`, **Type** Scalar. Wire its **Value** wherever the game should steer the effect, for example into a **Spawn Input (Scalar)** pin of the Spawnable Group to give each burst the charge it was fired with.
5. If the game needs a value back, add an **Output Property**, choose its **Type** and connect the value to its **Value** pin.

A Spawnable Group's **Destroy (natural)** can only start a sibling Spawnable Group. To tell the game that a spawned instance finished something, put a **Group Output (Signal)** inside the group and connect the new pin on the group to an Output Signal.

<a id="signal-values"></a>
## Signals with a value

An Input Property keeps the latest state; an Input Signal says that something happened. When a value belongs to the happening — where the bullet hit, how hard — send it with the signal. Two hits in one frame then each keep their own position; with a separate property both would read the second one.

* Set the signal's **Value Type**: None (the default, no value), Scalar, Vector2, Vector3, Vector4, Color, Matrix or World Position. The node gets a **Value** pin of that type.
* **Input Signal**: every firing writes its value first, then runs **Then**. Whatever that firing starts reads its own value: wire **Value** into a **Spawn Input** of the Spawnable Group that **Then** spawns, and each spawned instance keeps the value it was spawned with. Math between them (Value × 2) sees the same value.
* **Output Signal**: each event carries the value its **Value** pin has at that moment, in the event's `Values`.
* Firings run in the order the game calls them, the same on every machine.
* A valued signal must be fired with exactly its type's number of values (1, 2, 3, 4 or 16); a signal without a Value Type takes none. Anything else returns *InvalidValueType* and runs nothing. The value is not a property: setting a property with the signal's name returns *NodeNotFound*.
* **World Position** works as for properties: the game sends an absolute position; inside the effect it is relative to the effect's origin.
* **Instance Input Signal** and **Instance Output Signal** have the same Value Type and behave the same for one spawned instance.

```csharp
// Unity: two impacts in one frame, each with its own world position (converted to metres, Y up)
fx.SendSignal("Impact", hitA.point);
fx.SendSignal("Impact", hitB.point);
fx.SendSignal("Charge", 0.8f);                           // a Scalar signal, as it is
```

```gdscript
# Godot
$LiberaFxEffect.send_signal("Impact", hit_position)
$LiberaFxEffect.send_signal("Charge", 0.8)
```

In Unreal, use **Send Signal Location** (cm, converted once), **Send Signal Float**, **Send Signal Color**, **Send Signal Transform**, **Send Signal Values** or **Send Signal Spatial**.

## 2. Try it in the editor

* **Signal with a value.** A valued Input Signal has a **Preview Value** (up to four numbers; the first ones are used for Scalar, Vector2 and Vector3). Preview Signal keys and the ▶ button fire it with that value. It is not exported; the game always sends its own. A Matrix signal previews with the identity.
* **Input Signal with timeline keys.** Select the Input Signal, then in the **Timeline** use **+ Preview Signal key**. The preview fires the signal at that time, as if the game had sent it. Preview keys are not exported. (**+ Runtime Signal key** is different: it is exported and fires on its own every time the effect plays; see [Signals and lifecycle](signals-and-lifecycle.md).)
* **Send button.** With an engine viewer connected through the engine connection, the ▶ button on an Input Signal (or Signal) node sends it once at the current playhead, also while paused. It does not change the project. Without a connected viewer the Signal is not sent. It is not available inside a Spawnable Group.
* **Input Property.** Change its **Initial value** in the Inspector: a slider for a Scalar, a tick for a Bool, a colour for a Color. The preview follows without starting over; a card inside a group starts it again. The game starts with the same value, so what you see is what the game shows until it sets one. A **World Position** is counted from the place of the effect. A Matrix and a global property have no Initial value. On an **Effect node** the pin of the property starts with it too; it counts when nothing is wired.

<a id="call-from-the-engine"></a>
## 3. Call it from the engine

New to this? [Control an effect from the game](control-from-the-game.md) goes through the life of one effect: create, play, end, clean up.

| | Unity (`LiberaFxEffect`) | Unreal (`ULiberaEffectComponent`) | Godot (`LiberaFxEffect`) |
| --- | --- | --- | --- |
| Fire an Input Signal | `SendSignal("Impact")` | **Send Signal** (Blueprint category *Libera Runtime \| Game I/O*) | `send_signal("Impact")` |
| Fire a signal with a value, as it is | `SendSignal(name, double[])`, `SendSignal(name, float)`, `SendSignal(name, Color)` | **Send Signal Values / Float / Color** | `send_signal(name, value)` |
| Fire a signal with a position, direction or transform in engine coordinates | `SendSignal(name, Vector3 worldPosition)`, `SendSignal(name, Matrix4x4)`, `SendSignalSpatial(name, kind, values)` | **Send Signal Location**, **Send Signal Transform**, **Send Signal Spatial** | `send_signal(name, position)` for a World Position signal, `send_signal_spatial(name, kind, values)` |
| Set an Input Property | `SetProperty("Charge", 0.8f)`, also with `bool`, `Color` or `double[]`; `ClearProperty(name)` goes back to the [start value](#start-values) | **Set Property Float**, **Set Property Bool**, **Set Property Color**, or **Set Property Values** with an array of doubles | `set_property("Charge", 0.8)`; `get_property(name)` reads it, `clear_property(name)` puts the [start value](#start-values) back |
| Set a place of the engine's world ([converted to metres, Y up](engine-differences.md#units)) | `SetProperty(name, Vector3 worldPosition)` | **Set Property Location** | `set_property(name, position)` for a World Position; for a plain Vector3 `set_property_spatial(name, 0, PackedFloat64Array([p.x, p.y, p.z]))` |
| Set a direction of the engine's world (only the axes are converted) | `SetPropertySpatial(name, SpatialValueKind.Direction, values)` | **Set Property Spatial** with the kind Direction | `set_property_spatial(name, 2, values)` |
| Set three bare numbers, such as a size (nothing is converted) | `SetProperty(name, double[])` | **Set Property Values** | `set_property(name, Vector3(1, 2, 3))` for a plain Vector3, or an array of numbers |
| Set a transform of the engine's world, or another kind of value | `SetProperty(name, Matrix4x4)`, `SetPropertySpatial(name, kind, values)` | **Set Property Transform**, **Set Property Spatial** | `set_property(name, transform)` with a `Transform3D`, `set_property_spatial(name, kind, values)` |
| Receive outputs | `SignalReceived` and `PropertyChanged` events (`LiberaFxGameIoEvent`: `Name`, `Values`, `ContainerId`, `InstanceId`); the answer to a `SendSignal` comes with the effect's next frame, never inside the call; `TryGetProperty(name, out …)` reads a property at any time | **On Signal** and **On Property Changed** (`Name`, `Values`, `Container Id`, `Instance Id`) | `signal_received(event)` and `property_changed(event)` signals (`LiberaFxGameIoEvent`: `name`, `values`, `container_id`, `instance_id`) |
| Hear one Output Signal | `BindSignal("Hit", handler)`, `UnbindSignal(name, handler)` | **Bind Signal**, **Unbind Signal** | `bind_signal("Hit", handler)`, `unbind_signal(name, handler)` |
| Turn an output position, direction or transform into engine coordinates | `ConvertEffectToWorld(kind, values, out world)`, `EffectPositionToWorld(position)` | **Convert Effect To World** (kind, values), **Effect Location To World** | `convert_coordinates(values, kind, true)`, then add `get_effect_origin()` to a position |
| List the ports | `GetGameIoPorts()` | **Get Game Io Ports** | `get_game_io_ports()` |

<a id="start-values"></a>
### Another start value for one object, without code

The component of each engine lists the Input Properties of its effect, each with its Initial value. Change one there, and this one object starts with your value: the same torch in green, without another package. The arrow, or the menu of the row, goes back to the Initial value.

| Unity | Unreal | Godot |
| --- | --- | --- |
| **Input Properties** in the Inspector; `SetInitialProperty(name, value)`, `ClearInitialProperty(name)` | **Libera Input Properties** in the Details; **Set Initial Property Float**, **Bool**, **Color** or **Values**, **Clear Initial Property** | **Properties** in the Inspector; `set_initial_property(name, value)`, `clear_initial_property(name)` |

A value that the game sets, before Play or while the effect plays, goes before it and stays over Stop and Play; **Clear Property** brings the start value back, and **Clear Properties** does it for all. World Position and Matrix are not in the list: they are places in the world, which the game sets.

```csharp
// Unity
var fx = GetComponent<LiberaFxEffect>();
fx.SignalReceived += e =>
{
    if (e.Name == "ImpactStarted") Debug.Log("Impact started");
};
fx.SetProperty("Charge", 0.8f);
fx.SendSignal("Impact");
```

```gdscript
# Godot
$LiberaFxEffect.signal_received.connect(func(e):
    if e.name == "ImpactStarted":
        print("Impact started"))
$LiberaFxEffect.set_property("Charge", 0.8)
$LiberaFxEffect.send_signal("Impact")
```

Each call returns a result. Anything other than OK means nothing was applied: an unknown name returns *NodeNotFound*, a wrong number of values *InvalidValueType*, and a Signal to an effect that is not playing *NotReady*. One exception: *QueueRejected* for a signal without a value means that the effect's event queue is full. The signal was taken, and the rest of its work finishes in the next frame, so do not fire it again. Events are delivered on the engine's main/game thread while the effect advances. In Godot, the events that an input signal causes arrive on the next advance.

An **Output Property** sends an event the first time it is evaluated and then whenever its value changes, not every frame.

To read a place, use the typed getter: **Get Property Location** and **Get Property Transform** (Unreal), `TryGetProperty` with a `Vector3` or `Matrix4x4` (Unity), `get_property` (Godot). It undoes what the setter does: axes and units are converted, and the effect's origin is not added. Give a property the type **World Position** when it holds a place in the world: its values are absolute, whatever the effect's origin is.

The numbers of an output are what the effect computed: metres, Y up. A World Position is absolute; a position in a Vector3 or a Matrix is usually relative to the effect's origin (see [Units](engine-differences.md#units)), because that is how the effect computes. The following is for those relative values only. On a World Position it would add the origin a second time. Numbers that are not positions or directions need nothing. In Unreal, **Effect Location To World** turns a position into a world location in cm, and **Convert Effect To World** does the same for a Position, Vector, Direction, Transform (16 values, row-major), Rotation (a quaternion, 4 values) or Length (1 to 4 values): positions and transforms get the effect's origin back, vectors turn and change units, directions and rotations only turn, and lengths only change units. Unity has the same pair (`ConvertEffectToWorld`, `EffectPositionToWorld`). In Godot, `convert_coordinates(values, kind, true)` converts the basis; add the first three values of `get_effect_origin()` to a position.

<a id="names-as-numbers"></a>
### Get the number of a name once

LIBERA FX compares names as numbers. A call with a text calculates the number each time. When you call in every frame, get the number once, keep it, and give it instead of the text:

```csharp
// Unity
static readonly LiberaFxName Speed = new LiberaFxName("Speed");   // once
void Update() => fx.SetProperty(Speed, body.velocity.magnitude);  // every frame
```

```cpp
// Unreal, C++
const FLiberaName Speed{TEXT("Speed")};  // once: a member of your class
Effect->SetPropertyFloat(Speed, Body->GetVelocity().Size());  // every frame
```

```gdscript
# Godot
var speed := LiberaFxEffect.name_id("Speed")      # once
func _process(_delta: float) -> void:
    fx.set_property_id(speed, velocity.length())  # every frame
```

In an Unreal Blueprint, make a variable of type **Libera Name**, type the name as its default value, and connect it to **Set Property Float (Name)** or **Send Signal (Name)**. Each **Set Property** and **Send Signal** node has such a second node. **Make Libera Name** makes a name from a text. Use it once, not in every frame.

In Godot the methods with a number end in `_id`.

* You can do this with the calls that set, read and clear a property, send a Signal and stop with a Signal, for an effect and for [one spawned instance](#talk-to-one-spawned-instance).
* The number needs no effect. It is the same for every effect, and it stays right when a package is loaded again.
* An event has the number too: in Unity compare `e.NameId == Hit`, in Unreal C++ `Event.NameId == Hit.GetId()`, in Godot `event.name_id == hit`.
* A number that the effect has no property or Signal for gives *NodeNotFound*, as an unknown name does. An empty name is the same, and so is `null` in Unity and in the C functions.
* In Unreal C++, most calls by name have two forms, one for a text and one for an `FLiberaName`. `GET_FUNCTION_NAME_CHECKED` does not compile with such a function. Write its name as a text: `FName(TEXT("SendSignal"))`.
* Do not save the number in a file. Save the text.

## Call game code from the effect (script actions)

An Output Signal at the root whose name starts with `action.` (for example `action.Shake`) can run a handler in the game:

* Unity: `BindScriptAction("action.Shake", e => { /* … */ return new double[] { 1 }; }, "ShakeResult")`
* Godot: `bind_script_action("action.Shake", callable, "ShakeResult")`

The handler runs on the main thread. When you give a result property, the values it returns are written to that Input Property for the next evaluation. An `action.` signal with no handler bound is only reported as a warning. Unreal has no script-action binding; handle the Output Signal in **On Signal** (or **Bind Signal**) instead. See [Extend an effect](engine-integration.md#extend-an-effect) for project C++ nodes.

<span id="inside-a-spawnable-group"></span>
## Inside a Spawnable Group

A Game I/O node, or **Current Camera**, inside a Spawnable Group speaks for all instances of the group together:

| Node | With several instances |
| --- | --- |
| **Input Property**, **Current Camera** | Every instance reads the value on every step, as at the root. |
| **Input Signal** | Fires in every running instance. The value of a Signal arrives with it, in the same call. |
| **Output Signal** | One event for each instance that reaches it. The value is that of the instance that fired. |
| **Output Property** | The game gets the value of the **youngest running instance**. When none runs, the last value stays and no event is sent. |

* **One name is one entry.** Nodes with the same name, kind and Value Type share it, wherever they are. The same name with another kind or type is an error that names both nodes. Two nodes with one name directly in the root are refused. In very rare cases two different names cannot be in one effect together. The export then names both: change one of them.
* An **Output Signal** may fire in Spawnable Groups and in the rest of the effect under one name. Each event has the value of the place it was fired in. Outside of Spawnable Groups only one node can give the value.
* If such a Signal goes through a **Delay** outside the group, the event has the last value an instance sent, or the value of the wire outside the group if there is one.
* The [position](#signal-position) of an event is that of the instance that fired.
* An **Output Property** gets its value from Spawnable Groups **or** from the rest of the effect. Both under one name is an error when the effect is compiled; choose another name for one of them.
* A **Group Output** value wired to an Output Property or to an Output Signal's Value in the parent works in the same way.
* In an effect that an **Effect node** plays, these nodes become pins of the Effect node, also those inside its groups. A Signal with a value has a second pin, *name: value*. Placing the effect twice gives two sets of pins, so names never collide.

<a id="signal-position"></a>
## Where an Output Signal was sent

Every event of an **Output Signal** has a position, so one Signal is enough to play a sound: its name says which sound, its value how loud, its position where.

* Wire the **Position** pin to send the event from a place of your own, such as the point of a collision.
* Without a wire, the event is sent from the **Instance Matrix** of the Spawnable Group the card is in, when that pin is wired; else from the place of the effect.
* The game gets the position in its own world coordinates: `Position` in Unreal and Unity, `position` in Godot.
* An **Instance Output Signal** has no pin; its event has the place of the effect.
* When an **Effect node** plays the effect, a wired position is a pin of that node too, *name: position*. Wire it to the Position of the parent's Output Signal. Without a wire there, the event has the place of the parent.
* Outside of Spawnable Groups, cards that share one name share one event. A Position wire on one of them is an error then; give them different names.

<a id="particle-signals"></a>
## Signals from particles

A particle on the CPU can send a Signal to the game, for example where a spark hits the ground. In the particle's stage, place a **Particle Output Signal**, a **Particle Output Vector3** for the place and a **Particle Output Scalar** for the strength. Outside the **Particle** card, wire these pins to the **Signal**, **Position** and **Value** of an Output Signal.

* Each event has the values of the particle that sent it. 200 sparks in one step are 200 events, each with its own place and strength.
* Nodes between the pins and the Output Signal, such as a Multiply, work with those values too. A node that remembers something (Compare, Previous Value) keeps the value of the step.
* Without a Signal, an output pin of the **Particle** card has the value of the newest particle.
* The strength belongs into the Signal's **Value**. An Output Property has one value per step, so all Signals of a step would share it.
* The events arrive one simulation step after the particle sent them. LIBERA FX sets no limit on their number.
* Particles on the GPU cannot send Signals.

<a id="signal-properties"></a>
## Output Properties that come with a Signal

A game that hears a Signal can read the effect's **Output Properties** from its event. They are as they were when the Signal was sent, even when the effect has gone on by the time the game handles it.

* The values are those at the end of the step in which the Signal was sent. The latest value of a property may be from a later step, when a frame has several.
* A Signal from a Spawnable Group brings the values of the **instance that sent it**, not of the youngest one, and also when that instance has just ended.
* An **Instance Output Signal** brings the **Instance Output Properties** of its instance.
* Read them inside the handler. After it has returned (a Delay in Blueprint, a coroutine, an `await`), the event has only its own value and position.

```csharp
// Unity
effect.BindSignal("Hit", e => { if (e.TryGetProperty("Strength", out float strength)) Shake(strength); });
```

```cpp
// Unreal. OnHit is a UFUNCTION that takes const FLiberaGameIoEvent&. In Blueprint: Bind Signal, and Get Property Float (Event)
FLiberaSignalHandler Handler;
Handler.BindUFunction(this, "OnHit");
Effect->BindSignal(TEXT("Hit"), Handler);
// in OnHit
ULiberaGameIoEventLibrary::GetPropertyFloat(Event, TEXT("Strength"), Strength);
```

```gdscript
# Godot
effect.bind_signal("Hit", func(event): shake(event.get_property("Strength")))
```

| | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| Read a property of the event | `TryGetProperty(name, out …)` with a `float`, `bool`, `Color`, `Vector3`, `Matrix4x4` or `double[]` | **Get Property Float / Bool / Color / Location / Transform / Values (Event)** | `get_property(name)` |
| It cannot be read | `false` | *NodeNotFound*, *InvalidValueType* or *NotReady* | `null` |

* A place or a Matrix comes in the engine's coordinates, as when you read the property from the effect.
* The handlers of a name are called in the order in which you bound them, then the general event (**On Signal**, `SignalReceived`, `signal_received`). Binding the same handler twice counts once.
* A binding also hears the Spawnable Groups' instances, and it stays over Stop and Restart. What you bind or unbind inside a handler counts from the next event.
* A name that a playing effect does not have gives *NodeNotFound*, and the log lists the names it has. Before the effect plays, any name is taken; a wrong one gives a warning at the start.
* You may stop, restart or destroy the effect in a handler. The event can still be read there until the handler returns, also after a Stop or a Restart.

In your own engine, use the [C interface](custom-engine.md#signal-properties).

<span id="talk-to-one-spawned-instance"></span>
## Talk to one spawned instance (Instance Game I/O)

The **Instance Game I/O** group has the same four nodes for a single spawned instance: **Instance Input Property**, **Instance Input Signal**, **Instance Output Property** and **Instance Output Signal**. Place them directly inside a Spawnable Group (not at the root, not inside a Graph Group). Every running instance has its own copy.

* **Outputs** arrive through the same event as root outputs, with the Spawnable's container ID and the instance ID filled in.
* **Inputs** need those two IDs. Take them from a spawn event (Unity `HostEventReceived`; in Unreal only from C++, `OnHostEvent`) or from an instance output event.
  * Unity and Unreal: `GetInstanceTarget(container, instance, out generation)`, then `SetInstanceProperty`, `GetInstanceProperty` or `FireInstanceSignal` with that generation.
  * Godot: `set_instance_property(container_id, instance_id, name, values)` and `fire_instance_signal(container_id, instance_id, name)`, with the UUID string from the event.
  * An Instance Input Signal with a Value Type takes its value: Unity `FireInstanceSignal(generation, container, instance, name, values, kind)` (kind `null` = as it is, or a `SpatialValueKind` in Unity coordinates), Unreal **Fire Instance Signal With Values** / **Fire Instance Spatial Signal**, Godot `fire_instance_signal_value(container_id, instance_id, name, values, kind = -1)` (0–5 = position … transform, 7 = rotation, 8 = length, in Godot coordinates).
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

| | Unity (`LiberaFxEffect`) | Unreal (`ULiberaEffectComponent`) | Godot (`LiberaFxEffect`) |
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
- **Kill**: wire Happened into a particle Scalar input; in Update, lerp Life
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

**GPU particles** react the same way. Besides the Emission burst, **Owner Discontinuity** and **Emitter Input → Delta Matrix** work inside Spawn and Update on the GPU just as on the CPU. You can also wire an **Owner Discontinuity** output into a **Particle** card's input pins (**Particle Input**) if you want to gate or modify it before the stage. In Update, compare **Age** (on **Particle Stage Input**) against **Step Delta** (`Age > Step Delta`) to spare particles born in this step. `GpuCameraSnowFollow` is the GPU twin of `CameraSnowFollow`. To relocate GPU particles as `CameraDustAhead` does, wire **Delta Matrix** with the anchor's change (the Camera Anchor of the new matrix × the inverse of the one of the previous matrix) and move older particles by it.

<a id="global-game-io"></a>
## One input or output for all effects (Global Game I/O)

Wind, the time of day, a lightning strike, the sound an effect wants: some
values and events are the same for every effect. Set the **Scope** of an
**Input Property**, **Input Signal** or **Output Signal** to **Global**, and
the card uses an entry of the project's list instead of a name of its own.

1. Open **Settings ▸ Project ▸ Global Game I/O** and add an entry: a name, a
   kind, a type and, for an Input Property, its initial value. A name is a
   letter, then letters, digits or `_`, because it becomes a name in code.
2. On the card, choose **Scope** Global. In the Inspector, pick the entry; the
   card takes its type. The card shows which global it is.
3. Or type a new name in the same field. The card is then marked **not
   registered**: it works inside the effect, but the game cannot use it.
   **Register in project** writes it into the list. When the list has a name
   that is nearly the same, the card offers it first.

Good to know:

* The list is in the project's Project settings file, so the team shares it.
  Effects refer to an entry by its id. After a rename no effect needs to be
  saved again; only the generated code changes.
* A new type or initial value reaches every open effect at once, and the preview
  too. When the wires of a card do not fit the new type, that card keeps the old
  one and the log names it: pick the global again on the card, then connect it.
* A global card can sit in the root, in a Graph Group or in a Spawnable Group,
  like every Game I/O node. In an effect that another effect plays, it stays
  global and makes no pin on the **Effect** node.
* Any number of cards of one global count as one port. Only Output Signals with
  a value or a position of their own need one each.
* Every effect sees a new value from the next frame on, and an effect that is
  born later has it in its first step. A global Signal reaches the effects that
  play at that moment; one that is paused or frozen, or that starts in a later
  frame, does not hear it.
* The list shows how many effects use an entry. The game's code may use an
  entry that no effect does, so nothing is removed by itself.
* Material Parameter Collections and global shader values of an engine are not
  read. For a material, use [Engine Materials](engine-integration.md#engine-materials).

The names become code: the converter's
[`globals` command](batch-conversion.md#globals), or the editor itself when the
page names a folder for your plugin, writes one id for each global and one typed
function for each input.

### Use globals in the game {#globals-in-the-game}

Add the generated file to the game's code, and tell the plugin where the list is:

| Engine | The list `project.lfxsettings` |
| --- | --- |
| Unreal | Import it into the Content Browser and choose the asset in **Project Settings ▸ Plugins ▸ Libera Render Targets ▸ Project Asset**. Reimport it after a change. The plugin adds it to a packaged game. |
| Unity | Put it into a folder named *Resources*, with its name unchanged. |
| Godot | **Project Settings ▸ Libera Fx ▸ Runtime ▸ Project Settings File**. The export adds what the game needs of it while the LIBERA FX plugin is enabled. |
| Your own engine | `LiberaFxConverter globals-list --project project.lfxsettings --output globals.bytes`, and `libera_global_io_load_list` in the game. |

The game reads no JSON: the import or the export turns the file into a small binary list and names an entry that is wrong. To give the game another list, pass what `LiberaFxGlobalList.Convert` (Unity editor), `LiberaFxGlobals.convert_list` (Godot) or the command above made to `SetList` or `set_list`.

Without the list each effect brings its own globals with it: a global has a value and can be set once an effect that uses it has started.

To let a designer choose a global in the engine's editor, give your component a field for its id. It is a list of the project's globals with their names:

| Engine | The field | One kind only |
| --- | --- | --- |
| Unreal | A property of the type *Libera Global Id*, in C++ or Blueprint. The **Id** pins of the Libera Globals functions are such lists too. | `meta = (LiberaGlobalKind = "InputProperty")` on a C++ property |
| Unity | A serialized field of the type `LiberaFxGlobalId` | `[LiberaFxGlobal(LiberaFxGlobalKind.InputProperty)]` |
| Godot | `@export_custom(PROPERTY_HINT_NONE, "libera_global") var wind: StringName`, with the LIBERA FX plugin enabled | `"libera_global:input_property"` |

The other kinds are *InputSignal* and *OutputSignal* (`input_signal` and `output_signal` in Godot). The field stores the id, so you may rename a global in the LIBERA editor: the new name appears here when the list is saved. An id that the list no longer has shows as **Not in the list** and stays as it is until you choose another.

```csharp
// Unity
LiberaGlobals.SetWindDirection(Vector3.right);
LiberaGlobals.SendLightning();
LiberaFxGlobals.BindSignal(LiberaGlobals.Outputs.Boom, e => Shake(e.Effect));
```

```cpp
// Unreal. In Blueprint: Set Global Property …, Send Global Signal and Bind Global Signal of Libera Globals
LiberaGlobals::SetWindDirection(this, FVector(1, 0, 0));
LiberaGlobals::SendLightning(this);
ULiberaGlobals::Get(this)->BindSignal(LiberaGlobals::Outputs::Boom, Handler);
```

```gdscript
# Godot
LiberaGlobals.set_wind_direction(Vector3(1, 0, 0))
LiberaGlobals.send_lightning()
LiberaFxGlobals.bind_signal(LiberaGlobals.Outputs.ID_Boom, func(event): shake(event.effect))
```

* A running game has **one set of globals**. It stays when a level or scene changes and begins anew with the next run. In Unreal each Play In Editor client has its own. The editor and its previews show the initial values.
* You may set, read, clear and send from **any thread**. Bind and unbind on the main thread.
* A global Output Signal comes once a frame, after all effects have had their own events: first the handlers of its id, then the general event (**On Signal**, `SignalReceived`, `signal_received`). It does not come to the effect's own handlers.
* It is the same event as an effect's own, with two more members: **Effect**, who sent it (empty when it is gone), and **Global Id**. The [Output Properties](#signal-properties) are those of the sender, and you can read them in the handler even when the sender is gone.
* The generated functions know the type of each global. When you call the plugin yourself, a `Vector3` in Unity and a *Location* in Unreal is always a place in the world, as for an effect's own properties. Give a plain Vector3 global (a direction, a wind) its three numbers: `double[]` in Unity, *Values* in Unreal. Godot goes by the declared type.
* An id that the project does not have gives *NodeNotFound*, a value of another type *InvalidValueType*; the log says it once for each id. Generate the files again.
* An effect that was exported before a global changed its type keeps its initial value, and a warning names it. Export it again.

In your own engine, use the [C interface](custom-engine.md#global-game-io).

## Which effect sent it, and what happens to it (State Signal) {#state-signal}

A long sound, a light or a decal that the game starts for a Signal must also end when the effect ends, also when it is stopped at once. For this every event carries two numbers:

* the **effect ID**: one play of one effect. Each play has a new one, also a Restart.
* the **instance number**: the instance of a Spawnable Group that sent the Output Signal. It counts over all groups of the effect. `0` is the effect itself, and a Signal that waited outside its group (after a **Delay**).

The game gets one more event for all effects, the **State Signal**: effect ID, instance number, type and reason. No node sends it and you set nothing up in the graph.

| Type | When |
| --- | --- |
| **Gone** | It is over. This comes once for each effect ID, and nothing with this ID comes after it. |
| **Hidden**, **Shown** | The game (alone, by tag or with the object it is on) or the budget hides the whole effect, and it is drawn again. Not when it only leaves the view. |
| **Paused**, **Resumed** | Its own time stands still, by **Pause** or frozen by tag, and goes on. Not when the whole game is paused. |

A **Gone** has a reason: *Ended* (by itself), *Stopped*, *Owner Gone* (the object, level or scene), *Failed*, and for an instance *Switched Off* (quality, distance or budget). Ignore types and reasons that you do not know: there may be more later.

```csharp
// Unity
fx.SignalReceived += e => { if (e.Name == "Burn") sounds[(e.EffectId, e.InstanceNumber)] = StartFlame(e.Position); };
LiberaFxGlobals.StateSignal += (effect, instance, type, reason) =>
{
    if (type == LiberaFxStateSignalType.Gone) StopSounds(effect, instance); // instance 0: all of this effect
};
```

```cpp
// Unreal. In Blueprint: On State Signal of Libera Globals
ULiberaGlobals::Get(this)->OnStateSignal.AddDynamic(this, &AFlameSounds::OnState);

void AFlameSounds::OnState(int64 EffectId, int64 InstanceNumber, ELiberaStateSignalType Type, ELiberaGoneReason Reason)
{
    if (Type == ELiberaStateSignalType::Gone) StopSounds(EffectId, InstanceNumber); // instance 0: all of this effect
}
```

```gdscript
# Godot
LiberaFxGlobals.state_signal.connect(func(effect_id, instance_number, type, reason):
    if type == LiberaFxGlobals.STATE_GONE:
        stop_sounds(effect_id, instance_number)) # instance 0: all of this effect
```

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| The event | **On State Signal** of Libera Globals | `LiberaFxGlobals.StateSignal` | `LiberaFxGlobals.state_signal` |
| The ID of an effect | **Get Effect Id** | `EffectId` | `get_effect_id()` |
| The effect of an ID | **Find Effect By Id** | `LiberaFxGlobals.FindEffect` | `LiberaFxGlobals.find_effect` |
| Both numbers in an event | **Effect Id**, **Instance Number** | `EffectId`, `InstanceNumber` | `effect_id`, `instance_number` |

* In one frame Hidden, Shown, Paused and Resumed come first, then the Signals of the effects, then what is gone. A change there and back within one frame says nothing.
* When the whole effect is gone, one **Gone** with the instance `0` comes for everything in it. The **Gone** of a single instance comes only when that instance had sent a Signal.
* Many flames in one effect: put the **Output Signal** *inside* the group. Then each flame has its own number and its own end. A single particle has none: use a group instance when the end matters.
* In Unity an effect whose object is switched off is gone, not hidden.
* It costs nothing while nobody listens.

In your own engine, use the [C interface](custom-engine.md).

## A sound for an effect, and an effect for a sound {#sound}

LIBERA FX plays no sound. The effect sends Signals, and your game, its engine or its sound system plays. The sample **SoundSignals** has both kinds:

* **A short sound:** each spark that hits the ground sends `Hit` with its place and its speed. Play a sound there; the speed says how loud.
* **A sound that goes on:** On Start sends `Burn`. Start the sound, keep it under the effect ID, and stop it at the State Signal **Gone**, as in the code above.

Is a sound missing? Switch on **Show sent Signals** in **Window → Debug**: the editor then shows how often each Output Signal was sent.

**The other direction:** an effect that follows the music or a voice reads an **Input Property**, for example `Loudness`. Measure the loudness with your engine and set it in each frame. A [global](#globals-in-the-game) Input Property reaches all effects at once.

```csharp
// Unity: on the object with the Audio Source
readonly float[] samples = new float[256];

void Update()
{
    source.GetOutputData(samples, 0);
    float sum = 0;
    foreach (float s in samples) sum += s * s;
    fx.SetProperty("Loudness", Mathf.Sqrt(sum / samples.Length));
}
```

```cpp
// Unreal: Audio is a UAudioComponent. Its envelope arrives while the sound plays. In Blueprint: On Audio Single Envelope Value
Audio->OnAudioSingleEnvelopeValue.AddDynamic(this, &AMyActor::OnLoudness);

void AMyActor::OnLoudness(const USoundWave* Wave, const float Loudness)
{
    Effect->SetPropertyFloat(TEXT("Loudness"), Loudness);
}
```

```gdscript
# Godot: the loudness of an audio bus
func _process(_delta):
    var decibel = AudioServer.get_bus_peak_volume_left_db(AudioServer.get_bus_index("Music"), 0)
    $LiberaFxEffect.set_property("Loudness", db_to_linear(decibel))
```

## Limits

* The editor cannot set Input Properties or target a spawned instance while previewing.
* An effect accepts 256 signal firings with a value per frame (root and instance signals together) unless the platform profile's `signalValuesPerFrame` ([Quality and platform limits](scalability.md)) sets another number, 1 to 65536. The next one returns *QueueRejected*, runs nothing until the effect advances and is counted in the statistics (`signalValueRejects`, with one warning in the engine's log). While the effect plays in the live preview, the engine also sends the count to LIBERA FX, which shows a warning with the number and the limit in the status bar and in **Preview Connections**, so you notice the limit while building the effect. See [Limits and costs](limits-and-costs.md) and, for hundreds of game objects a frame, [Emit without new effects](emit-without-new-effects.md).

See [Engine differences](engine-differences.md) for what differs between engines.

## Next steps

* [Signals and lifecycle](signals-and-lifecycle.md): what an incoming Signal can start and how an effect ends.
* [Graph Groups and Spawnable Groups](groups.md): pass values into spawned instances.
* [Connect and deliver](production-workflow.md): install the engine SDK and play the package.
