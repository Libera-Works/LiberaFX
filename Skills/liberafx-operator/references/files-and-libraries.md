# Files, libraries and the project

## Open and save

```json
{"name": "libera_graph_open_project", "arguments": {"path": "C:\\Effects\\Example.lfxproj"}}
{"name": "libera_graph_save_project", "arguments": {"path": "C:\\Effects\\Example-copy.lfxproj", "overwrite": false}}
```

Opening adds and activates a document without replacing other open documents.
If that path is already open, it activates the existing tab and preserves its
unsaved changes; it is **not** a reload-from-disk operation.

- Paths must be absolute local `.lfxproj` paths, not URIs or network shares. The parent directory must already exist.
- Saving targets the active document and includes its complete history tree.
- A destination owned by another open document is rejected even with permission to overwrite.
- These tools are unavailable inside graph-scoped in-editor chat. Report that restriction and use an authorized
  external MCP client or the editor's own UI.
- Older files are upgraded by the editor when opened, which marks them as changed; the first save keeps the original as
  `<name>.v1.lfxproj~`. Do not hand-edit format versions.
- `problems` in the answer lists lines of the file that could not be read. Each is a closed card, stops the export and is
  saved as it was. Say so; do not delete such a card without being asked.
- Every save records dependencies (custom nodes, groups, engine assets, tool and format versions); opening logs what
  is missing. File → Export Archive gathers project + groups + custom node definitions into one empty folder, with or
  without the undo history.

## Undo, Redo and history

History can branch after an edit at an older state; keep branches and bookmarks. Do not rewrite history JSON.

## What a rename or a delete breaks

- Dependencies between effects: tags connect effects without wires, so ask `libera_dependencies` before renaming a
  tag, deleting or moving an effect. `query`: `depends_on` (default; a read lists the effects it gets data from),
  `depended_by`, `impact` (everything a delete/rename breaks), `checks` (DanglingRead, CategoryMismatch, SimilarName =
  warnings; Loop = info, since cross-effect reads see the previous frame), `vertices`. Keys are IDs:
  `effect:<assetId>`, `group:<id>`, `resource:<id>`, `channel:<particles|fields|fluids|game|points>:<tag>`. It covers
  the open effects' folders and the group library, unopened files included; `incomplete: true` means some file was
  unreadable, so an empty answer is not proof.

## Libraries

