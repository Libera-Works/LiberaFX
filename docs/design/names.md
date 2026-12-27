# Names as numbers (#593)

While an effect runs, nothing compares or copies the text of a name. A name is a **number**: `NameId` in
`Core/include/liberafx/engine/Math/LbNameId.h`, the 64-bit FNV-1a hash of its exact UTF-8 bytes. 0 is "no name". Upper and lower
case are different names. `Editor/Models/Graph/NameId.cs` is the twin for the converter; both tests have the same known answers.

- **The number is not saved.** A package has the texts, and the numbers are calculated when it is loaded. So the hash can change
  without a new format.
- **The text stays** for the log, the errors and the user interface.
- **Two names with one number.** It is very unlikely, but it can happen, and the tests have two real pairs. The Game I/O port names of one
  program must have different numbers: the converter refuses the effect and names both, and Core refuses the program
  (`validGameIoMetadata`, `InvalidBinary`).
- **One calculation.** `hashText`, `hashBytes` and `hashByte` are the only FNV-1a 64 of Core. The key of a draw (`drawKey`), the identity of a program for the
  debugger, the shared particle programs and the digest of the math library use them, with the values that they had before. Not the same: the seeds
  (`seedOfName`, 32 bits, frozen) and the hashes that mix whole words.

## What an engine keeps

| What | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| The key of an instance's render scope | `LiberaFxScopeKey` (16 bytes and a number) | as before | as before |
| A name for a call into Core | written on the stack (`LiberaFxPackageNames.Text`) | as before | as before |
| The name in an event | one string for a package (`LiberaFxPackageNames`) | a copy for each event: an `FString` owns its text | one `String` for a name (`LiberaFxEffect::nameText`) |
| Splines that were sent | by slot and index | by slot and index | by slot and index |
| Slots of bones, identities of skins | UTF-8 kept | UTF-8 kept | read again only when the slots change |
| Parameters of a Pixel Program's material | as before | as before | `StringName` made once |

The camera, the owner and the discontinuity (`FrameInputs`) are written by the index of their port, which is found once when the effect is loaded.

## The game gets the number once

A game that calls an effect in every frame gets the number of the name once, and gives the number instead of the text.

- **The number is the `NameId`, not the index of a port.** It needs no effect, it is the same for every effect, and it stays right when a
  package is loaded again. An index would be a little faster, but after a reload it could point to another port and nobody would notice.
- **One path.** The calls by text make the number and go on as the calls by number. So there is one set of rules, and an unknown number has the
  result of an unknown name. 0, a default name and an empty text are "no name": *NodeNotFound*, and a Stop with it stops at once.
- **An unknown text can have the number of a port.** Then the call reaches that port. The check at the export and at the load is only for the
  names of one program; for a text of the game the chance is about 1 in 2^64 for each name.
- **What has it:** set, get and clear a property, send a Signal, stop with a Signal; for an effect and for one spawned instance. Globals have
  had their ids before.
- **C ABI:** `libera_name_id`, and `..._by_id` beside each call by name. Core's own functions take a `NameId`, and a text becomes one on its way in.
- **Unity:** `LiberaFxName`, a readonly struct with the text and the number, for a static field. No implicit conversion from a string: it would
  hide the calculation in every call.
- **Unreal:** `FLiberaName`, a struct for C++ and Blueprint. It calculates the number when the text is set or loaded, and saves only the text.
  C++ has overloads. Blueprint has nodes for Set Property and Send Signal only, to keep the list of nodes short. The nodes take the name by
  reference, so a variable has to be connected: a text typed into a pin would be made into a number in each call.
- **Godot:** `LiberaFxEffect.name_id("Speed")` gives an `int`, and the methods that take it end in `_id`, because GDScript has no overloads.
  A log message can show only the number.

Not built yet: numbers for names that several effects share (Point Sets, slots of bones, targets, tags). They need their own rule for two names
with one number.
