# Engine resources (#97)

Engine assets (models, materials, textures, Point Set meshes) are set **per engine**, and only from an engine that
is connected to the editor. A project names its **target engines**; a resource slot holds one asset per target
engine. With three engines connected the inspector offers three pickers, with one connected just that one, and with
none connected an asset cannot be set (what is already set stays and keeps working).

This builds on Resource Identity (#61, `docs/resource-identity.txt`): a `ResourceDefinition` is engine-neutral and
holds one `ProjectResourceBinding` per engine project; a `ResourceUse` ties a node slot (`assetPath`,
`material:<slot>`, `texture:<parameter>`, `mesh`) to it. #97 makes that the normal path instead of an expert pane.

## Target engines

- `GraphSnapshot.TargetEngines` (root only, saved in the `.lfxproj`): a subset of the known engines; missing
  means all of them. Edited in the inspector's root effect settings (**Target engines**), undoable; at least one
  stays on.
- **Engines are definition files** (`EngineTargets`). The built-ins are `Editor/Assets/Engines/{unreal,unity,godot}.json`;
  more are read from `<data root>/LiberaFx/Engines/*.json` (`LIBERAFX_DATA_ROOT`, else LocalApplicationData).
  A definition gives `id` (the name the engine's plugin reports when it connects), `displayName`, `fileSuffix`
  (package file names), `bindingFormat` (how its asset references are stored), `binding` (`path`: the asset path
  is the reference; `engine`: the engine sends its own reference with `asset_details`) and an optional
  `pathPrefix` checked on picked paths, and an optional `preview` (#139: package preview capability, framing,
  Editor Send control name, whether project resources resolve, the parameter-delta capability), so the preview
  host names no engine. Duplicate ids or suffixes are refused. Browsing and reading assets are the
  engine plugin's side (the `assets` / `resourceIdentity` peer protocol), so adding an engine to the editor needs
  only its file; Core takes the engine id as a string.
- The inspector shows a row for every target engine, connected or not, so a missing asset is visible.

## Picking an asset

- **Pick = record.** Choosing an engine asset in the Content window (or with the per-engine **Pick** button) does
  two things in one undo step: it writes the slot's legacy value as before (previews and old packages read it),
  and it records the asset as that engine project's binding of the slot's resource.
  - The slot's resource is created on the first pick (`ResourceDefinition` named after the asset, kind from the
    slot: model, material or texture; a Point Set mesh is a model) and reused afterwards, so later picks from
    other engines add bindings to the same resource.
  - The engine project must be registered (`resource_identity_project` status Ready). An unregistered project is
    registered on the first pick (`initialize`); a clone decision still goes through the Resource Identity pane.
  - The binding value comes from the engine: `asset_details` returns `resourceBinding` (`format`, `value`).
    Unity gives `unity.asset-guid-local-id.v1` (`<guid>:<localId>` of the picked asset); Unreal and Godot give
    their path (`unreal.object-path`, `godot.res-path.v1`).
- **Inspector.** Every resource parameter (the rows that already have a browse button) lists the target
  engines under it: engine, the bound asset (or "not set"), and **Pick**. Pick is enabled only while that engine
  is connected; it opens the Content window on that engine with the slot's asset class. A row whose engine is not
  connected says so.

## Pictures on the cards (#481)

A card that names an asset of an engine shows the picture that the engine has of it (`EngineThumbnails`, `EngineAssetUses`). The editor
draws none itself. The request is the one of the asset browser, `asset_thumbnail`.

- **Which engine.** The first connected engine that has the asset, by its own name for it: what is recorded for its project, else the
  path in the graph when that engine can have such a path. The next engine is asked only when the first has no picture. Unity is asked
  by its reference (`<guid>:<localId>`), because that is all the project has of an asset that was picked in Unity.
- **When.** Opening a graph asks nothing and waits for nothing. Only cards in view are asked for, one picture at a time. After
  scrolling, cards that left the view are not asked for any more.
- **How long.** Once for each asset and connection. At most 256 pictures of 128 pixels are kept until the editor closes, also when the
  engine or the graph is gone. A new connection asks again, as the asset may have changed; the old picture stays until the new one
  comes. An asset that changes while the engine stays connected keeps its old picture.
- **Pictures that the engine must draw first.** Unity and Godot do that in the background. They answer `"pending": true`, and the
  editor asks again, 4 times a second for 5 seconds. The asset browser and `libera_asset_thumbnail` use the same path. Before, Unity
  gave the icon of the asset's type the first time, and Godot a grey square for everything but a texture. An engine without a picture
  answers with an error, and the card stays as it is without a picture.
- **On which cards.** Engine Texture, Material and Model show their own asset, open at first. Without a picture such a card has no row
  for it and is as high as its values need. When the picture comes, the card grows downward. An automatic layout leaves that room from
  the start (`PictureRoom`, and `PictureRow.Height` in a layout without the view), so that no card lies under it then.
  Cards that they are wired to show the asset folded, as with Procedural results; opened, an asset without a picture is one
  line, a small icon and the name, and the box comes with the picture. A Point Set's Engine Mesh shows its points when the engine sent them, else the picture.

## Engine Texture

- **Engine Texture** node (Rendering): one texture, picked per engine like any slot (`assetPath`, kind texture).
- An Engine Material's texture parameters become input pins (port type `Texture`). Wiring an Engine Texture into
  one makes that texture parameter take the node's texture: before compiling, the parameter's value becomes the
  Engine Texture's value and the slot `texture:<parameter>` uses the Engine Texture's resource
  (`EngineTextureWiring`). Unwired parameters keep their own value. Such a node compiles to nothing.
- #647: on a texture pin of a Procedural Material the node stays, as a Procedural Texture does: the package has a procedural resource of
  the kind `EngineTexture` with its path, and nothing of its pixels. Each adapter loads the asset as it loads the texture of an Engine
  Material, and binds it where the pixels of a Procedural Texture would go. An asset that is missing stops the effect with its path.
  - A material samples with mipmaps (`LIBERA_SAMPLE_GRAD`): the slope of the UV is taken once for the whole program, before a flipbook
    chooses its cell, so a step to the next cell draws no line.
  - sRGB is the asset's own setting. Godot has none on a texture, so its shader turns the slots of pictures into light (`libera_picture_slots`).
  - #423: the card says what is beyond the edge (Edge: repeat, stop) and what the texels are (Read as: colour, normal map with green down or
    up). Both are in the program, in the constant row with the slot (`reading` in `PixelInterpreter.lsl`), so no engine needs a second sampler.
    Stop: the place stays half a texel of the coarser mipmap in use away from the edge, and the sampler goes on to repeat. Normal map: two
    numbers, the third is calculated; the result is as that of the Normal Map operation. Unity keeps X in the alpha of some formats
    (`LIBERA_NORMAL_TEXEL`). Godot reads every picture as sRGB colours where the format can be, and its shader takes that back for a slot
    of numbers (`libera_number_slots`, `ProceduralResource::normalMaps`). An Engine Material refuses such a card: its sampler is the engine's.
  - A Point Texture takes no Engine Texture on its Procedural Texture pin: Core reads those pixels, and the package has none.

