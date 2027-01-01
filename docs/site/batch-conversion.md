---
title: Batch conversion and build automation
---

# Batch conversion and build automation

> **Audience:** Build Engineers & Technical Artists — headless CLI export of `.lfxproj` to `.lfxp` for CI and game builds.

Use the bundled **Converter** directory without starting the LIBERA FX desktop
editor. The converter produces effect packages; Unity/Unreal/Godot importing,
binding and game builds remain separate steps in the
[production workflow](production-workflow.md).

The standalone converter uses the same package compiler as the editor's
**Export VFX...**, so it writes everything the editor exports: Spawnable Groups
and nested scopes, CPU/GPU particles, Fluid 2D and Fluid 3D, World Field and
topology graphs, procedural resources and renderers.
Use matching converter and engine SDK builds. Like the editor, it writes one
package per target engine (`Spark.unreal.lfxp`, `Spark.unity.lfxp`,
`Spark.godot.lfxp`), with the engine assets set for each engine (see
[Engine resources per engine](production-workflow.md#engine-resources)).
Before a package is written, the runtime loads it once, in the editor and in the
converter. A package that the runtime refuses is not written, and the message
names the effect; a file that was there before stays. On a computer without the
native LIBERA FX library the export goes on without this check and says so once
(an effect with shapes or Point Sets needs the library to be converted).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Single-file and directory conversion

![Headless batch conversion: .lfxproj -> LiberaFxConverter CLI -> per-engine .lfxp packages](images/diagrams/batch-conversion-cli.png)

Examples use Windows PowerShell, from the release's `Converter` directory.
Use the same build of converter and engine SDK:

```powershell
.\LiberaFxConverter.exe --help
.\LiberaFxConverter.exe convert "C:\FX\Source\Spark.lfxproj" "C:\FX\Build\Spark.lfxp"
.\LiberaFxConverter.exe batch "C:\FX\Source" "C:\FX\Build"
```

The output name is the base name: `Spark.lfxp` writes `Spark.<engine>.lfxp`
for each of the project's target engines next to it. `batch` recursively finds
`.lfxproj` (it does not follow junctions or symbolic links) and preserves
relative subdirectories. For example, for a project targeting Unreal and Godot:

```text
C:\FX\Source\Combat\Hit.lfxproj
    → C:\FX\Build\Combat\Hit.unreal.lfxp
    → C:\FX\Build\Combat\Hit.godot.lfxp
```

Input projects and libraries are not rewritten. Existing outputs cause failure;
`--force` explicitly permits replacing them. Each file is written through a
temporary file, but the **whole batch is not one transaction**: other effects
may already have been written when a conversion fails.

## Convert a list of effects

```powershell
.\LiberaFxConverter.exe batch --list "C:\FX\effects.txt" "C:\FX\Build"
```

Write one `.lfxproj` path per line. Relative paths start at the list file's
directory. Blank lines and lines starting with `#` are ignored. By default,
the output uses the input filename with `.lfxp`; optionally add a TAB followed
by a relative output path, such as `Particles/Fountain.lfxp`.

```text
# effects.txt
Source/Radial.lfxproj
Source/Fountain.lfxproj
Source/Curl.lfxproj
```

`batch-list <list> <output-directory>` is an alias. Duplicate outputs and paths
outside the output directory are rejected before conversion. Conversion
continues after individual file failures and returns a nonzero exit code if
any file fails. Existing files still require `--force`.

## Shared groups and project-specific nodes

The standard modules (Normalize Age, Initialize Particle and the others that
come with LIBERA FX) are always found; they need no option. If a `--groups`
folder also holds a group with a standard module's ID, an equal copy is
accepted and a different one fails.

Pass your own libraries explicitly. The desktop's active project/settings are not
an implicit input to an unattended build:

```powershell
.\LiberaFxConverter.exe batch "C:\FX\Source" "C:\FX\Build" `
    --groups "C:\FX\Libraries\Shared" `
    --groups "C:\FX\Libraries\Project" `
    --nodes "C:\FX\NodeDefinitions" `
    --force
```

| Option | Meaning |
| --- | --- |
| `--groups <directory>` | Repeatable. Resolve linked groups against their latest versions in these libraries. Missing or conflicting definitions fail instead of silently using saved copies. |
| `--embedded-groups` | Deliberately freeze linked groups to their saved, embedded revisions. Use for a pinned-source build, not as an automatic error fallback. |
| `--nodes <directory>` | Repeatable. Load project-specific JSON node definitions. Invalid definitions fail. This does not implement a missing native node or include its engine registration. |
| `--project <file>` | The project settings file (`project.lfxsettings`). With it, the packages are the ones that the editor makes in this project: shared Point Set names, render target slots, quality tiers and LOD presets, Global Game I/O, the [precision of Sin, Pow and the like](scalar-math-nodes.md#precision), and the node packs in the `--nodes` folders that the project uses ([Your own nodes](node-packs.md#own-gpu-nodes)). Its target renderers are checked too. Without it, the defaults of a new project count, and an effect that reads a shared Point Set name is refused. `bake` takes this option too. The folders of the Group libraries are not in this file: name them with `--groups`. |
| `--target-renderers <id,id>` | The [renderers](engine-differences.md#check-renderers) that the game can run with, such as `Godot/compatibility,Unity/urp`, instead of the list in the `--project` file. For each one that does not draw the whole effect, a line `warning: <input>: …` says how many nodes are not drawn and whether the effect starts. The effect is converted all the same and the exit code stays 0. An unknown id stops the command and lists the known ones. |
| `--trust-pack <pack id>=<sha256>` | Repeatable. Allows the DLL of a node pack to run when its content has this SHA-256 ([A node made by C# code](node-packs.md#own-code-nodes)). A DLL is a program: without this option none runs, and a DLL with other content stops the command. |
| `--force` | Replace existing target files. It does not delete obsolete outputs or make the command an incremental build. |

A line `warning: <input>: Material '<name>': …` tells of a material that computes a quarter or more of its work again,
because its picture needs more values at one time than the shader can hold, and which node helps most as a texture. The
editor shows the same beside the picture. The effect is converted all the same.

For reproducible builds, pin the converter, SDK, projects and group/node
libraries to recorded revisions. “Latest groups” means latest in those supplied
libraries at conversion time; snapshot those inputs before a release.
The desktop export and CLI do not implicitly share the desktop's open profile.

## Integrate with a game build

1. Check out the pinned authoring inputs and create a fresh, separate staging
   directory. Keep source and output trees separate.
2. Run one `batch` invocation with the intended group/node options.
3. **Stop on any nonzero exit code.** Do not publish a partly successful staging
   directory or quietly fall back to last build's packages.
4. On success, publish/copy packages to the engine project and run its ordinary
   import/reimport and binding checks, then cook/build/export the game.
5. Test loading and visible playback without the desktop editor running.

```powershell
.\LiberaFxConverter.exe batch "C:\FX\Source" "C:\BuildStaging\FX" `
    --groups "C:\FX\Libraries\Shared" --force
if ($LASTEXITCODE -ne 0) {
    throw "Effect conversion failed; do not publish these outputs."
}
```

Exit codes are **0** for complete success, **1** for conversion/input/output
failure, and **2** for invalid command usage. A missing or empty input
directory, or an empty list, fails.
The CLI is not a Unity AssetDatabase, Unreal commandlet or Godot importer.
Use your engine's build tooling after conversion. A fresh staging directory
also prevents deleted or renamed effects from lingering in distribution.

## Bring files of an earlier version into today's form {#upgrade}

`upgrade` is for the versions after the first release: it will write files of an earlier version in the form of the newer one. Until then the form has one version,
so `upgrade` finds nothing to change, and it names files of [earlier previews](troubleshooting.md#earlier-previews) as files that cannot be read. Commit or copy your files first, and convert when nobody else is working on them, as earlier versions of LIBERA FX cannot open the new files.

```powershell
.\LiberaFxConverter.exe upgrade "C:\FX\Source" --check
.\LiberaFxConverter.exe upgrade "C:\FX\Source" --report "C:\FX\upgrade.json"
```

- It takes one file, or a folder with everything below it: projects, modules (`.lfxgroup`) and the Point Set and Sprite Animation
  libraries.
- The original stays beside each converted file, as `<name>.v1.lfxproj~`.
- `--check` writes nothing and says which files would change. `--report` writes a JSON file with the result for every file.
- The program ends with 0 when all files are current, and with 1 when a file cannot be read or is from a newer version.

## See what an effect becomes {#inspect}

`inspect --pyxis` shows the programs of an effect as [Pyxis](glossary.md), the instructions that the converter makes of the graphs before it writes a package:

```powershell
.\LiberaFxConverter.exe inspect "C:\FX\Source\Spark.lfxproj" --pyxis --engine unity --output "C:\FX\Spark.txt"
```

```text
CPU Fountain/spawn: 30 instructions
  # ReadsAttribute: Seed
  # WritesAttribute: Color, Lifetime, Position, Size, Velocity
  v16 = Constant Float 21                      ; Fountain/spawn/deterministicRandomDirection
  v18 = CallParameter Float3 RandomInSphere v7, v16, v17  ; Fountain/spawn/deterministicRandomDirection
```

- The lines with `#` say what the program reads and writes outside itself: attributes of the particle, numbers from the engine (`Uniform`), Fields, Point Sets, textures.
- Each other line is one instruction: its value, what it does, its type and the values it reads. Behind the `;` stands the line of the effect that it comes from. A name in brackets is a
  step that the converter added.
- `--engine` chooses the engine; without it, the first target engine of the project counts. Without `--output` the text goes to the console.
- It writes no package. The text is for reading, and its form may change with each version.

`inspect --vela` shows the Spawn and the Update of each GPU Particle as text of [Vela](glossary.md), the shader language of LIBERA FX:

```text
GPU Update update: 34 statements
    float3 v25 = LiberaGpuCurlNoise(v21, v22, v23, v24); // (update00030)
```

- Each instruction is one statement, in the same order, with the line of the effect beside it. A program that Vela is not written for yet is listed with the names of the operations that it waits for.
- `--shaders <folder>` also writes a whole shader for each of these programs, for the engine that `--engine` names, and beside them the shipped interpreter. They are for reading and measuring:
  no engine loads them, and every effect plays as before.

## Bake fields, SDFs, flow maps and point sets

Use `bake` from the command line to generate baked `.lfxbake` data or Flow Map PNGs without opening the editor:

```powershell
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Field.lfxbake" --field "FieldName"
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Sdf.lfxbake" --sdf "SdfFieldName"
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Flow.png" --flow-map "FlowMapName"
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Points.lfxbake" --point-set "PointSetName"
```

## Write the material parameter files {#material-parameters}

A project can name its own material parameters, at most 32, four floats each.
The list and the project's `owner` name are in the Project settings file
(`project.lfxsettings`). The
`parameters` command writes the shader file that gives these names their
channel numbers and default values in one engine:

| Option | Meaning |
|---|---|
| `--project <file>` | The Project settings file. |
| `--plugin unreal\|unity\|godot` | The engine plugin the file is for: `<owner>.ush`, `<owner>.hlsl` or `<owner>.gdshaderinc`. |
| `--outdir <directory>` | Where the file goes. Nothing outside this directory is touched. |
| `--verify` | Writes nothing; fails when a file is missing or out of date. |

Commit the written files, and let the CI check them:

```powershell
.\LiberaFxConverter.exe parameters --project "C:\FX\project.lfxsettings" `
    --plugin unity --outdir "C:\Game\Assets\Shaders\LiberaParameters" --verify
if ($LASTEXITCODE -ne 0) {
    throw "The material parameter files are out of date."
}
```

Exit codes are **0** when the files were written or are up to date, **1** when
`--verify` finds an old file or the command fails, and **2** for wrong options.
The same list always gives the same bytes, and a file that is already up to
date is not written again. A file of the same name that this command did not
write is left as it is, and the command fails.

The list only grows: a parameter's place is its number, so a parameter is
retired instead of deleted, and its channels are not used again.
Sprite and Model Renderers pass a value for each particle to these channels.
[Material Parameters](material-parameters.md) shows how to name a parameter,
pass it from an effect and read it in each engine.

## Write the names of the globals for the game's code {#globals}

A project's [Global Game I/O](game-io.md#global-game-io) is a list of names in
the Project settings file. The `globals` command writes it as code: the id of
each entry, and for each input a function with the type of its value.

| Option | Meaning |
|---|---|
| `--project <file>` | The Project settings file. |
| `--plugin unreal\|unity\|godot\|c` | What the file is for: `LiberaGlobals.generated.h`, `LiberaGlobals.cs`, `libera_globals.gd` or, for the C ABI, `libera_globals.h`. |
| `--outdir <directory>` | Where the file goes. Nothing outside this directory is touched. |
| `--verify` | Writes nothing; fails when the file is missing or out of date. |

An input `WindDirection` gives `SetWindDirection`, a signal `Lightning` gives
`SendLightning`; the outputs are under `Outputs`. In GDScript the functions are
`set_wind_direction` and `send_lightning`, and the ids start with `ID_`. After a rename the old name is gone, so C++ and C# code that still uses
it does not compile.

[Use globals in the game](game-io.md#globals-in-the-game) shows the calls and where each engine finds the list. For an engine of your own, `LiberaFxConverter globals-list --project <file> --output <file> [--verify]` writes that list as the binary form that a game reads.

Exit codes are **0** when the file was written or is up to date, **1** when
`--verify` finds an old file or the command fails, and **2** for wrong options.
An entry without an `id`, for example one written by hand, is refused: save the
list once in the editor, which gives it one. A file that is up to date is not
written again.

## Resource Identity manifest: not a playable asset

Engine assets set per engine are exported by the normal `convert` and `batch`
above. For diagnostics the converter can also write a mapping manifest for one
engine project, with **single-file `convert` only**:

```powershell
.\LiberaFxConverter.exe convert "C:\FX\Mapped.lfxproj" "C:\FX\Build\Mapped.lfxrm" `
    --binding-snapshot "C:\FX\Bindings\snapshot.json" `
    --target-engine Unity --target-project "11111111-2222-4333-8444-555555555555"
```

Replace the example GUID with the exact persistent engine-project identity.
Supply `--resource-map <file>` only if needed; it must agree with the project's
saved identity document. The snapshot contains caller-supplied exact resource
and parameter assertions for that project. It is **not live verification** or
an automatically generated list of guessed name matches.

`.lfxrm` contains mapping diagnostics and compiled data, but cannot
be imported as a Unity/Unreal/Godot effect, and `batch` does not accept
mapping export options.
See the [identity format and snapshot specification](https://github.com/Libera-Works/LiberaFX/blob/main/docs/resource-identity.txt).

## Working from source

The equivalent repository command is:

```powershell
dotnet run --project Converter\Cli -- batch "C:\FX\Source" "C:\FX\Build" --embedded-groups
```

This requires the repository's .NET SDK/build dependencies. A bundled release
converter does not require opening the editor or using `dotnet run`.
The source build also has a developer-only `shaders` command that regenerates
the engine shaders from the shared shader modules; effect authors do not need it.
