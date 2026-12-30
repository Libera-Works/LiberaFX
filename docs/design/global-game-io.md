# Global Game I/O (#290)

Status: 2026-12-24. All stages are built: the list, the cards, the package block and the `globals` command (§2, 3, 5),
the Core store with its C ABI, the package reader (§4), the position of every Output Signal (§7), and the engines (G3):
`ULiberaGlobals` in Unreal, `LiberaFxGlobals` in Unity and Godot, with pickers for the ids.

Settled on 2026-12-22: values live while the game runs; an optional Position pin (§7); no door for an engine's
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
  them: late, it would fire at a moment nobody chose. Core sees who is frozen and who is not in a world's advance; for a host
  that advances on its own the engine says when the pause ends (`skipGlobalSignals`). A stop by tag with a Signal is another operation and still does.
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
  (0 to 7 as Property Value Type; 255 for a Signal without a value), `u8` flags (0; a reader refuses a bit it does not know;
  the position of §7 is in the port table, not here), `f64` × width initial value (Input Property only; a Matrix row by row, a World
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

**Measured** (2026-12, one core, shared machine, so times vary by 10 % and more). An effect without a global has no byte
more than before, and runs about 40 instructions more in a frame: 1.05 % of the smallest effect's 3,800, 0.1 to 0.4 % of the
others measured. In time that does not show: 185 ns against 189 ns before for the smallest one, each the mean of four builds
whose code lies 16 bytes apart, which alone moves the time by 7 to 20 %. Unchanged globals cost what inputs of the effect's own do.
A changed value costs about 170 to 330 ns for each effect that reads it, the call that sets it about 30 ns, however many
read it:

| Effects that read it | Own input set in each, every frame | Global set once, every frame |
| --- | --- | --- |
| 1 | 0.7 to 0.9 us | 0.9 to 1.0 us |
| 100 | 65 to 133 us | 62 to 75 us |
| 1,000 | 793 to 1,493 us | 833 to 1,434 us |

**Threads.** The game may set, fire, read and receive from any thread. Writes go into the store's next state, which an
advance takes when it starts, so a write never waits for an advance in flight (Unreal's asynchronous one). An effect that is
being advanced keeps the values of its advance to the end; what is set meanwhile belongs to the next one.

**What an advance does.** Values first, then Signals in the order of the calls, then the hosts advance. A host that is born
in the advance gets the values before its first step and the Signals right after it. A frame that is held
(`LIBERA_FRAME_HOLD`) or refused takes neither. An effect that had its number of valued
firings for the frame keeps the Signal and hears it in a later advance, in order.
A world that does not advance (paused, hidden) and an effect that cannot keep up are at most 1024 Signals behind
(`kLbMaxWaitingSignals`, limit `global-signals-waiting`): the newest stay, the statistics count the others (`droppedSignals`,
once for each world or effect that lost one). A Signal whose type the list changed after the call is not delivered.
An advance that only asks the game to read its events first (`QueueRejected`, `limits-and-costs.md`) has taken both: the
Signals were heard as if the game had fired them just before it, and the repeated advance does not hear them again.

**Outputs.** Each host's events are moved into the store's queue after the advance is joined. The queue grows and has no
limit of its own (#352); its high-water mark is in the statistics. An effect that is stopped takes back what it has not
delivered to the store, not what has already gone there.

**Output Properties with a Signal** (`game-api.md` §8). A global Output Signal carries the Output Properties of the effect
that sent it, read by name with `libera_global_io_signal_property`. The copies move to the store with the events, one for
each step and sender, and are readable from any thread until the first advance of that world after
`libera_global_io_next_signal` gave the event, also when the effect is gone by then.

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
libera_global_io_signal_property(globals, signal, name, values, outWidth)   /* an Output Property of its sender */
libera_effect_world_set_global_io(world, globals)                 /* NULL: initial values only */
libera_spawnable_host_set_global_io(host, globals)                /* a host that advances on its own */
libera_effect_world_skip_global_signals(world)                    /* a frame in which none of its effects advances */
libera_spawnable_host_skip_global_signals(host)                   /* the end of its pause, if it advances on its own */
libera_spawnable_host_uses_global_io(host, out)                   /* no store for a game without globals */
libera_spawnable_host_hand_over_global_signals(host)              /* sent by a call of the game after the last advance */
libera_global_io_describe(globals, id, ...)                       /* kind, type and name */
libera_spawnable_host_global_io_mismatches(host, out)             /* ports whose type differs from the list */
libera_global_io_set_coordinate_basis(globals, ...)               /* as for a host */
libera_global_io_statistics(globals, out)
```

`LiberaGlobalSignal` (200 bytes): `size`, id, host handle, effect time, position, width, values, number of its properties. It has no container and
instance id: a global Output Signal always leaves from the root (`root-as-spawnable.md` §8). Tags are asked through the host
handle; it is 0 when the host was released before the event was received.

### The engines

The calls are in `game-api.md` §9.2: `ULiberaGlobals` (a game instance subsystem), `LiberaFxGlobals` in Unity and Godot. The
pickers for ids are its step 3 (built).

- **The store** is made by the first use or by the first effect with a global (`uses_global_io`). In the editor and its
  previews there is none, and the effects play their packages' initial values.
- **An effect** gets the store before its start step, which it makes alone; the shared world has it from then on and takes the
  effect over.
- **Delivery** is at the end of the engine's frame, after every effect's own events, also for effects that advance alone.
  A frame in which no effect advances calls `skip_global_signals`.
- **The list** comes from `project.lfxsettings` as the block `LFGI` ([effect-ir.md](effect-ir.md) 4.3); a game reads no JSON. Unity: the importer makes it, for the file in a Resources
  folder. Unreal: the asset that the project settings name (Libera Render Targets, Project Asset). Godot: the export plugin, for the file of the project setting. Other engines:
  `LiberaFxConverter globals-list --project <file> --output <file>` or `libera_global_io_convert_list`.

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

- **Output Signal**, with either scope, has an optional **Position** pin (a vector relative to the instance origin, like every
  position in a graph).
- Unconnected, the event carries the place of its scope: the Instance Matrix of the Spawnable Group it is in when that pin is
  wired (an Effect node: the Matrix of the copy), else the owner's place. An Instance Output Signal has the owner's place.
- `LiberaGameIoEvent` (192 bytes) and `LiberaGlobalSignal` have `double position[3]`, absolute, in effect coordinates; the
  engines give it in their own.
- In the package it is one more record of the port, after the value (`signal-values.md`): Output Property, width 3, World, flag
  bit 3 (8). With bit 4 (16) too, only a Signal that brings a position out of a group has one, and every other uses the
  owner's place. **A root Output Signal without a wire has no record**, so such packages are as before.
- A position leaves a group with its Signal, by the value routes of `root-as-spawnable.md` §8.5.
- Several cards of one name at the root are one port, so a wired position on one of them is refused; global cards with a
  position get a port each.
- A Particle Output Signal reaches the game through the graph of its group, so its position is wired like any value.

## 8. Tests

- Core (`GlobalGameIoTests.cpp`): value before birth and in the burst at time 0; two worlds on one store; two stores;
  the order of Signals; paused and frozen; a type that differs; 1/2/8 lanes give the same events in the same order.
  `GlobalGameIoEndTests.cpp`: an effect that a Signal ends, alone, from a pool and in a world; force, stop and release in a
  handler; a world that ends while its events wait; a type that changes after the call; more than 1024 waiting Signals.
  Run them with AddressSanitizer too: a reader used after its effect is gone shows only there.
- C#: list, provisional names, register, rename without saving effects, duplicate id, folding, Effect nodes, byte-identical
  packages without globals, generated files compile (C++ and C#) and stay unwritten when unchanged.
- Each engine: the same table of calls and expected values; game and preview at once; level travel (Unreal); two Play In
  Editor clients (Unreal); the picker after a rename.
- Benchmark: 1,000 effects with and without, unchanged and changing every frame.
