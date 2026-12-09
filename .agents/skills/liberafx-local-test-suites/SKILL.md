---
name: liberafx-local-test-suites
description: Build and run LIBERA FX's local verification end to end: .NET smoke suites, native ctest, compiler fixtures, and the Unreal, Unity and Godot automation that consumes them. Also covers the usual false failures and how to diagnose them.
---

# LIBERA FX local test suites

Check what the session is authorized to do before building or launching an engine:
- .NET and native tests are always fine.
- Unreal, Unity and Godot builds and runs need the user's go-ahead.

Use isolated projects and short paths (for example `C:\lfx-tmp\...`). Never touch the user's own project or editor data.

## Pieces and order

1. **Native runtime.** The release build that only produces `liberafx_native.dll` has tests off. For ctest targets, configure `Runtime/` once with `-DLIBERAFX_BUILD_TESTS=ON`. Example target: `liberafx_live_package_tests <fixtures>/live`.
2. **.NET test binary.**
   - Build with `dotnet build Tests/CommentImageSmokeTests.csproj -c Release -o <bin>`.
   - Run with `<bin>/CommentImageSmokeTests.exe --<switch> [args]`. Each switch is one suite; list them with `grep -o '"--[a-z0-9-]*"' Tests/Program.cs`.
   - Rebuild the binary after every C# change. A stale binary is the most common reason a fix seems not to work.
3. **Environment.**
   - `LIBERAFX_DATA_ROOT`: an isolated absolute folder.
   - `LIBERAFX_PREVIEW_NATIVE_LIBRARY` and `LIBERAFX_NATIVE_TEST_LIBRARY`: a freshly built `liberafx_native.dll`. The copy under `Tests/bin` goes stale.
4. **Fixtures.**
   - Engine tests consume fixtures produced by the compiler.
   - Regenerate them after any compiler, package or schema change: `scripts/regen-fixtures.sh <out>`.
   - Fixtures from older commits fail with misleading errors, such as "GPU particle delivery is missing" or "lost its procedural scope".
5. **Engines.** Rebuild the engine plugin and run its automation against those fixtures (see below). Run UE first; Godot and Unity use the same fixture folders.

`scripts/run-dotnet-suites.sh <results>` runs every .NET switch except the fixture writers and the engine-bound ones, and writes a summary of exit codes. Three false failures it avoids:
- Some suites create projects and collide in a shared data root ("Project names must be unique"). Give each suite its own data root.
- `--sequence` needs `LIBERAFX_NATIVE_TEST_LIBRARY`.
- `--shader-sdk` must run through `dotnet run` from the repository, because it looks for `LiberaFx.slnx` above its output.

## Unreal

- **Project.** Use an isolated project (for example `MyProject28`) whose `Plugins/LiberaRuntimeForUnreal` is a junction to the repo plugin.
- **Build and run.**
  - Build with `Engine/Build/BatchFiles/Build.bat <Project>Editor Win64 Development -Project=<uproject> -WaitMutex`.
  - Then run `scripts/run-ue-tests.ps1`. It runs `RunTests <filter>` and passes the whole fixture argument map.
- **Arguments.**
  - `FParse::Value` takes the first match, so a later duplicate argument does not override a mapped one.
  - `Libera.Editor.DebugDraw.LiveDisconnect` reads text-preview.lfxp from `-LiberaDebugTextFixture=`; EngineAssetPreview reads engine-preview.lfxp from `-LiberaDebugFixture=`. Pass both, and one full run covers both tests.
  - The live-session test needs its `-LiberaLiveSessionRoot` folder to exist. The script creates it.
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
- **Staging.** Stage a project that contains the GDExtension. Copy the smokes from `Runtime/Integrations/Godot/Tests/*.gd` fresh each time, because staged copies go stale.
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
- **Running.**
  - Run `Unity.exe -batchmode -projectPath <proj> -force-d3d11 -logFile <log> -executeMethod LiberaFx.Unity.Editor.<Verification>.Run`. Exit code 0 means pass.
  - Fixture folders come in through `LIBERAFX_UNITY_*` environment variables, named in each verification class.
- **Pitfalls.**
  - Batchmode runs thousands of tiny frames. Set `Time.captureDeltaTime` when comparing numbers with UE or Godot.
  - D3D12 skips a draw when any declared SRV is unbound, so bind a stand-in.

## Reporting

- **Results.** Report pass and fail counts per engine. Name every failure that remains, with its cause or "not investigated".
- **Order of runs.** Rerun a fixed test alone first, then run the full suite again.
- **Temporary diagnostics.** Mark them (for example `// LIBERA-TEMP`) and grep for the marker before committing.