- Library animations (#227): a Sprite renderer (CPU Particle, GPU Particle, Direct Draw) holds a local animation or a
  link to a Sprite Animation library asset (`<id>.lfxsprite` in the Group library directory) plus a copy. Builds use
  the newest revision (the copy when the library is missing), so editing the asset changes every effect that links it;
  packages store each timeline once. `libera_library_assets` (`kind=sprite`): `list` (with referencers), `save`
  (nodeId, name: save and link), `link` (nodeId, id), `unlink` (keep the copy), `lock` / `unlock`. Use a library
  animation when several effects share one (flame flap, hit ring); a one-off stays local.
- Point Set libraries (#215): `libera_library_assets` `kind=points`. A library (`<id>.lfxpoints`) holds the source
  nodes before one or more Point Set Outputs (Procedural Model, Procedural Spline, Point File, Engine Mesh, Text with
  `points=curves`; + Weight / Sort). `save` refuses a Text as points and a Point File with values of its own: their
  points carry their own attributes. The sets are named `<Library>/<Output>`. `save` (nodeId = a Point Set Output: its
  upstream becomes the library, the output reads it via an External Points card with `source=library`), `link` (nodeId
  = External Points card, id, output, load `hard` = in the package, stored once / `soft` = one slot per library
  output; export writes `<Library>.<Output>.<engine>.lfxpts` or one `<Effect>.<engine>.lfxbundle` with the effect and
  its `.lfxpts` files, which the engine imports into its library folder and binds; the effect starts once its slots'
  libraries are loaded; any library with the same output name and point kind that stores every built-in column the
  effect reads can be bound instead; libraries hold no Point Attributes, so a swap changes only the points and their
  built-in columns), `unlink` (make local: the library's nodes replace the card), `list`, `lock` / `unlock`. Builds
  use the newest revision.

## Shared names and the project settings

- Shared Point Sets (#201): External Points with `source` = `shared` reads the points every publisher gives under a
  registered shared name (asset-rooted, `SM_Chandelier_A/Candles`; a group lists several), relative to the effect,
  with the name's attributes and `Alive` as user columns. The attributes named `Normal`, `Velocity` (Float3),
  `Rotation` (Float4 quaternion) and `Radius` (Float) are converted from the game's axes and units, like the position;
  any other name arrives as sent. Read Normal with Read Point Attributes, the rest with Read Point Attribute. Export
  the effects that read the name again after a change. The card stores the registry id (`shared`) and the name it last
  saw (`sharedName`, which follows when `shared` is set by itself). The user manages the registry in Settings →
  Project → Shared Names and picks the name on the card; you manage the same registry with `libera_shared_point_names`
  (`list` / `set` / `remove`; `set` with new attributes on a group changes its names too and answers with every entry
  that changed; remove needs `confirm=true` while effects read the name).
- For the same effect at many places with few particles each (torches, candles, pickups), prefer ONE effect reading
  the places from a shared name over one effect per place: measured in Unreal (#256), 500 places cost about an empty
  scene as one effect, against several times more as 500 effects (each effect simulates on its own). Since #265,
  Unreal draws CPU sprite cards on the GPU sprite path of many effects of one template in one draw (any time
  dilation), so 500 effects no longer cost 500 draws there; the simulation cost per effect stays.
- The registry and the render target slots are saved in the project's Project settings file (#216): a full path
  anywhere (team share, repository); everyone who points at the same file reads the same lists. Read or change it with
  `libera_project_settings_file` (`path` omitted reads; `""` = the local default, which nobody else sees).
- `libera_project_settings_file` also lists the project's packs of own GPU nodes (`nodePacks`: used or not, or the
  error); `nodePack` with `useNodePack` switches one on or off for the whole team. To write a pack, read the docs page
  `node-packs`: a formula first (every engine; `"cpu": "graph"` with a node definition also puts it on CPU particles),
  a shader function only for Godot and Unity. `Samples/NodePack.Studio` beside the editor is a project to copy.
  `gpu_describe` lists the operators in use under their full names (`studio.nodes.fx/Pulse`).
- The same file holds the project's material parameters (#300): `libera_material_parameters` (`list` / `append` /
  `retire`, at most 32, never renamed, moved or deleted); afterwards the shader files are written with
  `LiberaFxConverter parameters`. It also lists LIBERA FX's own (`libera.params/...`). To pass values, set
  `materialParameters` on the Render Output of a Sprite or Model Renderer to full names, comma-separated (at most 10),
  and connect the Float4 pins `param_<Name>` / `libera_<Name>`; Metaball, Ribbon and Decal Renderers cannot pass any.
- An unregistered shared name is an `UnregisteredName` dependency warning and stops the compile.
- The game publishes with a Libera Point Source (Unreal `ULiberaPointSourceComponent`, Unity `LiberaFxPointSource`,
  Godot `LiberaPointSource`) on the owning object; a name read with no publisher for a second is logged once by the
  engine (dangling read). The sample `CpuSharedChandelier` (one effect, every chandelier's candles) registers
  `SM_Chandelier/Candles` when `libera_create_particle_sample` adds it.

## Missing assets

- Missing assets (a local file that is gone, an engine path a connected engine does not have) keep their reference
  unchanged through open and save, show "Missing asset: <path>" in the Inspector and Problems, and export still writes
  them (the engine uses its fallback). `libera_missing_assets` lists them with every use (`show: "all"` for
  unverified/present too, `check: true` asks the connected engines now); `libera_missing_assets_reassign` replaces the
  path everywhere (child graphs, Spawnable Groups, group overrides) or on one node (`nodeId`, `scope`, `parameterId`),
  one undoable edit. Engine records that stored the old path (Unreal, Godot) follow; Unity's own reference changes
  only when the slot is picked in Unity.
- In the engines, an exported package's dependency table names each resource by that engine's asset; each engine warns
  about a hard dependency it cannot satisfy (asset missing and not overridden, or a resource with no asset for that
  engine: bind it and export for that engine again) without loading anything (#217).
