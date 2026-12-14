---
name: liberafx-local-test-suites
description: Build and run LIBERA FX's local verification end to end: .NET smoke suites, native ctest, compiler fixtures, and the Unreal, Unity and Godot automation that consumes them. Also covers the usual false failures and how to diagnose them.
---

# LIBERA FX local test suites

Check what the session is authorized to do before building or launching an engine:
- .NET and native tests are always fine.
- Unreal, Unity and Godot builds and runs need the user's go-ahead.

Use isolated projects under the test workspace **`G:\libera_agent_test_work_space`** (decided 2026-12-12): engine project copies, builds, fixtures, data roots, logs, benchmark results and build temp folders all go there, never on drive C (C is nearly full). Keep paths short inside it (for example `G:\libera_agent_test_work_space\a144\...`). Never touch the user's own project or editor data.

**Delegate test runs to a lighter model** (decided 2026-12-12, to save usage): when the work is running engine tests or test suites and summarising the results — Unreal, Unity and Godot automation, full .NET or ctest passes, fixture regeneration, benchmark sweeps — hand it to a sub-agent on a lighter, cheaper model than the one doing the design and implementation. Give it the exact commands, paths, known-failure lists and what to report. Keep design, root-cause analysis of new failures and non-trivial fixes on the main model; if the light model finds a failure that is not on the known list, it reports it rather than attempting a deep fix.

## Pieces and order

1. **Native runtime.** The release build that only produces `liberafx_native.dll` has tests off. For ctest targets, configure `Runtime/` once with `-DLIBERAFX_BUILD_TESTS=ON -DLIBERAFX_RUNTIME_FIXTURE_ROOT=<regen-fixtures.sh output>`; without the fixture root the fixture-bound tests skip (exit 77). Example target: `liberafx_live_package_tests <fixtures>/live`.
   - Native tests check with `LIBERAFX_CHECK(...)` from `Runtime/tests/TestCheck.h`, never `assert`: a Release build defines `NDEBUG`, which drops `assert` and every call written inside it.
   - Run ctest in Debug as well as Release: MSVC Debug builds allocate an iterator-debug proxy for every new container, which breaks the zero-allocation and byte-bound checks when code builds or moves vectors per frame. Every `*_tests` executable links `Runtime/tests/TestNoErrorDialogs.cpp`, so a failing Debug test prints its check and exits 3 rather than waiting on an `abort()` dialog. A test that sits at 0 % CPU until the ctest timeout is a dialog: look for a test executable linked without it.
   - A Debug `cmake --build --parallel` can rarely fail a test link with `LNK1235` (corrupt COFF symbol table) on `liberafx_runtime.lib` just after the lib is re-archived; nothing else writes that lib. Rebuild once; it links on the next pass.
2. **.NET test binary.**
   - Build with `dotnet build Tests/CommentImageSmokeTests.csproj -c Release -o <bin>`.
   - Run with `<bin>/CommentImageSmokeTests.exe --<switch> [args]`. Each switch is one suite; list them with `grep -o '"--[a-z0-9-]*"' Tests/Program.cs`.
   - A switch the program does not know, or one given without the arguments it needs, exits 1 with `Unknown switch or missing arguments`. Until 2026-12-14 it silently ran the editor checks instead and passed. The editor checks (comment images, group library, node catalog, preview protocol, timeline and more) run with no arguments or with `--editor-checks`.
   - Rebuild the binary after every C# change. A stale binary is the most common reason a fix seems not to work.
3. **Environment.**
   - `LIBERAFX_DATA_ROOT`: an isolated absolute folder.
   - `LIBERAFX_PREVIEW_LOOPBACK_ONLY=1`: the preview listener binds 127.0.0.1 and ::1 only, so Windows never asks to allow a test build through the firewall (a build in a new folder is a new app to the firewall). `CommentImageSmokeTests` sets it itself; set it for anything else that starts the editor in a test. The editor without it listens on every network so engines on other computers can preview.
   - `LIBERAFX_PREVIEW_NATIVE_LIBRARY` and `LIBERAFX_NATIVE_TEST_LIBRARY`: a freshly built `liberafx_native.dll`. The copy under `Tests/bin` goes stale.
