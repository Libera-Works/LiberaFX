# Missing assets (#117)

Assets are handled like unknown nodes: a reference whose asset cannot be found opens, stays exactly as authored,
is shown, and can be reassigned later. Nothing is added to the file format: a reference is the string the slot
already holds (and the per-engine records of #97, `docs/design/engine-resources.md`).

## What is a reference, and when is it missing

- **References** are found with the existing `AssetReferenceIndex` walk over the whole document (root, child
  graphs, Groups, Spawnable Groups, group instance overrides): render node `assetPath`, material slots, material
  texture parameters, GPU particle textures and materials, and string parameters named like an asset (`asset`,
  `texture`, `material`, `model`, `flowmap`, `mesh`; Engine Texture, Flow Map Field, Point Set meshes). A parameter
  found only by its name counts when it holds a path. `MissingAssets.List` groups them by path with every use
  (owner path, node id, slot).
- **Presence** (`MissingAssets.Presence`): `builtin:*` is present; a local absolute path is checked on disk; an
  engine path (`EngineAssetPath`) is **unverified** until a connected engine of that kind answered
  (`EngineAssetPresence`); a reference of any other kind stays unverified (it cannot be declared missing).
- **Engine answers.** The editor asks each connected engine that may hold the path (its definition's
  `pathPrefix`, or no prefix when no other engine's prefix matches) with `asset_details`: details mean present, an
  error reply means missing, a timeout leaves it unverified. Asked when a document becomes active and when engines
  change; answers last while the same engines stay connected. MCP `check: true` asks again.

## Showing it

- **Inspector:** a resource parameter whose path is missing shows "Missing asset: <path>" with **Reassign...**
  (the slot's picker, this place only) and **Reassign all uses...**.
- **Problems / node:** the node that uses it, and the Group or Spawnable Group whose graph holds it (like the
  #121 availability problems).
- **Open:** the log lists missing assets (local files; engine paths are not known yet) next to the dependency
  check.

## Reassign

- `GraphWorkspaceViewModel.ReassignAsset(old, new, nodeId?, scope?, parameterId?, picked?)` →
  `MissingAssets.Reassign`: every value equal to the old path becomes the new one (parameters, JSON kept inside
  parameters such as material schemas and GPU state, group overrides), in the whole document or on one node. One
  `ReplaceGraphSnapshotCommand`, so one undo step. The new value must be an engine path or `builtin:*`.
- **Per-engine records follow.** For the reassigned slots, a record that is the old path (engines with
  `binding: path`: Unreal, Godot) becomes the new path when it fits the engine's prefix; when the new asset was
  picked from an engine that records its own reference (Unity), that reference replaces the engine's records.
  Otherwise an engine's own reference is kept (it may still resolve after a move).
- **Reassign all** in the Inspector opens the Content window; the pick's `asset_details` gives the engine reference.

## Export

- Export goes on with missing assets and names them in the status: the engine draws its fallback until they are
  reassigned. It stops only where the package cannot hold the reference (the compiler's engine path checks, or an
  engine with no recorded asset, #97); the failure message lists the missing assets too.

## MCP

- `libera_missing_assets` (`show`: missing | unverified | all, `check`) and `libera_missing_assets_reassign`
  (`path`, `newPath`, optional `nodeId`, `scope`, `parameterId`).

## Tests

- `--missing-assets` (`Tests/MissingAssetTests.cs`): presence rules, round trip, Inspector and Problems, reassign one
  place / all uses with undo, per-engine records, MCP. No engine run: the engine's answer is recorded directly.