## Point Set meshes

- `PointSetEngineMesh` / `PointSetSkeletalMesh` `mesh` is a resource slot (location `mesh`, kind model): pickable
  per engine, and resolved like render slots when a package is made for an engine project.

## Export

- **One package per target engine.** Saving writes `Name.<fileSuffix>.lfxp` for every target engine
  (`Name.unreal.lfxp`, `Name.unity.lfxp`, `Name.godot.lfxp`), even for a project with one engine, so a package
  always says which engine it is for (`EnginePackageExport`). The converter does the same for each output.
- **Same format, different references.** The binary is identical apart from the asset references, which come from
  the assets recorded for that engine's project. No engine connection is needed: the references were checked when
  they were picked. If the document holds assets for several projects of one engine, the connected one is used.
- **Errors name the engine.** An engine with nothing recorded while the project uses engine assets, or a slot with
  no asset for that engine, stops the save with the engine and the node named. A project without engine assets
  writes the same graph for each engine.
- **The package records its engine.** Package format 14 adds the target engine id (a string; empty for live
  preview packages) after the header. Importers refuse a package for another engine with a clear message:
  Unreal (`ULiberaSpawnableAsset::ValidatePackageBuffer`), Unity (`LiberaFxSpawnableImporter`), Godot
  (`liberafx_import_plugin.gd`).
- **Live preview and Live Game** use the assets recorded for the peer's engine (`EnginePackageExport.PreviewContext`,
  no live probe); a slot with nothing recorded for that engine keeps its graph value, so a preview keeps working
  while assets are still being set for each engine. The Godot package preview takes them too.

## End-to-end check (#210)

`CommentImageSmokeTests --asset-pick [dir]` (`Tests/AssetPickEndToEndTests.cs`) takes the path a user takes, with the
test playing the Godot editor:

- **Connect:** the Godot editor connects to the preview host over its WebSocket (TLS, token) with `assets` and
  `resourceIdentity`. The editor asks for its project without being told to.
- **Pick:** the project opens from disk. The Content window opens for the Engine Model's asset slot, searches the
  engine, loads the model's details and assigns it. The pick is recorded for that Godot project.
- **Export:** Export VFX writes `AssetPick.godot.lfxp` through the file picker.
- **Play:** with a directory given, the package stays there. Godot's `asset_pick_play_smoke` then does what the
  `.lfxp` importer does: it checks the target engine and resolves `res://` references. A `LiberaFxEffect` node plays
  the result and draws the picked mesh.

The test found one bug. The Content window's asset metadata accepted only Unreal paths, so it never loaded details
for a Godot `res://` model (nor a Unity `Assets/` one), and Assign stayed disabled. The metadata store now uses the
engine path rule (`EngineAssetPath`).
