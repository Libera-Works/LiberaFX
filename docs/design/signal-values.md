# Signals that carry a value (#196)

Decided with the user on 2026-12-14. Game I/O signals carry one typed value per firing.

## Why

An Input Property keeps the **latest state**; an Input Signal says **something happened**. A value that belongs to
the happening (the hit position) must travel with the signal. With a separate property, two hits in one frame both
read the second position.

## Contract (`liberafx-new-feature`)

Game I/O is the domain; this widens its entrance and exit. No other domain changes.

| | Takes | Gives | When |
| --- | --- | --- | --- |
| **Input Signal** / **Instance Input Signal** with **Value type** | from the game: the name and exactly the type's number of values (finite) | **Then** (signal) and **Value** (the firing's value) | the call runs the signal at once, as today; every firing has its own value |
| **Output Signal** / **Instance Output Signal** with **Value type** | **Signal** and **Value** from the graph | to the game: one event per arrival with the value | the value is the one its Value pin had in the latest evaluation |

* **Value types:** None (default, as before), Float, Vector2, Vector3, Vector4, Color, Matrix, World Position.
  World Position is absolute at the game boundary and relative to the instance origin inside, like the property.
* **Units and axes:** the engine helpers convert positions, directions and transforms from engine coordinates
  (cm and Z up in Unreal) exactly once, as for properties (`docs/design/units.md`). Output values come back in effect
  space; the existing `ConvertEffectToWorld` helpers turn those relative to the origin into engine coordinates (not a
  World Position, which is absolute already).
* **Order and determinism:** firings run in call order. Each firing writes its value, then runs the signal, so the
  work it starts (a Spawnable's Spawn, a Spawn Input capture, an Output Signal) reads that firing's value.
* **Computing with it:** math on Value (Value × 2 into a Spawn Input) is refreshed when the value is written, as after
  a Capture Signal Value, so it also sees the firing's value. A Spawn Input keeps its own copy for the spawned instance.
* **Missing or wrong value:** a valued signal fired without a value, a value for a signal without one, or the wrong
  number of values returns `InvalidValueType` and runs nothing. Non-finite values return `NonFinite`.
* **Per-frame cap:** a host accepts at most 256 valued firings (root and instance together) between two advances;
  the next returns `QueueRejected` and runs nothing. Firings run at once, so nothing waits in a queue; output signal
  events share the existing ring (it grows; from `eventCapacity` on, the next advance asks for them to be read first). Both are listed in Limits.
* **Not a property:** the value is not settable with SetGameProperty and does not appear as an Output Property event.

## Package

The program's Game I/O table (`LFIO`) keeps one record per port. A valued signal adds a second record with the same
name right after its signal record: kind Input Property (for an Input Signal) or Output Property (for an Output
Signal), flag bit 2 (**signal value**). The validator allows a duplicate name only for that pair and for the position of an
Output Signal, which comes after both (flag bits 3 and 4, `global-game-io.md` §7). Format versions stay 1.

## Core

* `NamedIo::fireSignal(name, values, width, time, budget)`: checks the pair, writes the parameters (persisting the
  value as the last firing's) and the value node's evaluated words (`Instance::overrideValue`, so readers during the
  dispatch see it), then dispatches.
* Output signals with a value: the observer reads the paired value port and queues one event with the values.
* `SpawnableHost::fireGameSignal(name, values, width)`, `fireGameSpatialSignal(name, kind, values, width)`,
  `fireInstanceSignal(target, name, values, width)`; instance output signal events carry the value.
* C ABI: `libera_spawnable_host_fire_game_signal_value(host, name, kind, values, width)` and
  `libera_spawnable_host_fire_instance_signal_value(...)`; `kind` is a spatial kind (0–5) or
  `LIBERA_SIGNAL_VALUE_NUMERIC` (no conversion).

## Editor

The **Value type** on the four signal nodes adds the Value pin. **Preview Value** (Vector4, not exported) is the
value the editor preview uses for Preview Signal keys of a valued Input Signal.

## Progress

- [x] Contract
- [x] Node definitions, lowering, package
- [x] Core, C ABI
- [x] Engines (Unreal, Godot, Unity)
- [x] Editor preview value, MCP, docs, tests