4. **Fixtures.**
   - Engine tests consume fixtures produced by the compiler.
   - Regenerate them after any compiler, package or schema change: `scripts/regen-fixtures.sh <out>`.
     - It also writes the native ctest folders (`batch`, `fallback`, `int32`, `debugger`, `render-graph`) the way `.github/workflows/build.yml` does, so `<out>` is the ctest fixture root.
     - Every step's full output is in `<out>/_logs`. The script exits 1 and lists the failed steps when any generator, the converter or another tool fails; never use a partial folder.
   - A package format change (for example a new scope table) also breaks:
     - the hand-built packages in native tests (`CpuParticleTests.cpp` and `ScopedTerminationTests.cpp` append the scope tables and trim them with `resize(size() - N)`);
     - the hand-saved Unreal demo map (`/Game/LiberaFxModelDrawSample`). Move the old saved assets aside, then re-save them by running `Libera.Editor.ModelDraw.CubePackage` with `-Extra "-LiberaModelDrawSaveDemo"`. `Libera.Editor.ModelDraw.SavedScenePlay` does not read that demo: it saves its own scene from the current `model-draw` fixture into `/Game/LiberaTestSavedScene`, unloads it and reloads the map from disk before Play, so it follows format changes by itself.
   - A staged Unity project with a broken URP package cache fails URP checks with BlueNoise "Incorrect path". Stage into a fresh project instead of debugging the runtime.
   - Fixtures from older commits fail with misleading errors, such as "GPU particle delivery is missing" or "lost its procedural scope".
5. **Engines.** Rebuild the engine plugin and run its automation against those fixtures (see below). Run UE first; Godot and Unity use the same fixture folders.

