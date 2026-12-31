---
name: liberafx-file-placement
description: Where a file of LIBERA FX goes — the top folders, the feature folders shared by Core and the three engine plugins, the public headers, tests, and how to move files. Read before adding, splitting, renaming or moving any file, and when one folder mixes features.
---

# LIBERA FX file placement

The user's rule (2026-12-22, #366): a reader finds a feature by its folder, and finds it **at the same place in Core and in
each engine**. Files of different features piled up in one folder are a defect, even when everything builds.

## 1. Top folders

| Folder | What is in it |
|---|---|
| `Editor/` | the editor (.NET, Avalonia). `Editor/Extensions/` holds the extensions that ship with it |
| `Converter/` | graph → package: `Compiler` (the library, with the list of the files of `Editor/` in it), `Cpu`, `Gpu`, `Gpu.Nodes`, `Cli` (command line), `UnrealExport` |
| `Core/` | the runtime (C++). The product; the plugins only feed and draw it |
| `Plugins/{Unreal,Unity,Godot}/` | reference implementations for engines |
| `SDK/` | what editor extensions are built against |
| `Samples/` | extensions to start from (effect samples are `Editor/Assets/Samples`) |
| `Skills/`, `Tests/`, `Tools/`, `docs/` | as named |

- Words: a **plugin** goes into a game engine; an **extension** is added to the editor. Never mix them.
- Every top folder has a `README.md` of about 10 to 20 lines (`Tools/Test-DocumentationLinks.py` fails without it).
- No new top folder without the user. No source file at the repository root.

## 2. Feature folders, the same everywhere

Use these names in `Core/Source`, `Core/tests`, and inside each plugin's runtime, editor and test folders:

`Interop`, `Host`, `Vm`, `Math`, `Particles`, `PointSets`, `Topology`, `Constraints`, `Collision`, `Procedural`,
`Renderer`, `Fields`, `Fluids`,
`Gpu`, `Package`, `Live`

`Renderer` has a folder per renderer the editor shows (`Sprite`, `Metaball`, `Ribbon`, …), named as in the editor;
what every renderer shares (draw descriptions, draw levels, Render Graph, post-process) stays in `Renderer` itself (user,
2026-12-22). A new renderer gets its own folder.

A system that acts on points of any kind (`Topology`, `Constraints`, `Collision`) is a top folder of its own, not
part of `Particles`, even while only particles use it: point sets, and what an effect made itself, are meant to take it
too (user, 2026-12-22).

- A new file goes into the folder of its feature. Pick by what the file is *about*, not by who calls it.
- A feature in Core and in an engine has the same folder name in both (`Core/Source/PointSets`,
  Unreal `Private/PointSets`, Unity `Runtime/PointSets`, Godot `src/PointSets`).
- Tests sit in the same feature folder name under the test folder of that place.
- A new name is a decision: ask the user, then add it to this list the same day.
- Unreal: which module a file belongs to (runtime, `LiberaLivePreview`, `LiberaUncooked`, editor, tests) is in `liberafx-design-decisions` (`references/runtime.md`, "A runtime module never needs the engine's editor").
- Engine-only folders keep engine words where the engine has them (Unreal `Components`, `Assets`; Unity `Components`,
  `Assets`, `Importers`, and Unity's own `Resources` and `Universal`). The editor folders `Preview` and
  `ResourceIdentity` have the same names in Unreal and Unity.
  Godot keeps `Player` for the parts of its node; its smoke tests stay flat in `Plugins/Godot/Tests`, because that
  folder is staged as the root (`res://`) of a test project.

## 3. Group by meaning, not by count

- A folder holds what belongs together. There is no file limit: a feature with many files keeps them side by side,
  and a folder is never split only because it is long.
- Split when a folder holds **more than one feature**: files a reader would look for under different names. Split
  before adding the next file of the other feature, and say so in the issue.
- A file split in a refactoring (for example past 1000 lines) stays one group: its parts go next to each other in
  the same feature folder, named after the original (`LbSpawnableHost.cpp`, `LbSpawnableHostInputs.cpp`, …).
- Do not make a folder for one or two files; put them in the nearest feature. Kinds the editor shows (a renderer)
  are the exception: each has its folder, however small, so it is found by its name and the next one is easy to add. Kinds the editor shows (a renderer)
  are the exception: each has its folder, however small, so it is found by its name and the next one is easy to add.
- Splits and moves are their own commits (see 5), never inside a feature change.

## 4. Public headers of Core

Three levels (user, 2026-12-22):

| Where | For whom | Promise |
|---|---|---|
| `liberafx/LiberaFX.h` | anyone in a hurry: includes every entry below | stable |
| `liberafx/<Feature>.h` (no `Lb` prefix: `Package.h`, `Playback.h`, `PointSets.h` …) | a custom engine; the C interface | stable: the only promise |
| `liberafx/engine/…` | engines that compile Core in (the three plugins) | may change between versions |

- **Renderers are parts of their own** (user, 2026-12-22): `Renderer.h` only includes `liberafx/renderer/<Part>.h`
  (`RenderGraph`, `Draw` for what every renderer shares, `Sprite`, `Procedural`, `Metaball`, `Ribbon`). A new renderer
  is a new file there, never more lines in a shared one. *Why:* renderers are independent; adding one must not mean
  writing into another's file.

A header only Core uses is not public: it lives in `Core/Source`. The C entries are the only files directly in
`liberafx/`; a C++ header for the engines goes to `liberafx/engine/<Feature>/` (the feature folders of §2), never back
to the old flat `liberafx/Lb*.h`. Every entry compiles alone as C99 (ctest `liberafx_public_entries_c`).

## 5. How to move files

1. A commit with **moves only** (`git mv`; `git show --stat -M100%` shows 0 insertions and 0 deletions).
2. A commit that changes every reference: build files, includes, scripts, `Tools/test-*.json`, skills, docs. Also the
   GitHub workflows (`Tools/Test-DocumentationLinks.py` checks the paths they use) and generated files (run the
   `Tools/Write-*.py` writers and `Converter/Cli shaders`).
3. The full test run with all three engines before landing. Compare outputs when the move should change nothing
   (file list of the built editor, assembly types).
- **Unity**: move the `.meta` file with its file, never let Unity create a new one: the GUID is how scenes find a
  script or asset. A lost GUID breaks users' projects. `Tools/Test-UnityGuids.py` checks that every file a project can
  refer to has a tracked one; a component or ScriptableObject is alone in a file of its name.
- User-facing docs describe the shipped editor and SDK, not the repository: `Assets/Samples` in a page about the
  installed editor stays `Assets/Samples`.
- Past release notes and measurements keep the names of their time.
