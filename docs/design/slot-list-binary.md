# The render target slot list as binary data (#589)

Status: built in Core and in the three engines, 2026-12-28 (§8). No game reads the slots as JSON any more. Decided by the user: a game does not parse JSON while it runs, one basic struct
in Core, the game reads it nearly as it is, and byte order is handled properly (comments in #589). The design is accepted, with the decisions of §7.

It is the pattern for other small project data (globals, project shaders). Not for the packages of effects: those get a design of their own.

## 1. Before

One reader in Core, `draw::readTargetSlots` (#574), takes JSON. It ran in the game:

| Engine | Where the list comes from | When JSON is parsed |
| --- | --- | --- |
| Unreal | **Slot Definitions**, a file path. The game opens that file itself, so the project has to stage it | first use of a slot |
| Unity | `SetSlotDefinitions(json)`, called by the game | first use, and each call |
| Godot | `set_slot_definitions(json)`, called by the game | first use, and each call |
| Own engine | `libera_render_target_slots_read(json)` | each call |

A project that never changed its slots parsed `{}` to get the default list.

## 2. Where it is converted

| Step | Reads JSON | Who |
| --- | --- | --- |
| Conversion | yes | the engine's editor when it imports or exports, or the converter's command line |
| Game | no | takes the block |

**One writer, in Core.** `readTargetSlots` stays as it is and becomes the first half of the conversion, with its messages. `writeTargetSlots` makes the block from its result. The
three engine editors and the converter call Core; the converter ships `liberafx_native` already. So there is no second writer in C#, and nothing to keep equal by hand.

## 3. The block

Little endian on every platform, floats as IEEE 754. No pointers. Offsets count from the start of the block. A block starts at a multiple of 16 in a file that holds more than one.

Header, 32 bytes:

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | u32 | magic: the bytes `L F R S` |
| 4 | u32 | version, 1 |
| 8 | u32 | bytes of the whole block |
| 12 | u32 | number of slots, 0 to 8 |
| 16 | u32 | offset of the records |
| 20 | u32 | bytes of one record, 32 |
| 24 | u32 | offset of the names |
| 28 | u32 | bytes of all names |

Record, 32 bytes:

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | f32 x 4 | clear value |
| 16 | u32 | name: offset in the names |
| 20 | u32 | name: length without the 0 at its end |
| 24 | u8 | blend, as `SlotBlend`: 1 to 4 |
| 25 | u8 | format, as `SlotFormat`: 0 to 2 |
| 26 | u8 | used channels, 0 to 4 |
| 27 | u8 | in use, 0 or 1 |
| 28 | u8 | depth test, 0 or 1 |
| 29 | u8 x 3 | 0 |

- Names are ASCII (the reader allows only letters, digits and `_`). A 0 follows each, so C can use it in place.
- Labels and ranges of the channels are for the editor and are not in the block. What a game needs of them is "used channels".
- The largest block, 8 slots with names of 64 characters, has 32 + 256 + 520 = 808 bytes.

## 4. Reading

`viewTargetSlots(bytes, size, view, error)` checks and gives a view into the bytes: no allocation, no copy (except for the alignment, below). The caller keeps the bytes for as long as it uses the view.

1. The magic. **Seen in reverse, the block was written in the other byte order: refused with that reason**, not read as damaged data. Anything else: not a slot list. JSON gets a message of its own, because
   that is what games pass today.
2. The version. As for every binary, only the present one (`format-versions.md`).
3. The sizes: the whole block is there, the records and each name lie inside it, with offsets that cannot overflow.
4. blend, format, used channels and the two flags are in range, and the clear values are finite. A renderer uses them as an index or gives them to the GPU, and it is 8 records at most.

Not checked again: the letters of the names and names that appear twice. The writer has refused those.

**Alignment.** The structs need 4 bytes (`alignof`). The view is made in place only when the address has that alignment. Otherwise the bytes are copied once, at load, into memory that has it, and the view
is made there. `TargetSlotBlock::load` does both: it has a place of 808 bytes for the copy, so it allocates nothing, and says which way it went, so a test can see it. The view itself refuses an address that is not aligned; it never reads from one.

**A big endian machine.** None is supported today. The way for it: one pass that swaps the words of a copy at load, after the magic said so. Then the check and the view are the same code. The words to swap come from
the definition of §5, not from a list by hand. The pass is not written before such a machine exists, but the refusal is there from the start.

## 5. One definition

The structs in `LbTargetSlotBlock.h` are the definition. Each offset and size of §3 has a `static_assert`, and a build for a big endian machine stops with a message.

A generator like `Write-GpuLayout.py` (#291) pays off when a second language writes or reads the bytes. Here only Core does. The packages of effects are written in C#, so they need it; it is made there, and these structs move into it.

The default list becomes a constant in Core. A test holds it to `Editor/Assets/RenderTargets/RenderTargets.json`.

## 6. What changes for each engine

| Engine | Conversion | Game |
| --- | --- | --- |
| Unity | the importer of `project.lfxsettings` exists (for the globals) and stores the block in the same asset. A file in a Resources folder is used without a call, as the globals are | `SetSlotDefinitions` takes the imported asset, or the bytes. The variant with JSON moves to the editor assembly |
| Unreal | `project.lfxsettings` is imported into an asset (`ULiberaProjectAsset`), and the settings refer to that asset. The path of the file is in the import data of the asset, for a reimport | loads the asset once, when the engine has started. `SetLiberaRenderTargetSlots` takes structs and stays. `ReadLiberaRenderTargetSlots` reads a block |
| Godot | the export plugin writes the block; a project setting names the list, as for the globals. A game that runs from the editor converts when it starts, because nothing was exported | `set_slot_definitions` takes a `PackedByteArray` |
| Own engine | `libera_render_target_slots_convert(json)` in its tools, or `LiberaFxConverter slots` | `libera_render_target_slots_view(bytes)` |

- This changes public functions, so it lands before the RC. A call with JSON fails with a message that names the new way.
- What Unity and Unreal make for the game from the view (names as `string` and `FName`) is still allocated, once per list.

**Tests**
- `RenderTargetSlotCases.json`, the cases of the reader, also go through the writer and the view: the same values come back.
- One block as fixed bytes in the test, compared byte for byte with what the writer makes.
- Refused: the fixed block with its words swapped, JSON, a block cut at every length, each offset and count at its largest value, an address that is not aligned given to the view.
- The same block at an aligned address and at each of the 3 others: `load` gives the same values, uses the first in place and copies the others once.
- In each engine: a game with a list of its own draws into its slot (the present slot tests, with the block). A packaged Unreal game too, as staging is where it can fail.
- The CI check of #589 "no JSON reader in game code" can then list the slot files.

## 7. Decisions and what is open

Decided (coordinator, 2026-12-27):

1. **Unreal: an asset that the settings refer to,** not a staged file.
   - **Cooked:** the editor plugin adds the asset to each cook itself (`UE::Cook::FDelegates::ModifyCook`). The cooker of 5.8 and 5.9 also follows a path that a config file names, but the engine promises that nowhere, and it is
     silent when the asset is gone. The hook makes that an error of the cook.
   - **In memory at game start:** the runtime plugin loads it when the engine has started, before the first level. So the first play loads nothing.
   - **Checked** by `Tools/Check-UnrealPackagedSlots.py`: it packages a very small Shipping game, starts it without a window and reads which slots it found.
2. **One imported asset for the project,** with the slots and the globals as separate blocks (both built; the globals are `LFGI`, 2026-12-30). Each block has its own magic, version and size, so one can change without the other. A reader takes the block with its magic and does not
   look into the others.
3. **The preview of the editor may go through the same block.** It then draws from what a game gets. It is not needed for the requests below.

Open: **how much time this saves has not been measured.** The list is small and is read once. The reason is the rule, and a pattern that the larger data can follow.

## 8. Requests

All five are built.

| Nr | What |
| ---: | --- |
| 1 | Core: structs, writer, view, default list as a constant, C functions, command line, tests |
| 2 | Unity |
| 3 | Unreal: cooked, and in memory before the first play, in a packaged game |
| 4 | Godot |
| 5 | The JSON function leaves the C interface of the runtime; `render-targets.md`, `engine-integration.md` and `format-versions.md`, English and Japanese |