`scripts/run-dotnet-suites.sh <results> [--switch ...]` runs the .NET switches (all of them, except the fixture writers and the engine-bound ones, when none are given) and writes a summary of exit codes.
- Suites run in parallel: `LIBERAFX_DOTNET_JOBS` (default 8; 1 runs them one at a time). A suite that fails in parallel runs again alone at the end. If it passes alone, the summary marks it `parallel-only`: two suites clash (a pipe name, a shared file) or the suite depends on timing or window focus. Fix it; do not count it as a pass.
- Switches that take arguments get them from `suite_args` in the script: documentation captures, fixture writers and the live-game suites write into `<results>/data/<suite>/output`, `--extension-host` loads the `Samples/Extensions.AddComment` build the script makes first, and `--language-startup` runs once per startup fixture (`ja`, `invalid`, `unsupported`, `save-failure`). A new switch with arguments needs a line there.
- Order and time (#176): the slowest suites start first, from `scripts/dotnet-suite-times.txt` (seconds and switch per line; a switch missing there counts as slow). Each run writes `<results>/times.txt` in the same format: copy it over the checked-in file when the suite times have shifted a lot. `--shader-sdk` runs from the built test binary alongside the other suites (it compiles its HLSL outputs on its own threads). With 8 jobs the whole set takes about 2 minutes; 12 or 16 jobs were slower on the 16-core machine (more CPU time for the same work), so keep the default.
- `--all-documentation` is not in the set: it runs the seven documentation captures a second time. The script checks what it added instead: no screenshot name is written by two captures (`--documentation-names` in the summary). Use `--all-documentation <newdir>` when you want every screenshot in one folder.
- Known parallel pitfalls, fixed 2026-12-14: a light-dismiss popup (the quick node search) closes when another suite's window takes the activation, so a check on an open popup turns off light dismiss; a test double that replaces a file the editor may be reading retries the move, because Windows refuses to replace an open file. Keyboard focus no longer follows the OS activation in the test process: `Tests/InProcessInput.HoldFocusAcrossActivation` (installed in `Main`) gives the focus back to an element that lost it to nothing while its window was not active, so a suite that clicks a text box and types into it does not depend on which suite's window is in front.

Three false failures it avoids:
- Some suites create projects and collide in a shared data root ("Project names must be unique"). Give each suite its own data root.
- `--sequence` needs `LIBERAFX_NATIVE_TEST_LIBRARY`.
- `--shader-sdk` looks for `LiberaFx.slnx` from the working directory, then above its output: run the built binary from the repository root (the script does).
- No suite moves the OS cursor. `--standard-modules-ui` drives the catalog row with in-process Avalonia pointer events (`NodeCatalogView.DragStarter` captures the `DataTransfer`) and raises DragOver/Drop on the editor; every other real-window suite raises Avalonia pointer, key and text events in process (`Tests/InProcessInput.cs`); none posts window messages either. Moving the mouse or covering the window does not fail them. Do not add `SetCursorPos`, `mouse_event` or `SendInput` to a test.

## Past assets (#117)

`Tests/PastAssets/<Name>/` holds frozen projects (every bundled sample plus hand-built feature documents), each with `asset.json` and `expected.json`. Design: `docs/design/past-assets.md`.
- **Run**: `<bin>/CommentImageSmokeTests.exe --past-assets [folder]` with `LIBERAFX_DATA_ROOT` and a fresh `LIBERAFX_PREVIEW_NATIVE_LIBRARY`. It loads, compiles and plays each from zero with 1/60 s steps, then compares counts and position summaries at 0.5/1/2/3 s. A few seconds; part of the normal .NET run.
- **Mismatch**: it prints one `~ / - / +` line per difference and writes `$LIBERAFX_DATA_ROOT/past-assets/<Name>.actual.json`. A difference in an asset your change was not about is a regression.
- **Update** (intended behaviour changes only, say why in the commit): `--past-assets-update [folder]` rewrites only `expected.json`. Load problems and compile failures are never recorded. `info` (package size, SHA-256) is printed but not compared.
- **Add**: `--past-assets-freeze <repo>/Tests/PastAssets <repo>/Assets/Samples <commit>` freezes new samples and the hand-built documents of `Tests/PastAssetFreeze.cs`, never overwriting a folder; then run the update switch and commit all three files. Never edit or re-save a frozen `.lfxproj`.

## Test impact selection

The full pass takes tens of minutes. During development, run only the suites a change needs:
- `pwsh Tools/Select-Tests.ps1` lists them. It reads `git diff --name-only origin/main...HEAD` plus staged, unstaged and untracked files, then prints the suites grouped by tier with the paths that selected them.
  - `-Base <ref>` changes the base. `-Paths a,b` checks a hypothetical change. `-ShowCommands` prints the exact commands.
- `-Run` runs them in tier order: L0 .NET, Docs, L1 ctest, L2 fixtures/packaging, L3 engines. It stops at the first failure.
  - Suites marked `"parallel": true` in `test-impact.json` (`packaging-verify`, `unreal`, `godot`, `unity`) run side by side once every other suite has passed. Each runs in a child `Select-Tests -OnlySuite <suite>` with its log in `<work>/logs/<suite>.log`, and each engine takes only its own lock. The parent does their shared setup (`dotnet-bin`, `native-build`) once first, so two children never build one folder. `-SerialEngines` runs them one by one in tier order instead.
  - Timing: the summary shows each suite's seconds and its seconds spent waiting for engine locks (`LockWait`), and `<work>/test-timing.json` records them with the wall time and commit. Each child also writes `test-timing-<suite>.json`.
  - `packaging-verify` is selected only by packaging inputs: Core, `Runtime/include`, engine descriptors (`.uplugin`, `.Build.cs`, `package.json`, `.gdextension` and so on), `SDK/**`, the export and packaging tooling. Compiler, node-definition and shader-module changes no longer select it (group `@allButPackaging`). Its Unreal step is a dry run and takes no lock.
  - The work folder defaults to `G:\libera_agent_test_work_space\select-<checkout hash>`, one per checkout and reused by every run there, so the test binary, `liberafx_native` and the fixtures build incrementally (a fresh folder costs 100-180 s of setup). `-FreshWorkRoot` uses an empty `select-<time>-<pid>` folder instead, `-WorkRoot` names one.
  - One `-Run` at a time per checkout and per work folder: the run takes a `build-<hash>` lock (`Tools/EngineLock.psm1`) for each. The .NET builds of one checkout share its `obj` folders and `Runtime/build-native` (`LiberaFx.csproj` builds `liberafx_native` there on every build), and two CMake builds of one build folder at once fail with `Cannot restore timestamp ... generate.stamp: access denied`, leaving targets unbuilt. Runs in different worktrees still run side by side. Do not start a second `cmake --build` or `dotnet build` of the same checkout or build folder by hand while one runs, Debug and Release included.
  - Engine suites are always listed, but they only run with `-IncludeEngines`. Pass it only when the user has allowed engine builds and launches. `-Engines Unreal,Godot` narrows the list, and `-Engines None` drops engines.
  - An engine suite pulls in fixture regeneration. `-Fixtures <dir>` reuses fixtures from this commit, unless the change itself needs new fixtures.
  - Engine runs need `-UnrealProject`, `-GodotExe`/`-GodotBuildDir` or `-UnityExe`/`-UnityProject`. The script checks for them before it starts.
  - Godot smokes and Unity verifications run through `scripts/run-godot-smokes.ps1` and `scripts/run-unity-verifications.ps1`, limited to the tests the feature graph selected.
  - A fresh Godot build folder finds godot-cpp by itself: `-DGODOT_CPP_DIR`, else the `GODOT_CPP_DIR` environment variable, else `<repository>/.ci/godot-cpp` (where CI checks it out). CMake caches the path it found; with none it stops and names the places it looked.
  - The Godot suite configures its build with `-DLIBERAFX_GODOT_TEST_HOOKS=ON`: smokes marked `testHooks` in `smokes.json` call hook methods. Without the hooks they used to stall until the timeout. Godot does not exit after a GDScript error, so the runner now stops a smoke as soon as `SCRIPT ERROR` appears in its `.log.err` and reports `script error`.
- The feature graph `Tools/test-features.json` narrows the tests inside the selected suites.
  - Each feature lists its files, the features it depends on, its tests per kind (.NET switches, ctest names, Unreal test paths, Godot smokes, Unity methods), a small `smoke` subset and its `ui` tests (the .NET switches that drive its views; a subset of `tests.dotnet`).
  - **Every changed file has a layer** (`layers` in the JSON), and the layer decides how far the change spreads:
    - `ui` (`Views/**`, `*.axaml`, `Assets/Translations/**`): only the UI tests that drive that view. Resolution order: `sharedStyles` (`EditorChrome.axaml`, `App.axaml`: four representative suites), the per-view map `views[]`, the translation prefix (`translations`: `Assets/Translations/<Prefix>.*.json` to a feature), then the `ui` list of the feature that owns the file. No ctest, no engine tests, no dependents, whatever else is in the change.
    - `editor` (`ViewModels/**`): the .NET tests of the owning features and the .NET smoke tests of their dependents; no ctest or engine tests.
    - compiler and runtime (everything else, including `Models/**`, `Services/**`, `Assets/Nodes/**`, `Runtime/**`, `Tests/**`): all tests of the owning features, and the smoke tests of every feature that depends on them. Same as before the layers existed.
  - Test layers: ui = `ui`, logic = the other `tests.dotnet`, native = `ctest`, engine = `unreal`/`godot`/`unity`. A view no test constructs is marked `"driven": false` in `views[]` with the closest tests; the dry run and `-Check` list those views.
  - A code file in no feature is warned by name (`UNASSIGNED: ...`). A non-ui file then runs every test of the kinds it selects (fail safe); a ui file runs the shared-style suites. Add the file to a feature (or the translation prefix to `translations`) instead of living with that. `pwsh Tools/Select-Tests.ps1 -Check` lists every tracked file of the required areas (`ownership.required`: Views, ViewModels, Models, Services, Translations, node definitions, and since #159 also `Runtime/**`, the Shader SDK, `Gpu/**`, `SDK/**` and the converter) that no feature owns and exits 1; it is meant for CI. A file every feature shares (the C ABI interop files, draw description, frame inputs, JSON, the native test harness headers, engine plugin manifests and build files) goes into `ownership.everything` instead: it runs every test on purpose, and the dry run says so (`is shared by every feature`) rather than `is in no feature`. An engine glue file that serves one feature goes into that feature.
  - The dry run prints, per layer and rule, the files that selected each test (`why each test`), and every suite's `because` line carries the layer (`[ui]`, `[editor]`, `[compiler]`, `[runtime]`).
  - A new view or window: add its file to a feature, and when no feature `ui` test drives it, add a `views[]` entry (`tests` = the suites that construct it, or the closest ones with `driven: false`). A new translation prefix goes into `translations`.
  - The selected tests reach the runners as `{dotnetSwitches...}`, `{ctestRegex}`, `{ueFilter}` (joined with `+`), `{godotSmokes}` and `{unityMethods}`.
  - `python Tools/Write-FeatureGraph.py` draws the graph into `docs/design/feature-graph.md` (layers, per-feature test layers, the view map, translation prefixes); the docs checks fail when the page is out of date or the data is inconsistent (a `ui` test not in `tests.dotnet`, an unknown switch in `views`, a translation prefix without a feature).
  - Release runs and `-All` still run every test.
- The map is `Tools/test-impact.json`, with globs per area mapped to suites.
  - Shared areas select everything: Runtime/Core, Runtime/include, the Shader SDK, compiler/package/format writers, and Assets/Nodes.
  - A change to one engine's glue selects only that engine, plus the Shader SDK drift check when the change touches generated shader outputs.
  - Docs-only changes select only the docs checks.
  - Views, ViewModels and translations select the .NET suite (and the docs pages for translations); the feature graph then narrows it by layer as above.
  - A path that no rule maps selects everything. When that happens, add a rule rather than ignoring it.
- Selection is for development only. A release, or any change to shared Core, the Shader SDK or a format, still gets the full pass (`-All`, which the shared-area rules already select).

## Unreal

- **Engine.** Develop and test on UE 5.9 (`C:\Program Files\Epic Games\UE_5.9`, the default of `scripts/run-ue-tests.ps1` and `Tools/Select-Tests.ps1`); UE 5.8 is compile-checked before a release (`liberafx-cross-engine-feature` §0).
- **Project.** Use an isolated copy of the test project in the workspace (for example `G:\libera_agent_test_work_space\ue59\p\MyProject28`, `EngineAssociation` `5.9`), never the user's own project. Its `Plugins/LiberaRuntimeForUnreal` is a junction to the plugin of the checkout or worktree under test, and that plugin folder holds the gitignored `.libera-core-source-path` (the checkout's `Runtime` folder). Junction `Tools/Benchmarks/Unreal/LiberaEngineComparison` there too when the change touches it.
  - Builds of two engine versions share the plugin's `Binaries` and `Intermediate` through the junction. For the UE 5.8 compile check use a second project with a copy of the plugin, not the same junction.
- **Build and run.**
  - Build with `Engine/Build/BatchFiles/Build.bat <Project>Editor Win64 Development -Project=<uproject> -WaitMutex -WarningsAsErrors`. Set `TEMP`/`TMP` and `UE-LocalDataCachePath` (local DDC and Zen data) to folders in the workspace first, so nothing lands on drive C.
  - Then run `scripts/run-ue-tests.ps1`. It runs `RunTests <filter>` and passes the whole fixture argument map.
  - `cl : Command line error D8000` on every file: UE 5.9 puts the user-wide `PCHMemoryAllocationFactor` (`/Zm`, from `%APPDATA%\Unreal Engine\UnrealBuildTool\BuildConfiguration.xml`) into the shared response file, which MSVC rejects. Set `WindowsPlatform.PCHMemoryAllocationFactor = 0;` in the test project's `*.Target.cs` files rather than editing the user's configuration.
- **Arguments.**
  - `FParse::Value` takes the first match, so a later duplicate argument does not override a mapped one.
  - `Libera.Editor.DebugDraw.LiveDisconnect` reads text-preview.lfxp from `-LiberaDebugTextFixture=`; EngineAssetPreview reads engine-preview.lfxp from `-LiberaDebugFixture=`. Pass both, and one full run covers both tests.
  - The live-session test needs its `-LiberaLiveSessionRoot` folder to exist. The script creates it.
  - `Libera.Editor.Resources.Identity` needs a Ready project identity. The script passes `-LiberaResourceProject=<project>` with `-LiberaInitializeResourceProject`, the explicit decision for the dedicated verification copy: the test registers an unregistered project and keeps the identity of a copied one (`CloneDecisionRequired`, no `Saved/LiberaFxProjectIdentity.marker`). The adapter itself never picks a clone policy.
- **Filter.** The default is `StartsWith:Libera` (Unreal adds the dot: every `Libera.*` test). A plain filter is a case-insensitive substring match, so a bare `Libera` also ran engine tests whose names contain "deliberate" and the `LiberaComparison.*` benchmarks.
- **Benchmarks are not in the automatic run.** `LiberaComparison.*` (`Tools/Benchmarks/Unreal/LiberaEngineComparison`, junctioned in only for benchmark work) are manual measurements, not correctness tests: `Niagara.CreateAssets` writes Niagara systems into the project from `-LiberaComparisonSpawnRates`, `Fountain.Timing`/`Lifecycle`/`Instances` time the two runtimes on an idle machine and write CSVs, and `Fountain.Capture` writes a side-by-side picture to look at. Run them by name with `-Filter LiberaComparison.<group>` and their arguments (`docs/design/vm-typed-values.md`, Engine comparison).
- **Frame stepping.** Step frames as Tick → `OnWorldPostActorTick.Broadcast` → `FlushRenderingCommands`. GPU frames are staged and only issued later.
- **Visual checks.**
  - Use a real RHI (`-d3d12` or `-d3d11`) for anything visual, never NullRHI.
  - Save the captures and look at them.
  - A black capture of a batch that looks correct usually means a material or shader problem, not geometry.
- **Generated shipped assets** (`Content/Materials/M_Libera*`, `MF_Libera*`, `M_Procedural_*`).
  - To regenerate them, delete the files and run once.
  - Then run a second time: freshly generated assets can pass while their saved copies are broken.
  - Known case: a generated `UMaterialFunction` input or output without `ConditionallyGenerateId(true)` loses every link when it is loaded.
- **PowerShell 7 quoting.** PowerShell 7 doubles embedded quotes in native arguments. Launch `UnrealEditor-Cmd.exe` with `Start-Process -ArgumentList (<args> -join " ")`.

## Godot

- **Build.** Run `cmake --build <godot-build-dir> --config Release` for `Runtime/Integrations/Godot`.
- **Scripted runs.** `scripts/run-godot-smokes.ps1 -GodotExe <console exe> -BuildDir <build dir> -Fixtures <regen output> -Output <work> [-Smokes a,b] [-Renderers mobile]` stages a fresh project (GDExtension, addon scripts and shaders, every smoke), imports it once, then runs each smoke with the fixtures, renderers, window mode and environment that `Runtime/Integrations/Godot/Tests/smokes.json` lists for it. Exit code 0 when all pass; logs per smoke and renderer under `<work>/logs`.
  - Smokes with a `driver` in `smokes.json` (`breakpoint_smoke`, `godot_wss_editor_send_smoke`) are started by the editor test binary (`CommentImageSmokeTests.exe --godot-breakpoint` / `--godot-package-preview`), which plays the editor's side (execution debugger, PreviewHost) and starts Godot headless itself; they report as renderer `driver`. `-TestBin <folder>` names the binary's folder; when the exe is missing there (default `<work>/testbin`) the runner builds it before taking the engine lock. Each driver gets its own `LIBERAFX_DATA_ROOT` and `TEMP` under `<work>`. No smoke is skipped.
  - A new smoke needs an entry in `smokes.json` (fixture files from the regen output, renderers, `window`, env) and a line in `Tools/test-features.json`.
- **Staging by hand.** Stage a project that contains the GDExtension. Copy the smokes from `Runtime/Integrations/Godot/Tests/*.gd` fresh each time, because staged copies go stale.
- **Running.**
  - Use the console Godot executable: `--rendering-method mobile --path <project> --script res://<smoke>.gd`.
  - GPU smokes need a real window, not `--headless`.
  - For render changes, check both Mobile and Forward+.
- **API details.**
  - Push-constant sizes must match exactly: RD validates them against reflection.
  - Check `texture_is_valid` instead of the stored RID.

## Unity

- **Staging.**
  - Copy the package into an isolated project with PowerShell `robocopy` (`scripts/stage-unity.ps1`). Git Bash mangles `/E /XF`.
  - Copy the tracked `*.meta` files, which carry fixed GUIDs.
  - Never copy `Tests/bin` or `Tests/obj`; they cause duplicate AssemblyInfo errors (CS0579).
  - `stage-unity.ps1` also adds the packages the verifications need to `Packages/manifest.json` when missing: `com.unity.splines` 2.9.2 (ships with the 6.3 and 7.0 editors), without which the Engine Spline Point Set code is compiled out and `LiberaPointSetEngineSplineVerification` fails.
- **Scripted runs.** After staging, `scripts/run-unity-verifications.ps1 -UnityExe <Unity.exe> -UnityProject <project> -Fixtures <regen output> -Output <work> [-Methods a,b] [-TestBin <dir>] [-Workers N] [-WarmupTimeoutSeconds N] [-NoWarmup]` runs each verification in `Runtime/Integrations/Unity/Editor/Tests/verifications.json` in its own batch process with its fixture variables, adding `-enable-builtin-rp-fallback` to drawing ones on Unity 7000+. A new verification needs an entry there and a line in `Tools/test-features.json`.
  - **Shader warm-up.** Before the verifications the runner runs `LiberaFx.Unity.Editor.LiberaShaderWarmup.Run` (`Editor/Tests/LiberaShaderWarmup.cs`) once in the project, under its own limit (`-WarmupTimeoutSeconds`, default 7200, 0 = none): it compiles every kernel of every package compute shader one by one (`ComputeShader.IsSupported` compiles a missing kernel synchronously), then requests every pass of every package shader for each combination of its own local keywords (global ones such as XR stereo keywords are left out: their combinations took over an hour) in each instancing mode (none, `INSTANCING_ON`, `PROCEDURAL_INSTANCING_ON`, which the indirect and procedural draws use), plus the default variant of the shaders the package looks up with `Shader.Find`, with `ShaderUtil.CompilePass(..., forceSync: false)` (batch mode still compiles each at its request, one at a time), waits for `ShaderUtil.IsPassCompiled` on each (a pass that finishes nothing for 15 minutes is listed as `not compiled` and skipped), and exits cleanly so the Editor keeps the variants in `Library`. A new Library's first import also happens there. Why: the Editor compiles a compute kernel or shader pass when it is first used, the Fluid 2D/3D kernels take minutes of FXC each, so on a fresh project (empty Library) the first verification that dispatched them spent its own 600 s limit compiling (2026-12-14: `LiberaFluid2DVerification.Run`, `LiberaFxParticleSpriteCameraVerification`, `LiberaEffectNodeVerification` timed out, DirectModel took 504 s, Fluid 3D 533 s), and a run killed at its limit loses the kernel it was compiling, so the next run started that one again. The warm-up is the `(shader warm-up)` row of the results (its detail counts the kernels and passes; its log is `<work>/logs/_shader-warmup.log`, one `LIBERA-WARMUP` line per kernel and shader with its seconds) and is not recorded in the shard timings. Measured 2026-12-14 on a new project (Unity 6000.3, D3D11): the warm-up took 2677 s (first import about 5 min; compute kernels 1184 s, nearly all in Fluid 2D `ApplyForces` and `ShallowWater`, Fluid 3D `ApplyForces` and GPU particle `Simulate` at 3.5 to 6 min each; the 12 `Libera/Sprite` variants 1186 s), then all 91 verifications passed in 834 s with none over 200 s; the second run's warm-up took 4 s and the verifications 659 s. `-NoWarmup` skips it (only for a project you know is warm). A new compute shader or shader in the package is picked up automatically; a shader the code builds at run time or a keyword set from code that is not a local keyword of the shader is not, and must be added to `LiberaShaderWarmup`.
  - **Timeouts.** At a time limit the runner checks, before killing Unity, whether a `UnityShaderCompiler` under it is using CPU or the log ends in shader compiler output, and then reports `timeout while compiling shaders` instead of `timeout`: the warm-up missed a variant, so add it there rather than raising `timeoutSeconds`. A plain `timeout` is the verification itself.
  - **URP pixel checks.** `LiberaVisualDecalSoftVerification` and the pixel part of `LiberaGpuDecalVerification` need `com.unity.render-pipelines.universal` (17.3.0 on 6.3) in the staged project. Each saves its own URP asset under `Assets/LiberaFxVisualCheckUrp` and restores the project's pipeline on exit. Without URP, the GPU decal check only checks readbacks, and the visual check fails.
  - **Shards.** Off by default (`-Workers 1`): measured 2026-12-14, three shards took 1785 s against 733 s for one Unity, because each copy compiles the Fluid compute shader variants of whatever entries it gets (they are cached per project, and entries move between shards as timings change), three editors compiling at once even crashed the shader compiler (`Shader Compiler IPC Exception`), and cold variants time out (`LiberaFluidFieldVerification`, `LiberaFxParticleSpriteCameraVerification`). `-Workers N` (or `LIBERAFX_UNITY_WORKERS`) runs N Unity processes at once, each in its own copy of the staged project (`<work>/worker-<i>-project`; shard 0 uses the staged project), since one project opens in only one Unity. The copies stay in the reused work folder: Assets, Packages and ProjectSettings are mirrored from the staged project each run, and the Library is copied only into a new copy, so each copy keeps the shaders it compiled. Each shard runs the shader warm-up in its own copy first. Never seed a staged project with another project's Library: a stale artifact database makes imports fail with `Failed to add object of type LiberaFxSpawnableAsset`; delete that Library instead. An `after` entry stays with the entry it follows, and all `driver` entries share one shard. Shards are balanced by the seconds of earlier runs on this machine (`G:\libera_agent_test_work_space\.timings\unity-verifications.json`, or `LIBERAFX_TEST_TIMINGS`), which every run updates. Each shard's log is `<work>/worker-<i>.log` and its per-entry logs are under `<work>/worker-<i>/logs`. `-Workers 1` runs them one by one as before. A verification that only passes alone depends on another's leftovers in the project: fix it, don't lower the worker count.
  - `after: <method>`: a second step that runs right after that entry, in the same project (for example `VerifySavedScene` reloads the scene `RunBatch` saved). Selecting it also runs the first step.
  - `driver: <switch>`: the runner starts `CommentImageSmokeTests.exe <switch>` instead of Unity, and that binary starts Unity itself (`RunMappedPackageWssBatch` needs the live preview host of `--unity-mapped-package`). The binary comes from `-TestBin`, else the runner builds it into `<work>/bin` once.
  - No entry is skipped: an entry that cannot run in the normal pass is a failure to fix, not a `skip`.
- **Running by hand.**
  - Run `Unity.exe -batchmode -projectPath <proj> -force-d3d11 -logFile <log> -executeMethod LiberaFx.Unity.Editor.<Verification>.Run`. Exit code 0 means pass.
  - Fixture folders come in through `LIBERAFX_UNITY_*` environment variables, named in each verification class.
- **Pitfalls.**
  - Batchmode runs thousands of tiny frames. Set `Time.captureDeltaTime` when comparing numbers with UE or Godot.
  - D3D12 skips a draw when any declared SRV is unbound, so bind a stand-in.

## Reporting

- **Results.** Report pass and fail counts per engine. Name every failure that remains, with its cause or "not investigated".
- **Order of runs.** Rerun a fixed test alone first, then run the full suite again.
- **Temporary diagnostics.** Mark them (for example `// LIBERA-TEMP`) and grep for the marker before committing.

## Engine lock (one heavy engine job at a time)

Each engine has its own machine-wide lock (`Tools/EngineLock.psm1`): `unreal`, `unity`, `godot`. One job per engine runs at a time, and jobs on different engines run side by side. `run-ue-tests.ps1` and `Tools/Package-UnrealBinaryReleases.ps1` take `unreal`, `Tools/Build-UnrealBinaryPlugin.ps1` takes `unreal` except for `-DryRun` (it only stages files), `run-unity-verifications.ps1` takes `unity` and `run-godot-smokes.ps1` takes `godot`; each waits while another process holds it. Wrap any other engine build or launch (Build.bat, UnrealEditor-Cmd, Unity -batchmode, Godot, engine CMake builds) with `pwsh -File Tools/Invoke-WithEngineLock.ps1 -Engine <unreal|unity|godot> -Purpose '<what>' -Run '<command>'`. `-Status` shows the holder of every lock. A script started under the holder (for example a runner inside `Invoke-WithEngineLock.ps1`) that takes the same lock runs under it instead of waiting (the owner's PID is passed in `LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE>`), so wrapping a runner is harmless. Until every checkout has these scripts, a live lock named `engine` (the old single machine-wide lock) blocks all three. When `LIBERAFX_LOCK_WAIT_LOG` names a file, every lock taken appends `{engine, purpose, waitSeconds}` to it (Select-Tests uses this for `LockWait`). The lock file lives in `$env:LIBERAFX_LOCK_DIR`, else `G:\libera_agent_test_work_space\.locks`; a lock whose process has ended is removed automatically.
