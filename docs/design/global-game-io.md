# Global Game I/O (#290)

Status: 2026-12-22. Stage G1 is built: the list, the cards, the package block and the `globals` command (§2, 3, 5, the C# part
of 8). The Core store, its C ABI and the package reader (G2) and the engines (G3) are not. Until G2, Core refuses header flag
1024, so an export of an effect with globals fails with a message (`RequireGlobalsReadable`) and previews get the package
without the block: they play the initial values. G2 turns on `SpawnableGroupPackageBinary.CoreReadsGlobals`.

Settled on 2026-12-22: values live while the game runs; the optional Position pin comes with G2 (§7); no door for an engine's
own global values (§6); a global Signal does not reach paused or frozen effects (§1). What the user decided is in `liberafx-design-decisions`
(`references/runtime.md`); this note says how. Read at 96509bdef.

## 1. The contract

A Game I/O card has a **scope**: *Effect* (default, as today) or *Global*.

| Global | Takes | Gives | When |
| --- | --- | --- | --- |
| **Input Property** | one value per name, set by the game; any type an Input Property can have | the same value to every effect that reads it | from the next shared advance on; an effect born later has it in its first step, its burst at time 0 included |
| **Input Signal** | one firing, with or without a value | the firing, once, to every effect that listens and advances | in the next shared advance, in the order of the calls |
| **Output Signal** | firings of all effects | one place in the game, with value, position, effect and game tags | after the shared advance that made them, in the order of the effects, then of their events |

- **No Output Property**: many effects would write one value, and the last one would win by chance.
- **No override, no chain.** Global inputs and outputs are separate even with one name; an effect never hears another.
- **Not set by the game** → the initial value of the project's list; without the list, the one in the package.
- **All effects of one advance see the same values.** Properties are applied first, then Signals. A Signal that must
  carry a value of its own moment carries it itself (`signal-values.md`).
- **Paused and frozen effects** read the present value when they go on. A global Signal fired meanwhile does not reach
  them: late, it would fire at a moment nobody chose. A stop by tag with a Signal is another operation and still does.
- **Domain:** Game I/O; the entrance and the exit get wider, no node is added.

## 2. The project's list

It lives in `project.lfxsettings` beside the render target slots and shared names (`ProjectSettingsFile.cs`):

```json
"globalGameIo": [
  { "id": "6f0c…", "name": "WindDirection", "kind": "inputProperty", "type": "Vector3", "initial": [1, 0, 0], "note": "…" },
  { "id": "a41e…", "name": "Lightning", "kind": "inputSignal" },
  { "id": "09d7…", "name": "PlaySound", "kind": "outputSignal", "type": "Float" }
]
```

- `kind`: `inputProperty`, `inputSignal`, `outputSignal`. `type` is a Game I/O value type, missing for a plain Signal.
- **Names** are identifiers (a letter, then letters, digits, `_`; at most 64), because they become names in code. They
  are unique without regard to case among inputs, and among outputs.
- An entry without `id` gets one when the tool next saves the file; until then it is refused with that hint on the
  command line. Two entries with one `id` are an error that names both.
- The file stays version 1; a missing key is an empty list.
- Words of C++, C# and GDScript are refused as names, and so are two inputs that give one name in the code (`Wind` with
  `SetWind`).
- `globalGameIoFiles`: `[{ "plugin": "unreal", "folder": "…" }]`, the folders the editor keeps the generated files in,
  relative to the settings file.

### The card

- Scope *Global* shows a picker of the list, filtered by the card's kind, with a search field.
- A typed name that is not in the list is **provisional**: it lives in the node, connects to the same provisional name
  in the effect, shows a mark, and has the button **Register in project**. Before registering, the card proposes names
  that are close ("BloodColor?").
- Registering writes the list and puts the id into this effect. **Other files are not rewritten**: an effect with the same
  provisional name and type is resolved by name when it is opened or converted, and keeps the id at its next save.
