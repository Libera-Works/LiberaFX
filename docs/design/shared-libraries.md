# Shared libraries: Sprite Animation (#227) and Point Set (#215)

Status: design written 2026-12-15. Stage 1 (#227 Sprite Animation library) and Stage 2 (#215 Point Set library)
follow; progress is recorded in §10.

Related: Graph Group libraries (`Editor/Services/Assets/GroupAssetLibrary.cs`, `effect-node.md`), shared Point Sets
(`shared-point-sets.md`, #201), the dependency graph (`dependency-graph.md`, #203) and its hard-dependency checks
(#217), project settings (#216), sprite materials (`sprite-materials.md`, #95).

## 1. What a library is

A library asset is a piece of authored content that several effects use by reference. Changing the asset changes
every effect that references it the next time the effect is compiled. There are three kinds, and all three use one
form:

| Kind | File | Payload | Referenced by |
| --- | --- | --- | --- |
| Graph Group (exists) | `<id>.lfxgroup` | a graph | a Graph Group / Spawnable Group node |
| Sprite Animation (#227) | `<id>.lfxsprite` | a sprite sequence or a sprite composition | a Sprite renderer (CPU, GPU, Direct Draw) |
| Point Set (#215) | `<id>.lfxpoints` | an Attribute-graph fragment whose Point Set Outputs are the library's names | External Points, From = Library |

### 1.1 The common form

- **One folder.** Every kind lives in the team profile's library folder (the folder Graph Groups already use,
  `TeamProfile.GroupDirectory`, shown as the library folder). The extension tells the kinds apart. No new setting.
- **One file per asset**, named `<id:N>.<ext>`, JSON:
  `{ formatVersion: 1, id, name, revision, locked, <payload> }`. Saving checks the expected revision, archives the
  previous one under `.versions/<id>/<revision>.<ext>` and writes whole files only, under a lock file. An archived
  revision is never replaced: a save that finds another content there is refused. A locked asset is read-only.
- **Standard assets** shipped with the tool (read-only, `Assets/Library/`) are cloned into the project library before
  they can be edited, like standard Groups.
- **Identity is the GUID.** The name is for display and for the asset-rooted names of Point Sets; renaming an asset
  keeps every reference.
- Code: `Editor/Services/Assets/LibraryAssetStore.cs` is the kind-independent store (validate, read, save with revision,
  archive, lock, list). Each kind adds a small record with its payload and validation. Groups use it
  too, with their own text form (`GroupAssetLibrary`).

### 1.2 References

A reference is `{ id, revision }` plus the **embedded copy** of the payload, exactly like a linked Graph Group:

- The node keeps the copy, so an effect opens, previews and compiles without the library. That is what a teammate
  without the library folder, a sample, an MCP client and a build machine get.
- The compiler (editor, live preview, `Converter/Cli`) loads the **latest** revision from the library folders and
  uses it instead of the copy. When the asset is missing, the build stops with "library asset not found" unless the
  converter is told to use the embedded copies (`--embedded-groups`, renamed in meaning to "embedded library
  copies"; it covers all three kinds).
- The standard modules are always known there too, also the ones registered in the running
  editor (#331). When the same id is in more than one library, equal content is accepted and different content or
  another revision stops the build; no library wins silently.
- The editor refreshes open effects' copies when the library folder changes (the catalog's file watcher), so the
  preview shows the new asset right away.

### 1.3 Local content (decision for #227)

**Recommendation: keep local animations.** A Sprite renderer either holds a local animation (only the embedded data,
no reference, as today) or a library reference (the reference plus its embedded copy). Reason: an effect must stay
one self-contained file when nobody needs sharing (one-off effects, samples, MCP-written sprite data), and the
embedded copy is needed anyway for the linked form (§1.2). So the data on the renderer does not change; the reference
is one more hidden parameter. Unifying to "assets only" would force a library folder on every user and make every
effect depend on a file next to it, with no gain over the linked form.

- **Save as library** turns a local animation into a new asset and links the renderer to it.
- **Use library animation** links the renderer to an existing asset (the copy is taken from it).
- **Make local** removes the reference and keeps the copy.

## 2. The contract (`liberafx-new-feature`)

- **Domains.** A library is not a domain. A Sprite Animation library is data for the drawing domain (the renderer's
  flipbook); a Point Set library is data for the Attribute domain (one more Point Set source, a badge of the
  Attribute card, #202). Neither knows about the other.
- **Takes:** the library folder(s) at compile time; nothing at runtime except what the package carries (hard) or what
  the engine has loaded (soft Point Set libraries, §5.3).
- **Gives:** the same compiled data the local form gives: a renderer's sprite timeline, a Point Set table entry.
  Runtime consumers do not know whether data came from a library.
- **Order:** resolved before compilation (like linked Groups); no new place in the runtime order.
- **Missing or empty:** a missing asset stops the build (the schema is unknown) unless embedded copies are used. A
  soft Point Set library that is not loaded yet holds the instance back (§5.3).

## 3. Package: the library block (stored once)

The LFXP container (format version 1, prerelease: changed in place) gains header flag 64 (`libraries`). The block
follows the dependency table and comes before the seeds and the asset id:

```
u32 count (1 ≤ count ≤ 4096)
count × {
  u8   kind        2 = Point Set (a Point Set table source, binary), 3 = Vertex Animation (its frames), 4 = the numbers of a sprite animation
  u8   reserved[3] 0
  16 B key         the first 16 bytes of SHA-256(kind byte ‖ payload)
  u32 + bytes      payload (≤ 64 MiB)
}
```

- **Content-addressed.** The key is derived from the content, so the same content is stored once in the package no
  matter how many renderers, templates (Effect nodes) or sets use it, and whether it came from a library or is a
  local animation that happens to be equal. Core checks every key against its content and rejects duplicates.
  Only the bytes that an engine's import has checked are read again without that check (#652, `thread-provider.md`): effects share the
  data by its key, so one that brings other data under a key in use is refused, with a message that names both effects.
- **References inside the package.** A renderer's sprite timeline in a render configuration (`LFDR`) or in the GPU work (`LFGE`)
  has its part count and either its numbers or the key of a library entry of kind 4 (64-bit floats, little endian). Core's package
  loader replaces the key by the numbers before anything else reads the block, so describeRender, the GPU payload reader, asset
  overrides and every engine see one form. A Vertex Animation keeps the key of its entry of kind 3. An unknown key, a kind mismatch
  or an unused entry is `InvalidBinary`.
- A Point Set table entry whose source is a library writes source kind 17 + the 16-byte key; Core reads the entry's
  payload as that source (§5.2). Then come the user columns that the effect reads from it: u16 count, and for each its
  name (u8 length, ASCII) and u16 its place in the scope. The payload names the columns of its points (#447), so it is
  the same for each effect, though the places are not.
- The C# reader (`SpawnableGroupPackageBinary.Read`) expands the same way, so editor tools see full data.

## 4. Dependency graph (#203)

- New vertex: `library:<kind>:<id>` (`library:sprite:<id>`, `library:points:<id>`), display name = asset name.
- Edges: `reference` effect → library. Strength: **hard** for Sprite Animation (always in the package); Point Set
  libraries are **hard** by default and **soft** when the reading card says so (§5.3).
- Package dependency table: new entry kind 5 = library reference, strength 0 hard / 1 soft, category 0 for sprite and
  5 (points) for Point Set, the library asset id, the asset name. A soft Point Set library entry also names the engine
  asset it is bound to in an export for one engine (#217), so engines can check it without loading.
- `libera_dependencies` and the editor's dependency view list library vertices; **Referencers** in the library views
  is the reverse closure of these edges (dependency-graph.md §8).
- #217 checks: hard library entries are inside the package, so they are always satisfied; a soft entry whose engine
  asset does not exist is a problem, like a resource.

## 5. Runtime: lifecycle per engine

LIBERA FX never decides when to load. It follows the engine's asset lifecycle.

### 5.1 Sprite Animation: hard only

A sprite timeline is small (a few KB). It is always inside the effect package (in the library block, once). The
engine loads it with the effect; nothing to do in the engines. No soft option.

### 5.2 Point Set: hard (default) — in the package, built once per world

- The library's Point Set definition is compiled into the reader's package like any Point Set, and the table source
  goes into the library block, so it is stored once in the package. A library holds a source (Procedural Model,
  Procedural Spline, Point File, Text, Engine Mesh by engine asset identity) and the Sort Points and Point Set Weight cards between it and
  the output. Point Attributes (a card with its own graph), Use Frozen and Constrain Points are refused
  (`PointSetLibrary.ValidateGraph`; Save as library drops Use Frozen). So are baked points with columns of their own (Text as
  points, a Point File with picked values): the numbers of the columns belong to one effect, the library is stored once. The Sort and Weight cards compile into the
  reading effect's table entry, like the effect's own Point Attributes, so only the source is the library's content.
- **Resident cache (Core `LbLibraryCache`).** The shared effect world keeps built library Point Sets by
  (block key, host mesh identity) with a reference count. The first instance that needs one builds it; others share
  it; it is released with the last instance. Sets that depend on the instance (particles, game slots, skinned meshes,
  curves fed by the game) are not cached and are built per instance as today.
- Engines: unchanged; Engine Mesh points still come from the host's mesh callback by asset identity.

### 5.3 Point Set: soft — a library file the engine binds (#244)

- **One file per library output.** Export writes each soft library Point Set Output as its own small file
  (`.lfxpts`, signature `LFPT`, format version 1: library id, library name, output name, kind 2, revision, the
  attribute columns the output gives, the Point Set source payload). Columns: u16 count, per column u8 width (1..4
  floats), u8 name length, ASCII name; the built-in columns its source stores (Procedural Model / Engine Mesh:
  Position, Normal, Tangent, UV0, UV1, Color; Procedural Spline: those and Binormal, Scale; frozen points: Position,
  Normal, UV0, Color), then the columns that its points bring (the Letter of a Text, the values of a Point File). Loose files are named `<Library>.<Output>.<engine>.lfxpts`. The effect package does not
  contain the source; its dependency table lists the library id as a soft entry.
- **Slots.** Each soft entry of the package's library block is a *slot*: point kind (1 points: a model, mesh or frozen
  set; 2 a curve), the library id and name it was built with, the output name it reads, and the library's attribute
  columns the effect reads (CPU Point Set Read outputs and Read Point Attribute names, GPU `pointSetRead`, in the same
  column encoding). Slot i is the i-th soft
  entry. Core `bindLibrary` / C ABI `libera_package_bind_library` rewrites the package so slot i names the content key
  of a given file (same length; the result is verified by loading it). That is for imports and tools. A start binds all slots at once to the plan that
  the asset holds (`EffectPlans::bind`, `libera_effect_plan_bind`, #589; `thread-provider.md` §8a).
- **Binding checks shape, not identity.** A file fits a slot when its output name and point kind match and it gives
  every column the slot lists with the same width; extra columns are fine (`libraryFits`, `LIBERA_LIBRARY_FITS /
  OTHER_OUTPUT / OTHER_POINT_KIND / NOT_A_LIBRARY / OTHER_ATTRIBUTES`; for OTHER_ATTRIBUTES the bind call returns the
  slot's column, `LiberaLibraryColumn`). Another library with the same output — another rock, another ring — can be
  swapped in inside the engine; one that does not fit is refused when it is bound, with the reason ("frozen.lfxpts has
  no attribute 'Tangent' of type Float4; the effect reads it from the slot for …"). A swap changes the source points
  and what the library stores for them: Point Attributes, Sort and Weight stay the effect's.
- **No search, no "beside the effect".** An engine never looks for libraries by id or folder. Each engine keeps the
  binding on the effect asset: Unreal `ULiberaSpawnableAsset::SoftLibraries[i]` (`SetSoftLibrary` checks the fit),
  Unity the `.lfxp` importer's Soft Libraries (each bound path is a `DependsOnSourceAsset`; `LiberaFxEffectAsset`
  holds `LazyLoadReference`s), Godot `LiberaFxPackage.soft_libraries` (the `.lfxp` import options
  `soft_libraries/slot_i`; the library resources are the package's dependencies, so `ResourceLoader.get_dependencies`
  lists them and they load with it).
- **Play.** The engine loads the bound library assets (Unreal streamable manager, Unity lazy references, Godot with the
  package), which register their content (`libera_library_register`, counted), and plays the bound package bytes.
- **Missing libraries are named.** An unbound slot is reported at import and at Play with the library's name, id and
  output (`'Rocks' (8c1e…) output 'Surface'`); the effect returns NOT_READY until it is bound and loaded.
- **A bound library that cannot be loaded** (deleted, not in the build) is not waited for (#581). The engine binds its slot
  to nothing (`libera_package_bind_library` with a null library, in a start `BoundLibrary` without bytes): the package then names a key that Core always has, an
  empty Point Set. The effect plays without those points, and one warning names the library. Unreal knows it when the
  streamable manager has ended without the asset, Unity when a set reference gives no asset. Godot loads the libraries
  with the package, so there a slot is bound and loaded, or it has none and waits.
- **No half-drawn frames:** an instance whose soft libraries are not all registered does not start (no spawn, no
  draw, time does not advance).

### 5.4 Effect bundle (.lfxbundle)

- One file carrying an effect and the `.lfxpts` files it uses: `LFXB`, u32 version 1, u32 count, then per file u8 kind
  (1 the effect, first and only once; 2 a library), u8[3] 0, u32 slot (0xFFFFFFFF for the effect), u32 + UTF-8 file
  name (no folders), u32 + bytes. The editor writes it when the export file type is `.lfxbundle`
  (`<Effect>.<engine>.lfxbundle`); the converter writes it for a `.lfxbundle` output. Core `readBundle` / C ABI
  `libera_bundle_read_info/entry` read it.
- Library files inside are named `<Library>.<Output>.<id>.lfxpts`, so the same library from any bundle is one file.
- **Import.** The effect lands where the bundle is dropped. Each library goes to the project's library folder
  (Unreal: Project Settings > Plugins > LIBERA FX Libraries; Unity: Project Settings > LIBERA FX Libraries, stored in
  `ProjectSettings/LiberaFxLibraries.json`; Godot: `libera_fx/import/library_folder`), or the drop folder when none is
  set. Only that one file is checked: the same library at the same or a newer revision is reused, an older revision is
  updated in place, a different library under the name is an error. Each library is then bound to its slot.
  Unreal imports the bundle as the effect asset (the factory consumes the file); Unity keeps the `.lfxbundle` asset,
  writes `<bundle>.lfxp` beside it and binds the importer's slots; Godot imports the bundle as the `LiberaFxPackage`
  (no `.lfxp` is written).
- **Reimport never duplicates.** Each engine keeps what it wrote in a file that is committed, and a reimport writes to those
  assets wherever the user has moved them (when they still hold the same library), and only otherwise to the library folder:
  - Unity: the GUIDs of the `.lfxp` and the libraries, in the bundle importer's userData (`.meta`).
  - Unreal: the soft references of the effect asset's slots, compared by library id and output (#381).
  - Godot: the uid of each library file, by library id and output, in `<bundle>.lfxbundle.assets.tres` beside the bundle (#381;
    `liberafx_import_record.gd`, which gives a file a `.uid` when it has none). It is not in the imported resource, because `.godot`
    is not committed: a fresh clone would write a moved library again. **Commit it with the bundle.** The editor plugin moves it
    along when the bundle is moved in the FileSystem dock; outside the editor, move both. When it cannot be read, for example after
    a merge conflict, the import stops with an error. In an editor with a window one dialog then asks for all such effects at once
    (`liberafx_record_dialog.gd`): **Later** changes nothing, because version control can bring the file back; **Make it again**
    (`liberafx_record_repair.gd`) writes it new and imports the effect. This is the only search in the project, and only on
    request: a library is found by its id and output; a texture (#357) by the uid that is left of the broken text, else by the
    same bytes in a file that no other effect has made. Nothing is deleted, an edited texture stays, and when two files could be
    the one, both are named and nothing is written. The import of an `.lfxp` keeps its textures and materials in the same
    kind of file (#357), each in a section of its own.
- **Scale.** An import never searches, so 1000 unrelated `.lfxpts` in the project do not change the cost of importing one
  bundle or one `.lfxp` (tests: Unreal `Libera.Runtime.LibraryScale`, Unity `LiberaLibraryBundleVerification.RunScale`,
  Godot `library_bundle_smoke`; bound: at most 2× the time without them plus 2 s).
- Tests: native `liberafx_package_library_tests` (slots, fit, bind, bundle), .NET `--point-set-gpu` /
  `--shared-libraries`, Unreal `Libera.Runtime.LibraryBundle` and `Libera.Runtime.PointSetGpu` (swap), Godot
  `library_bundle_smoke`, `record_repair_smoke` and `point_set_gpu_smoke` (swap), Unity `LiberaLibraryBundleVerification` and
  `LiberaPointSetGpuVerification` (swap). The bundle tests also bind 256 effects to one library. The attribute check: native and .NET bind
  `gpu-point-set-library-frozen.lfxpts` (frozen points, no Tangent) to `gpu-point-set-library-tangent.lfxp` (refused,
  naming Tangent) and to the soft effect (fits); Unreal `Libera.Runtime.LibraryBundle` does the same through
  `SetSoftLibrary`.

## 6. Editor flows

- **Library panel.** The existing Group library list shows all three kinds (filter by kind), with Open, Lock,
  Referencers (from the dependency graph) and, for standard assets, Clone to project.
- **Sprite Animation window.** A bar above the timeline shows "Local" or "Library: <name> (revision n)". Buttons:
  Save as library…, Use library animation…, Make local. Editing a linked animation and pressing Apply saves a new
  revision of the asset (refused when it is locked) and updates every open effect's copy.
- **Point Set library.** In an Attribute graph, **Save as Point Set library…** on a Point Set Output copies the
  output and its upstream nodes into a new asset; the output's name becomes the asset-rooted name
  `<Asset>/<Output>`. External Points gets **From = Library** with an asset picker and an output picker, and a
  **Load** setting (Hard / Soft). **Open library** opens the asset's graph as a document; saving writes a new revision.
- **MCP.** `libera_library_assets` lists assets of a kind with their referencers, creates one from a renderer or a
  Point Set Output, links or unlinks a node, and saves a payload.

## 7. Limits

| What | Limit |
| --- | --- |
| Library block entries in a package | 4096 |
| One entry's payload | 64 MiB |
| Sprite library asset file | 16 MiB (the Group file limit) |
| Point Set library outputs per asset | 64 |

## 8. Tests

- .NET: store (create, save with revision, archive, lock), resolver (latest revision over the copy, missing asset,
  embedded copies), compiler (two renderers and two templates → one block entry), C# reader round trip, editor flows
  (Save as library / Use / Make local), MCP.
- Native ctest: library block read (key check, duplicate, unknown reference, unused entry, kind mismatch), expansion
  gives the same describeRender result as an inline animation; Point Set cache refcounts.
- Engines: each engine's existing sprite animation test runs a fixture whose two renderers share one library
  animation; the Point Set library fixture (procedural, hard) draws on every point in Unreal, Unity and Godot; soft
  loading has its own test per engine.

## 9. Not here

- Moving Graph Groups onto `LibraryAssetStore` (same files; a refactor only).
- Soft loading for Sprite Animation (small; no need).
- Live (runtime) editing of library assets in a running game beyond what live preview already sends.

## 10. Progress

- [x] Design (this note).
- [x] Stage 1, #227 (code, .NET and native tests; engine pass running):
  - `LibraryAssetStore<T>` (`Editor/Services/Assets/LibraryAssetStore.cs`), `SpriteAnimationAsset` / `SpriteLibraryLink` and the
    compile-time resolution (`Editor/Services/Sprite/SpriteAnimationLibrary.cs`, hooked into `GroupCompilationResolver` unless
    the embedded copies are used). CPU Sprite renderer: hidden `spriteLibrary` parameter; GPU: `GpuRendererSettings.SpriteLibrary`.
  - Package library block (header flag 64): C# writer/reader `SpawnableGroupPackageBinary.Libraries.cs` (every
    `"spriteAnimation":{...}` is extracted, content-addressed, and expanded again on read); Core
    `LbPackageLibraries.cpp` (key check, expansion in the loader, unused / unknown entries refused). Identity stamping
    (`LbAssetOverrides.cpp`) now keeps the seed and library flags.
  - Dependency graph: `library:sprite:<id>` vertices, hard `reference` edges, package dependency kind 5 (Core, C ABI,
    Unity enum, engine summaries in all three engines).
  - Editor: Sprite Animation window library bar (Save as library, Use library animation, Make local; Apply on a
    linked renderer saves the next revision and refreshes every open document) via `ParticleSpriteAuthoring.Library.cs`.
  - MCP `libera_library_assets` (kind sprite: list / save / link / unlink / lock / unlock).
  - Tests: `--shared-libraries` (store, resolution, dependency entry, block extraction/expansion), `--particle-sprite`
    (block round trip, editor library flow for CPU and GPU, sequence and composition), `--dependency-graph` (MCP),
    ctest `liberafx_package_library_tests` (expansion, key and payload corruption on the sprite fixture). Engines run
    the existing sprite tests on fixtures that now carry the library block (`shared-libraries` in test-features.json).
  - Docs: `sprite-animation.md` EN/JA "Share an animation between effects", MCP guide, operator skill.
- [x] Stage 2, #215: `.lfxpoints`, External Points From = Library, hard path + resident cache, soft path and
  `.lfxlib` (renamed `.lfxpts` with per-output slots in #244, §5.3) in three engines, docs, tests.
  - `PointSetLibrary` store + validation; a library card is lowered into copies of the library's upstream nodes;
    Point Set table kind 17 (content key) + package library entry kind 2 (soft flag 1 = key only); Core registry
    (`LbPackageLibraries`, public `liberafx/engine/Package/LbLibraries.h`, C ABI `libera_library_read_info/register/unregister`,
    `LiberaPackageInfo.softLibraryCount/missingLibraryCount`); `.lfxlib` export beside the package;
    `library:points:<id>` dependency edges; editor Save as library / Use library / Make local; MCP
    `libera_library_assets kind=points`.
  - Engines: Unreal `ULiberaLibraryAsset` + `.lfxlib` factory (fills Soft Libraries by the `LiberaLibraryId` tag)
    + async load on Play; Godot `LiberaLibraryResource` + ResourceFormatLoader (the effect is `STATE_LOADING` until it is bound);
    Unity `LiberaFxLibraryAsset` + importer + `LazyLoadReference` Soft Libraries (Play returns NotReady). The
    Point Set GPU tests of all three run the soft fixture (NOT_READY, then the library, then the Sphere) and the
    hard one; results equal the effect's own set.
  - Deviations from the plan above: the editor's "Open library" became **Make local** (copy the library's graph
    into the effect) next to Save as library; soft registration is process-wide (`libera_library_register`), not per
    world; an effect waits because host creation returns NOT_READY while a soft library is missing. Content is
    addressed by key, so a playing effect that carries the same library hard also serves soft readers.
