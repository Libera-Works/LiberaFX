# Past assets (#117 stage 4)

Builds on [time-determinism.md](time-determinism.md) (promises 1 and 2) and [format-versions.md](format-versions.md).

## Goal

An effect compiles and plays the same way with every later build, until somebody changes it on purpose. The suite compares what the current
build makes of a set of effects with recorded values.

## Layout

```
Tests/PastAssets/Samples/<Name>.json   the recorded values of the bundled sample Editor/Assets/Samples/<Name>.lfxproj; there is no second copy
                                       of the project. Every sample has one
Tests/PastAssets/<Name>/               a project that no sample is:
  <Name>.lfxproj   the project
  asset.json       where it came from (source, frozen date, commit) and what it covers. Also the shared names
                   that the effect reads (sharedPointNames): that list belongs to the team's project, not to the effect's file
  expected.json    the recorded values
  Effects/         only for a project with Effect nodes: the effects that it plays
```

The 38 projects are:
- **Older looks of samples**, which engine tests use because they need something certain of them (`FluidWind`, `FluidWater`, `ReferenceHitImpact`, `FieldImplodeExplode`, and `GpuCurlTurbulenceDim`,
  which has the small, dim sprites that `GpuCurlTurbulence` had), and samples that are no longer in the list;
- **six documents for features**: `FeatureRenderTargets`, `FeatureDrawOrder`, `FeatureBounds` (renderers of every kind into a slot, draw order, boxes), and for the packages with a table per scope (#377) `FeatureScopeDraws`,
  `FeatureScopeLife` and `FeatureEffectNodes`. They were made by code once; the files are their source now.

## The set of 2027-01-01 (#564)

Until that day 122 projects were frozen as they had been saved, mostly to guard the opening of old files. Files of earlier previews do not open any more (user, 2027-01-01), so the set was made anew. Before that, all of them
were converted with the last converter (as of commit `c37bf910d1`) and gave the recorded values: no count, name, place or birth differed.

| The old check | Where it is now |
| --- | --- |
| an old file opens | gone. `--project-text` checks that it is refused with one sentence and stays unchanged |
| 37 projects that no sample is | the same projects in today's form, with their old values |
| 82 projects that were copies of samples | the sample itself. 48 of them had changed on purpose since the copy; the message of the commit that records the new values (`git log -- Tests/PastAssets/Samples`) names the reason for each |
| `GpuCurlTurbulence`, used by an engine test for its dim sprites | `GpuCurlTurbulenceDim`, with its old values |
| three projects with the words `gpuParticles` and `gpuParticle.*` | gone: those words are refused in a file |
| 25 samples that had no copy | recorded for the first time |
| size and hash of the package (`info`), printed and never compared | gone: a value that is printed and not compared is a trap. Bytes are compared with `Tools/Compare-ConverterPackages.py` |
| number of Undo entries | compared for the projects that have a history |

## What one run does

For each folder, `--past-assets`:
1. **Load** with `ProjectDocumentReader` (the editor's reader). Load problems must be none: a reader error, a saved
   dependency that is missing (`ProjectDependencyCollector.Check`, groups checked against the installed library) or an
   unknown node. These fail the run even in update mode: a past asset is never recorded as broken.
2. **Compile** with `SpawnableGroupPackage.Compile`. A compile error also fails in update mode.
3. **Play** the package in the native preview runtime (`libera_spawnable_host_*`, the library the editor preview
   uses): `advance(0, 0)` (which runs the Effect Warmup), then frames of exactly 1/60 s
   (time = frame / 60, computed from the frame number, not accumulated).
4. **Summarize** at 0.5, 1, 2 and 3 s: whether the root finished, live Spawnable instances per container, and for each
   CPU particle system in each scope (root, then every live instance as `<Spawnable>#<n>`) the particle count and
   position min / max / mean per axis, rounded to 4 decimals.

The summary also records node and connection counts, history entries, template / CPU system / GPU container / Game I/O
port counts, warmup time and the shape of the render configuration (length of every non-empty array: CPU renderer
entries, Direct Draws, Sort Groups, procedural resources...).

`load.gpuBirths` has one entry for each GPU particle, as the opened project has it: its rates and bursts, capacity, seed and the
settings of births and of the end of life. The suite does not play GPU particles, so this is where a lost rate shows.

### Comparison

- Counts, flags, names and structure must match exactly.
- Positions may differ by `1e-3 + 1e-4 x |expected|` (about a millimetre): within the contract they are bit-identical,
  the tolerance only absorbs rounding at the 4th decimal and harmless compiler / platform differences.
- On a mismatch the suite prints one line per difference (`~ path: - expected + actual`, `- path` missing,
  `+ path` new) and writes every actual summary to `$LIBERAFX_DATA_ROOT/past-assets/<Name>.actual.json`.

## What is comparable and what is not

Comparable (the time and determinism contract promises it): the same package, the same inputs and the same
(time, delta) steps give the same CPU results; a replay from zero reproduces a frame. The suite always plays from
zero with the same 1/60 s steps and no inputs, so CPU particles, Spawnable lifetimes, constraints, curves, CPU
topology and CPU World Field effects on particles are compared.

Not comparable, so not in the summary or deliberately absent from the play:
- **GPU particles, GPU fields and fluid grids.** The native preview host carries their programs but does not run
  them; their random values also depend on the frame count. Only their structure (GPU container count, render shape)
  and their births (`load.gpuBirths`) are compared. Fluid samples therefore compare load, compile and structure only.
- **Inputs from the engine or the user**: Signals sent by hand, Game I/O properties and values (left unset, so their
  defaults), the camera, scene depth, engine physics, engine meshes for Point Sets (`Engine Mesh` sets stay empty),
  engine resources (textures, meshes, materials), external field sources and the Owner Matrix (identity).
- **Different step sequences**: other frame rates, hitches, the editor's continuous play (real frame lengths).
- **Bits across platforms and compilers**: covered by the position tolerance only as far as differences stay tiny.
- **Images.** The .NET test binary has no headless effect renderer (the comment-image smoke harness renders the
  editor graph, not the effect). Pixels are compared by the engine automation (Unreal pixel checks, Godot smokes,
  Unity verifications) on the compiler fixtures; past-asset images are left to a later engine-side runner.
- **Direct Draw and procedural-material samples** (SolarSystem, ProceduralBeam...) have no CPU particles: they
  compare load, compile, structure and render shape.

## Running

```
dotnet build Tests -c Release -o <bin>
LIBERAFX_DATA_ROOT=<absolute temp dir> LIBERAFX_PREVIEW_NATIVE_LIBRARY=<fresh liberafx_native.dll> \
  <bin>/CommentImageSmokeTests.exe --past-assets [folder]
```

The folder defaults to `LIBERAFX_PAST_ASSETS`, then the nearest `Tests/PastAssets` above the working folder, then
the copy next to the binary. A full run takes a few seconds.

## Adding an asset

- A sample: add it to `Editor/Assets/Samples` and run `--past-assets-update`. `--past-assets` fails for a sample without recorded values, and for recorded values without a sample.
- A project that a test needs: create `Tests/PastAssets/<Name>/` with the `.lfxproj` and `asset.json` (source, frozen, commit, covers), then run the update. Prefer effects that play without engine inputs (see
  above); an effect that needs a Signal or engine data still checks loading and compiling.
- With a Procedural Texture, Material or Model in it (a new sample too): record its programs with
  `--procedural-program-fixture <repo>/Tests/Fixtures/Procedural/PixelPrograms.json` and
  `--geometry-plan-fixture <repo>/Tests/Fixtures/Procedural/GeometryPlans.json`. The diff must only add entries.
  `--procedural-program-bytes` fails without them.

## When to update expectations

Run `--past-assets-update [folder]` only when a change is meant to alter behaviour (a fixed bug, a new look of a sample, a deliberate change of random streams) and say why in the commit message. Read the printed
diff first: a change in an asset the change was not about is a regression, not an update. Load problems and compile failures are never recorded.

A change of the file's form before the first release writes the projects anew, like the samples.

## After the first release

From then on files are converted one version at a time ([file-conversion.md](file-conversion.md)), and every version that shipped keeps frozen projects of its own: this set is frozen as version 1 on that day, and is never saved again in
a newer form.
