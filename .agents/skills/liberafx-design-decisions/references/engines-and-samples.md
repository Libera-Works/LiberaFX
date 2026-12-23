# Engines, samples and documentation site

Engine targets and versions (Unreal latest two, Unity 6.3 LTS + 7.0, Godot 4.8 minimum) are in `liberafx-cross-engine-feature` §0. This file holds the rest.

## Engine behaviour

- **Unity colour space**: the runtime works in linear; colour parity with Unreal and Godot is promised only in Linear projects, and the docs say so (2026-12-17, #282). Gamma projects are not converted.
- **Visual checks** use a black empty world with one straight-down directional light; the ground stays only as a decal receiver (albedo 0) (2026-12-17, #282). *Why:* anything else in the picture (sky, ground lighting) differs per engine and hides the particles' own differences.
- **Engine features we lack get added** (see `drawing.md`).
- **Engine importers never search** project assets (#244): see `liberafx-cross-engine-feature` §4.

## Samples

- **Each engine plugin ships its own samples** (#287, 2026-12-17): converted `.lfxp` files and a scene / level that uses that engine's own assets (meshes, skeletal sockets, materials, splines, textures), using only the engine's standard content. They open and play with the plugin alone — the LIBERA FX tool does not have to be installed.
- **A World Field demo scene** in every engine: several effects interacting through World Fields (wind pushing other effects' smoke or sparks, a vortex pulling other particles), same layout in all three engines.
- Plugin `.lfxp` files are built from `.lfxproj` sources in the repository by a script, never by hand. Unreal assets are saved by the oldest supported Unreal.
- Sample generators write `.lfxproj`; regenerate (`--write-authoring-samples`), never hand-edit or script-edit project files.
- Polished showcase effects need professional VFX artists; technical and feature demos are fine to build in-house.
- **`GpuCameraSnowFollow` stays a sample; `GpuCameraDustAhead` and `GpuGlowTrails` go** (#368; decided by the coordinator by recommendation while the user was away, shown to the user on 2026-12-23 without objection; not the user's words). A GPU twin of a CPU sample that the tests still need becomes a test graph.
- **A project checks its target renderers; what one of them cannot draw is grey** (user, 2026-12-23, #391): renderers are checked one by one below their engine; the list and what each can do come from the engine's definition, and an own engine uses the same form; a node is grey when any checked renderer cannot draw it, never hidden, and every node that contains it is grey too; the log is only the second place. Where a quality level, a platform or a fallback changes the renderer, the author checks every renderer that may occur; the editor has no special case for quality. *Why:* the author saw such a gap only in the game, and nobody reads logs. Design: `docs/design/target-renderers.md`.
- **Feature Level 1 to 3 groups renderers; nodes and effects never name one** (user, 2026-12-23, #391): each renderer has LIBERA FX's own Feature Level (1 minimal, 2 reduced, 3 full; higher means more) in its engine definition, and the project can choose another. The Quality and LOD table gets at most three columns by it, and an effect saves levels, never renderer ids. Grey still goes by features, because renderers are not strictly ordered. The settings and docs say that it is not the engine's feature level; in code it is `LiberaFeatureLevel`. *Why:* one column per renderer made the table far too wide, and an engine that nobody here knows must work without touching nodes or effects.
- **A draw can be off for a renderer, and every plugin states its renderers** (user, 2026-12-23, #391): the Quality and LOD table gets one column per checked renderer; a row draws when its tier and the renderer in use are both on, all on by default, and a row that is off for a renderer is not grey for it. An engine definition must list its renderers, and a plugin must report the one in use. Fluids and Post Process Screens get a row too. No code may expect a renderer called Deferred or Forward: an engine of one's own may have taken it out; its docs start from these two, and Forward+ counts as Forward. A changed Unreal, Unity or Godot uses the bundled definition and leaves unchecked what it took out; there is no file for differences, because hardly anybody adds a renderer. *Why:* on some platforms only Forward was available, and what an effect may read there differs; forward and deferred are a standard choice today, like quality.

## Documentation site

- **The engine plugins are reference implementations** (user, 2026-12-22, #366): Core is the product, and Unreal, Unity and Godot show how an engine uses it. Their folder is to be called `Plugins`, not `Integrations` (*why:* "integration" sounds as if Libera had to be built into the engine). A studio may write its own; keep `docs/site/custom-engine.md` equal in rank to the three.
- **Pages publishes two versions** (#288, 2026-12-17): the root is built from the latest release tag; `/dev/` is built from `main` with an "unreleased" banner on every page. Docs still change in the same commit as the code (`liberafx-docs-sync`); they appear under `/dev/` at once and at the root when a release is tagged. Do not move docs to a separate branch. *Why:* the root must match what users downloaded, while the user and people building from source review `/dev/`.
- The top page holds only the download line, the hero and the card grids (`liberafx-docs-sync` §3).
- Engine comparison results stay local, not in the public docs (2026-12-16).
