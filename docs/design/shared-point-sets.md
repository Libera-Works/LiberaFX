# Shared Point Sets (#201)

Status: contract written 2026-12-15. Stage A (this note, Core registry, C ABI, native tests) and Stage B for live
sharing (project registry, External Points From = Shared name, compiler, dependency edges and checks, MCP; §3.1)
are implemented. Stage C for live sharing (the Libera Point Source in Unreal, Unity and Godot, the
CpuSharedChandelier sample and its checks in the three engines; §8) is implemented. The library (asset shared) kind
and its loading follow.

A shared Point Set is **one more kind of Point Set** (a badge on the Attribute card, #202), not a new card or domain.
It lets many effects read points that someone else owns: the candles of every chandelier in view lit by one effect,
or the "bottom point of the hemisphere" selection that every effect uses.

## 1. The two kinds

| | Live shared | Asset shared (library) |
| --- | --- | --- |
| Who makes it | the game (an engine component) or a playing effect, at runtime | a library asset, authored once |
| Content | grows and shrinks while it plays | fixed data (shape and selection) |
| When missing | empty: nothing is drawn from it, nothing fails | must not happen: it is cooked with the effect |
| Runtime path | the shared effect world gathers it every advance (§4) | compiled into the reading effect's package like any Point Set; identical content is stored once (not yet) |

"Write to world" is for live sharing only. A definition everybody uses is a library asset, not something an effect
writes out (the editor says so next to the write setting).

## 2. The contract (`liberafx-new-feature`)

- **Domain:** Attribute. A shared Point Set is a Point Set source like Engine Mesh or External Points. It does not
  move points, link them or draw them: Topology, Constraint and drawing read it like any other Point Set.
- **Takes:**
  - From the game: per publisher, a shared name, the points (host coordinates), a stable id per point, and named
    attribute values (4 floats each, the Point Attributes user-column form, #107).
  - From the reading effect's package: the shared names it reads (a group name is expanded by the compiler into its
    member names) and, per attribute it reads, the user column it lands in.
- **Gives:** to each reading effect, one Point Set per read: every point of every publisher of those names, in effect
  coordinates relative to the effect's origin O (#144), with the attribute columns the effect asked for and the
  reserved `Alive` column (§5). To the engine and the editor: diagnostics per name (§7).
- **Order:** the shared effect world builds every read **before** the advance, from what was published before it.
  Like every cross-effect exchange (world-layers.md §2, dependency-graph.md §6), a reader sees the state at the
  start of the frame; a publishing effect's points reach readers one frame later.
- **Missing or empty input:** no publisher → an empty Point Set (count 0), and the effect goes on. A reader asks for
  an attribute the publishers do not have → that column reads 0, counted in the diagnostics. A publisher whose
  attributes do not match the name's schema → not merged, counted; the other publishers go on. Never an error that
  stops an effect.

## 3. Names

- **Rooted at the owner asset:** `SM_Chandelier_A/Candles`, `SM_Hemisphere/Bottom`, `FX_Torch/Embers`. Two owners
  may use the same short name; they are different names. A name is at most 512 UTF-8 bytes, `/`-separated, no empty
  segment.
- **Groups are explicit:** `Castle/Candles` lists the member names it gathers. The compiler expands a group into
  its members, so the runtime only ever sees concrete names.
- **IDs, not text, in the editor:** the project registry gives every shared name a stable id; effects and engine
  components refer to the id, and the compiler writes the current name. A rename keeps every reference (§3.1).
- **Point Sets that are not shared stay inside their effect:** their names never meet another effect's.

### 3.1 The editor (Stage B)

- **Registry:** the team project holds the list (`Editor/Models/Graph/SharedPointNames.cs`) in its project settings file,
  with the render target slots (#112; #216, `Editor/Services/Settings/ProjectSettingsFile.cs`): the team profile stores only
  the file's full path ("Project settings file", anywhere: a team share, a repository); unset, one default file in the
  local settings folder (not shared). The file is read again on every dependency refresh and when the path changes,
  re-read before every save, written as deterministic JSON; the per-user team profile keeps no list: `{id, name, attributes [{name, type Float..Float4}], members?}`. Validation:
  valid names (the Core rule), unique ids and names, at most 15 attributes, `Alive` reserved, a group lists 1–64
  plain names with the same attributes as the group. The compiler reads the active project's list.
- **Entrance card:** External Points with **From = Shared name** (no new card kind, #202: a badge of the Attribute
  card). It stores `shared` (the registry id) and `sharedName` (the name it last saw; used when the id is not in
  the list, so a recreated list still resolves).
- **Compile:** the card becomes Point Set kind 12. Each registered attribute and `Alive` (Float) gets a user column
  of the scope by name (shared with Point Attributes columns of the same name and width; another width is an
  error). An unresolved name is a compile error: the schema is unknown.
- **Dependency graph (#203):** a soft `read` of channel `points:<name>`, carrying the registry id; the package's
  dependency table keeps the id (category 5) so engines can find publishers and library assets by id. Registered
  names never dangle (the game publishes them); an unregistered one is the `UnregisteredName` warning.
- **MCP:** `libera_shared_point_names` lists names with their readers, sets entries, and removes a name only with
  `confirm` while it is read.

## 4. The runtime registry (Core, `LbSharedPointSets.cpp`)

The shared effect world (`EffectWorld`) owns one registry. On the owner thread, between advances:

- `setSharedPoints(publisher, name, points, ids, count, attributeNames, attributeValues, basis)` replaces what that
  publisher has under that name. Positions are converted once from host coordinates to effect coordinates (#161,
  #162) and kept absolute, in double. Count 0 removes the publisher from the name.
- `removeSharedPointPublisher(publisher)` removes it from every name (an engine component that is destroyed).
- `setSharedPointSchema(name, attributeNames)` fixes the attribute names of a name (from the project registry).
  Without it, the first publisher of a name fixes them until the name has no publisher left.

At each advance the world asks each effect which names it reads (the package's Shared Points sources, kind 8 of the
Point Set table) and hands it one built Point Set per read, relative to its origin, under the source's key. A read is
rebuilt only when a publisher of its names changed or a slot's grace ran out (§5).

## 5. Stable points: slots and `Alive`

Each read keeps a **slot** per (publisher, point id). A slot keeps its index while the point exists, so particle k
that follows point k (Point Set Count, Index = Particle ID) keeps following the same candle when other candles come
and go.

- A new point takes the lowest free slot.
- A publisher may send `Alive` with its attributes (it is not part of the schema): a point with 0 is absent but keeps its
  slot for as long as it is published, at the last position it had, in no chain (#374). The Libera Point Sources send it for
  a socket, bone, Transform or node of their list that is missing, so the points after it do not move up.
- A point that disappears keeps its slot and its last position for `kLbSharedPointSlotGrace` advances (120) with
  `Alive` = 0, so the effect can let its flame die out naturally; then the slot is free again.
- The reserved attribute `Alive` (lanes: 1 or 0, 0, 0, 0) is always available to readers.
- The Point Set's count is the highest used slot + 1; free slots in between read `Alive` = 0 at the origin.

## 6. Limits

| What | Limit |
| --- | --- |
| Names a world holds | 4096 |
| Publishers a name holds | 4096 |
| Points one publisher puts under a name | 65536 |
| Slots one read holds | 262144 (more points are not merged; counted) |
| Attributes a schema has | 15 (`kLbMaxUserColumns` − the reserved `Alive`) |
| Names one read gathers | 64 |

## 7. Diagnostics

Per name: publishers, points, rejected publishers (schema mismatch), points dropped by the slot limit, and readers
whose name had no publisher at the last advance. The C ABI exposes them so every engine can show them, and #203's
dangling-read check uses the same rule at authoring time.

## 8. Engines (Stage C)

- A "Libera Point Source" component in each engine gathers points (sockets, child transforms, an array; also from a
  construction script) and publishes them under a shared name picked from the registry. It follows moves, adds,
  removes and destruction. Implemented: Unreal `ULiberaPointSourceComponent`, Unity `LiberaFxPointSource`, Godot
  `LiberaPointSource`. Each publishes every frame (before the shared world advances) with point ids = its point
  order, a publisher id from the object, and the world's basis; it removes the publisher when it is unregistered,
  disabled or leaves the tree. Blueprint, C# and GDScript functions set world points and attributes, publish now,
  read the name's stats and list dangling reads (dependency-graph.md §6).
- The sample CpuSharedChandelier reads `SM_Chandelier/Candles`; the .NET `--shared-chandelier` scenario and the
  engine checks (Unreal `Libera.Runtime.SharedChandelier`, Unity `LiberaSharedChandelierVerification`, Godot
  `shared_chandelier_smoke`) publish three chandeliers from the same fixture and expect a flame on every candle,
  Alive 0 flames during the grace after one is removed, and none after it.
- Library assets are ordinary engine assets (UObject, ScriptableObject, Resource). Effects hold them by the engine's
  asset reference, so the engine cooks and loads them; LIBERA FX never decides when to load. Hard references load
  with the effect; a soft reference starts the engine's async load and the read is empty until it arrives.

## 9. Not here yet

- Effects that publish their own points to the world (live, from particles).
- The resident cache for library assets shared across effects, and the optional "prepare" API.
- Visibility culling of far publishers (#185).
- The same id-based registry for World Field tags.
