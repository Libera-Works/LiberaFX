---
name: liberafx-cross-engine-feature
description: Deliver a LIBERA FX node or runtime feature from node definition through editor, compiler, package, C++ Core and the Unreal, Godot and Unity glue, with fixtures, docs and a clean commit.
---

# LIBERA FX cross-engine feature delivery

Check the design against `liberafx-new-feature` first (pillars stay independent and connect only through data). Agree on the design with the user first, and record the decisions in the relevant `docs/design/*.md`. Then work through the layers in this order and keep each layer's tests green before moving on.

## Before you start: split Core's meaning from the engines' execution (decided 2026-12-11)

Before writing code, write down in the feature's `docs/design/*.md` which part Core guarantees and which part each engine carries out:

- **Core guarantees the meaning.** The data model, the package fields and how they are read and checked, the rules and formulas, and the CPU and GPU behaviour, including edge cases (non-finite values, dead or unborn partners, empty inputs, substeps). CPU and GPU must give the same result for the same input; add a CPU/GPU comparison test, not only per-path tests.
- **Engines carry out the execution.** Resolving resources (meshes, materials, textures), uploading GPU data and issuing dispatches, timing inside the engine's frame, object lifecycles, and the editor/runtime boundary of that engine.
- **Lift shared logic into Core when it appears.** You do not have to abstract everything up front. When the same rule shows up in two adapters (or an adapter starts interpreting package data), move it into Core (C++ and C ABI) before the next feature builds on it.
- **Fix drift before adding.** When a review or test finds CPU/GPU or engine-to-engine drift, fixing it comes before the next feature in that area.

## 0. Engine targets (decided policy)

Every feature must work on each target below. Record new per-engine decisions in this section, with the date; it is the single place for them.