- The same provisional name with another type in one effect is an error. A shipping export with a provisional name warns.
- The list page shows how many effects use an entry (the dependency scan of #203). Nothing is deleted by itself, since
  game code may use an entry that no effect does.

### In the effect file

Three node parameters: `scope` (absent = effect), `globalId`, and the last known `name`, `valueType` and initial value.
With the list at hand the list wins; without it the effect still opens, plays and exports. An open effect follows a change of
the list at once and does not count as changed by it. An entry whose type changed so that a card's wires no longer fit
leaves the card as it was, with a line in the log; a compile is refused.

## 3. The package (format change)

- The compiler folds all cards of one id in an effect into **one port**, so any number of cards costs one binding.
  Input Signals that lead to several places go through a Sequence, in the order of the cards. **Output Signals with a value
  stay apart**, since each has a value of its own: ports `<id>`, `<id>/2`, `<id>/3`, … So several entries may have one id.
- The port's name in the program is reserved: `__LFX_GLOBAL_IN/<id>`, `__LFX_GLOBAL_OUT/<id>`. An effect-scoped name can
  never collide with it, and `set_game_property` by name cannot reach it.
- Header flag `1024` (`kLbPackageHeaderGlobalGameIo`), after the root GPU lifetime: count, then per entry the port index,
  the 16-byte id, the last known name, the type and the initial value. A package without globals is byte-identical to
  before; the format version stays 1. Per entry, in ascending port order: `i32` port, 16 bytes id, string name, `u8` type
  (0 to 7 as Property Value Type; 255 for a Signal without a value), `u8` flags (0; kept for the Position record of §7, and
  a reader refuses a bit it does not know), `f64` × width initial value (Input Property only; a Matrix row by row, a World
  Position absolute). The value of a valued Signal is the port after it. The layout is in
  `Converter/Cpu/SpawnableGroupPackageBinary.Globals.cs`.
- The initial value is also the program's own default, so a host without a store plays it.
- A provisional name has an id made from its name, the same in every effect.
- **Inside an Effect node, a Graph Group or a Spawnable Group** a global card stays global: the compile lifts it to the root of
  the effect that is played and routes it in (`InnerGameIoLowering`, `root-as-spawnable.md` §8). It makes no pin.

## 4. The runtime

Core gets one object, `GlobalGameIo` (`Core/Source/Host/LbGlobalGameIo.cpp`), with a slot per id: value, whether the game
set it, revision. The game writes to it; an `EffectWorld` is given one and reads it at the start of an advance.

**Two worlds at once.** The shared effect world is per `UWorld` in Unreal, one for the game plus one for previews in Unity,
and a node in the scene tree in Godot. Values must live longer than a level but never leak into a preview, so the store is
**per running game**, and several worlds may read it:

| | Holder of the game's store | Previews |
| --- | --- | --- |
| Unreal | a `UGameInstanceSubsystem`: survives level travel; each Play In Editor client has its own | each preview world has its own, with the initial values |
| Unity | the object that holds the shared simulation | the preview world has its own |
| Godot | the shared world node's owner, one per scene tree | the editor's preview tree has its own |
| C ABI | the handle the host creates | another handle |

The Live Preview in the LIBERA editor shows the list's initial values; a panel to change them is a later step.

**Cost when nothing changes.** Ids are looked up once, when a host first joins a store. After that a host with globals
compares one 64-bit revision per advance, a host without globals nothing. On a change it writes the slots whose own
revision moved. A graph that only reads unchanged inputs already skips its constant nodes (#297). Limit to hold: 1,000
effects with 4 globals each, no change, against the same effects with effect-scoped inputs: no measurable difference.

**Threads.** Calls come on the game thread. Writes go into the store's next state, which an advance takes when it starts.
So a write never waits for an advance in flight (Unreal's asynchronous one).

**Outputs.** Each host's events are moved into the store's queue after the advance is joined. The queue grows and has no
limit of its own (#352); its high-water mark is in the statistics. An effect that is stopped takes back what it has not
delivered to the store, not what has already gone there.

**Errors.** Unknown id, wrong width, NaN: the result says so, one log line per id, nothing changes. A package whose type
differs from the list's keeps its initial value, and says once that it must be exported again.

### C ABI (new)

```c
libera_global_io_create(out) / _release(globals)
libera_global_io_load_list(globals, json, byteCount)              /* the list, for names, types and initial values */
libera_global_io_find(globals, name, kind, outId)                 /* for tools; game code uses the generated ids */
libera_global_io_set_property(globals, id, kind, values, width)   /* kind: a spatial kind or LIBERA_SIGNAL_VALUE_NUMERIC */
libera_global_io_get_property / _clear_property                   /* clear = back to the initial value */
libera_global_io_fire_signal(globals, id, kind, values, width)
libera_global_io_next_signal(globals, LiberaGlobalSignal* out, uint32_t* has)
libera_effect_world_set_global_io(world, globals)                 /* NULL: initial values only */
libera_spawnable_host_set_global_io(host, globals)                /* a host that advances on its own */
```

`LiberaGlobalSignal`: `size`, id, host handle, container and instance id, effect time, position, width, values. Tags are
asked through the host handle, which is valid while the event is handled.

### The engines

| | Set, fire | Receive | Names |
| --- | --- | --- | --- |
| Unreal | `ULiberaGlobals` (the subsystem): `SetProperty`, `FireSignal`; Blueprint nodes with a picker | `OnSignal(Event)` | `FLiberaGlobalId` (an `FGuid`) with a picker in Details and Blueprint |
| Unity | `LiberaFxGlobals.SetProperty`, `.FireSignal` | `LiberaFxGlobals.SignalReceived` | `LiberaFxGlobalId`, serializable, with a drawer |
| Godot | the singleton `LiberaFxGlobals` | its signal `signal_received` | `StringName` constants of the id |

The engine reads the list from a file the project points to: `project.lfxsettings` as it is (the render target slots
already read it so), packed with the game.

## 5. The generated files

```
LiberaFxConverter globals --project <project.lfxsettings> --plugin unreal|unity|godot|c --outdir <dir> [--verify]
```

Built like `parameters` (#300): unchanged content is not written, `--verify` returns 1 when a file is stale. The editor
writes the same files after the list changes, if the project names a folder for them.

```cpp
// LiberaGlobals.generated.h (Unreal)
namespace LiberaGlobals
{
inline const FLiberaGlobalId WindDirection{...};                                   // Vector3
inline ELiberaRuntimeResult SetWindDirection(const UObject* World, FVector Value);
inline const FLiberaGlobalId Lightning{...};                                       // Signal
inline ELiberaRuntimeResult FireLightning(const UObject* World);
namespace Outputs { inline const FLiberaGlobalId PlaySound{...}; }                 // Signal, Float
}
```

C# and GDScript have the same names and one typed function per input; the ids of GDScript begin with `ID_`, because it refuses
a constant with the name of an engine class (`Time`, `Sky`). C has `LiberaGlobal_<Name>`, `LiberaGlobalSet_<Name>`,
`LiberaGlobalFire_<Name>` and `LiberaGlobalOutput_<Name>`. A World Position goes through `SetPosition` / `FireSignalAt`, so the
engine converts it; every other value goes as plain numbers. After a rename the old name no longer exists, so C++
and C# do not compile until the game follows; GDScript fails when the script loads.

## 6. Values from an engine's own mechanism

Material Parameter Collections (Unreal) and global shader values (Unity, Godot) hold some of the same values. LIBERA FX does
not read them, and no such door is planned (decided 2026-12-22): it would belong to one engine each, cost every frame even
when nothing changes, and each engine's set of types differs. **A project that uses them reads them in an Engine
Material.** The documents say so on the page about global values.

## 7. Position in every Output Signal (#352 stage 1, format change)

A sound needs name, position and strength at once. The Signal's name is the sound's name and its value the strength.
What is missing is the position:

- **Output Signal**, with either scope, gets an optional **Position** pin (World Position).
- Unconnected, the event carries the place of its scope: the owner's place, or the Instance Matrix inside a group.
- `LiberaGameIoEvent` and `LiberaGlobalSignal` get `double position[3]`; the engines give it in their own coordinates.
- In the package it is a third record of the port, after the value (`signal-values.md`), with its own flag bit.
- A Particle Output Signal reaches the game through the graph of its group, so its position is wired like any value.

## 8. Tests

- Core (`GlobalGameIoTests.cpp`): value before birth and in the burst at time 0; two worlds on one store; two stores;
  the order of Signals; paused and frozen; a type that differs; 1/2/8 lanes give the same events in the same order.
- C#: list, provisional names, register, rename without saving effects, duplicate id, folding, Effect nodes, byte-identical
  packages without globals, generated files compile (C++ and C#) and stay unwritten when unchanged.
- Each engine: the same table of calls and expected values; game and preview at once; level travel (Unreal); two Play In
  Editor clients (Unreal); the picker after a rename.
- Benchmark: 1,000 effects with and without, unchanged and changing every frame.