- **Unity** (decided 2026-12-10).
  - Unity 6.3 LTS: support both the built-in render pipeline and URP fully. LTS projects still use both.
  - Unity 7.0: URP is the main pipeline. The built-in pipeline runs there only through `-enable-builtin-rp-fallback`, so do not design for it first.
  - HDRP is out of scope for every version. Say so in the docs; do not half-support it.
  - A feature that draws or composites needs a built-in path and a URP path (for example a camera command buffer and a `ScriptableRendererFeature`), each verified in its own project. Verification on built-in alone does not cover URP.
  - Everyday tests run on Unity 6.3 LTS (7.0 is still an alpha, so its own bugs would hide ours); Unity 7.0 runs in the pre-release run with every supported version (#246, 2026-12-16; see *Engine versions* in `liberafx-local-test-suites`). Release packages are built per version (6.3 and 7.0).
- **Unreal.** Support the latest two engine versions, rolling (decided 2026-12-12): currently UE 5.8 and 5.9. Develop and test on the newest (5.9); the older one (5.8) runs the full local tests and is packaged at release time only (`-AllEngineVersions`, #246). When a new version ships, drop the oldest (5.10 out → 5.9 + 5.10). Dropping a version means it is no longer built, tested or packaged; existing version guards for it (`UE_VERSION_OLDER_THAN`, `ENGINE_MINOR_VERSION` checks) stay, so users on the older engine can try it at their own risk. Do not add new code paths for unsupported versions, and remove an old guard only when it gets in the way of a change.
- **Godot.** Godot 4.7 (`compatibility_minimum = "4.7"`), tested on the latest stable release (currently 4.8; local executable `G:\Godot\4.8\Godot_v4.8-stable_win64_console.exe`, 4.7.2 stays at `G:\Godot\4.7.2\`). Raise the minimum only when a needed API requires it. One extension build (API 4.7) runs on every Godot from 4.7 on; it is not built per Godot version. Everyday tests run on 4.8, the pre-release run also on 4.7.2 (`-AllEngineVersions`, #246). Known Godot bug (#243, 2026-12-16): on a project with no `.godot` folder, the first `--headless --import` / `--editor --quit` that loads any class-registering GDExtension crashes while quitting (0xC0000005). It reproduces on Godot 4.4.1 to 4.8 with released godot-cpp too (upstream godotengine/godot#123511, closed without a fix). Workaround: write `.godot/extension_list.cfg` before the first import; documented in `docs/site/troubleshooting.md#godot-first-import` and `engine-integration.md#known-engine-bugs`. Target both the Forward+ and Mobile renderers. When a feature cannot run on one of them (for example Post Process needs storage access to the scene colour, which Mobile lacks), skip it there with a warning and record it in `docs/site/engine-differences.md`.

## 1. Definition and editor

- **Node data.** Nodes are data: `Assets/Nodes/<Node>.json` (typeId, ports, settings, `enabledWhen`) plus the built-in id list.
  - Renderer card names and eligibility come from the JSON `rendererCards` (`cpuParticle` / `gpuParticle` / `directDraw`).
  - Never use a C# switch on type names: projects must be able to add renderers without changing the tool.
- **Rendering rules.**
  - Every renderer has a Render Graph contract; engines only write glue.
  - Textures reach renderers only through materials.
  - Per-instance colour goes to materials as custom data: Unreal PerInstanceCustomData 0-3, Godot `INSTANCE_CUSTOM`, Unity `_LiberaCustomData`.
- **Lowering.** Compound nodes lower into existing primitives in `Models/Graph/*Schema.cs` before compilation. For example, Direct Draw becomes a one-particle CPU particle. Lowering keeps engines unchanged where possible.
- **Editor rules.** Editor view-model rules (what can be added where) read the same definition data. Add a small VM test for any rule a user can hit from the UI.

## 2. Compiler and package

- **Prerelease policy.** The tool version is the runtime version: no `_vN` names and no readers for old formats. Change the format and regenerate samples (`Assets/Samples/*.lfxproj`) instead.
- **Fixtures.** Add or extend a `Tests/` fixture writer (`--<feature>-fixture(s) <dir>`) that compiles a small graph and asserts the package shape. For example, every procedural model has its procedural resources, and generated textures carry the draw node id. Engine tests consume only these fixtures.
- **Package fields.** When a package gains a field the engines read, check every consumer path in the same change: CPU particle renders, GPU programs and live-restart validation.

## 3. C++ Core

- **Shared code.** Runtime logic shared by engines lives in `Runtime/Core` and `Runtime/include/liberafx`.
- **Unreal wrapper.** Every new Core `.cpp` needs an Unreal wrapper `LiberaRuntimeCore/Private/LbUnreal<Name>.cpp` that does `#include "<Name>.cpp"`. The packaging gate (`Verify-UnrealPluginPackaging.ps1`) fails without it.
- **Native tests.** Add or extend a ctest under `Runtime/tests`. Header-only host helpers (for example `host/LbLivePackage.h`) are covered there too. Check with `LIBERAFX_CHECK(...)` (`Runtime/tests/TestCheck.h`), not `assert`, which Release (`NDEBUG`) compiles out together with the calls inside it.
- **Shaders.** Go through `liberafx-shader-sdk`.
- **Header constants.** A namespace-scope constant or variable in any C++ header (Core or engine glue) carries the `kLb` prefix (`kLbSortStackMetres`, `kLbGameView`); bare names such as `epsilon` collide with engine and game code. Generated headers get it from their generator (Shader SDK backends, `Tools/Write-LimitsHeader.py`). Function-local constants and class members are exempt.

## 4. Engine glue (Unreal first)

- **Order.** Unreal, then Godot, then Unity. Each engine needs a test that uses the shared fixtures:
  - Unreal: `Libera.*` automation.
  - Godot: `Runtime/Integrations/Godot/Tests/*_smoke.gd`.
  - Unity: `LiberaFx.Unity.Editor.*Verification.Run`.
- **Geometry checks.**
  - Watch the coordinate conventions: Draw Matrix rows are column-vector with the translation in w.
  - Fixtures authored in host units with Z up need `EffectAxes = (1,2,3)` and `HostUnitsPerMetre = 1`.
  - Fixed-up ribbons lie in the XZ plane, so test cameras must look down.
- **Look at pixels, not only placement.** A placed engine object can still draw nothing (#175, `docs/design/visual-checks.md`):
  - Unity: URP skips a DecalProjector whose GameObject has `HideFlags.DontSaveInEditor`; pooled play-mode objects use `DontSaveInBuild | NotEditable`.
  - Unity URP: `_CameraDepthTexture` is not bound yet at `beginCameraRendering`; read the camera's Depth Texture setting instead.
  - Unity pixel checks set URP up as a user would (`LiberaVisualScene`: saved URP asset + renderer with the feature as a sub-asset), not a pipeline built in memory.
- **Engine importers never search (#244, 2026-12-16).** An importer or runtime finds LIBERA FX data by an explicit link or a key index, never by scanning project assets on each import: projects with hundreds of thousands of assets must import as fast as small ones. Shared Point Sets come in as `.lfxpts` (or with their effect in a `.lfxbundle`) and are linked in the engine by shape fit (output name, point kind, built-in columns), not by path or search. Add a scale test (about 1000 dummy assets) when an importer looks anything up.
- **Generated Unreal assets.** For shipped materials and functions created by code, generate stable expression ids and verify a saved and reloaded copy (see `liberafx-local-test-suites`).
- **Parity.** Record each engine's state in `docs/ENGINE_PARITY_MATRIX.md`. In the user docs, an engine that is missing, unverified or limited goes only in `docs/site/engine-differences.md` (EN + JA) per `.agents/skills/liberafx-engine-differences/SKILL.md`; when all three engines work, write nothing. Do not claim an engine you did not run.

## 5. Finish

- **Tests.**
  - Run the affected .NET suites, then the full set (`liberafx-local-test-suites`).
  - Rebuild the engines and run their full automation.
  - Report anything still failing.
- **Feature graph.** Add the feature to `Tools/test-features.json`, or extend the feature it belongs to: its files in every layer, the features it depends on, every new test (.NET switch, ctest, Unreal test path, Godot smoke, Unity method) and one or two smoke tests per kind. List the .NET switches that drive its editor views in `ui` (and a `views[]` entry for a view they do not cover), and map new `Assets/Translations` prefixes in `translations`; `pwsh Tools/Select-Tests.ps1 -Check` must pass. Then run `python Tools/Write-FeatureGraph.py`. A feature is not done until its tests are registered there.
- **Docs.** Update the user docs (EN and JA) and the design doc's progress section.
- **Commit.**
  - Stage explicitly, by pathspec.
  - Never stage the drag-validation captures under `Tests/build/gpu-drag-validation/`, and do not add new `*.meta` files.
  - Use `git rm` for deletions, and check `git diff --cached --name-only` before committing.
- **Message and push.** End the commit message with the session's attribution lines. Push to `main` only when the user has allowed it.
