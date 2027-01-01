# Past assets (#117 stage 4)

Status: first two boxes of #117 §4 done 2026-12-11. Builds on [time-determinism.md](time-determinism.md)
(promises 1 and 2) and [format-versions.md](format-versions.md).

## Goal

Projects saved today must still open, compile and play the same way with every later build. The suite freezes real
project files ("past assets") and compares what the current build makes of them with a recorded summary.

## Layout

```
Tests/PastAssets/<Name>/
  <Name>.lfxproj   the project exactly as it was saved; never edited or re-saved (the exceptions are below). All are still in the
                   form before the text (#395), so they test the upgrade path; `--project-text` prints each as text and reads it again
  asset.json       where it came from (source, frozen date, commit) and what it covers; never rewritten. Also the shared names
                   that the effect reads (sharedPointNames): that list belongs to the team's project, not to the effect's file
  expected.json    the recorded summary; rewritten only by --past-assets-update
  Effects/         only for a project with Effect nodes: the effects that it plays, frozen with it
```

Frozen on 2026-12-11 (commit ff5d1dae):
- every bundled sample in `Editor/Assets/Samples` (the editor's sample list loads that folder), 39 projects: CPU particles,
  constraints, curves and Point Sets, topology, World Field, fluids, GPU particles, Spawnables (Fireworks,
  AfterimageGate), Direct Draw and procedural materials;
- three hand-built documents (`Tests/PastAssetFreeze.cs`) for features no sample shows yet:
  `FeatureRenderTargets` (CPU / GPU / Direct renderers into the Distortion slot), `FeatureDrawOrder` (root Sort Groups,
  renderer order and group, a Spawnable started by On Start with its own Sort Groups), `FeatureBounds` (CPU Fixed,
  CPU Auto with padding, GPU Fixed).

Added later (each frozen at the commit that added the sample):
- 2026-12-11: `DistortionShockwave` and `DistortionTrailFade` (#132; render targets: the Distortion slot, a Multiply
  fade quad first in the slot).
- 2026-12-11: `CpuRibbonFaceCamera`, `CpuRibbonFaceTarget` and `CpuRibbonAlongGround` (#128; Ribbon Facing presets
  on a CPU particle ribbon, frozen at 2cda0687).
- 2026-12-11: `CameraRainVolume`, `CameraSnowFollow` and `CameraDustAhead` (#128; Camera Wrap with Camera bounds,
  Camera Anchor, Owner Discontinuity reactions). In the past-asset run no camera or discontinuity is fed, so the
  anchors sit at the origin and nothing jumps; `--camera-weather` covers the fed behaviour.

- 2026-12-13: `ReferenceFire`, `ReferenceSmoke`, `ReferenceSparks`, `ReferenceExplosion`, `ReferenceHitImpact`,
  `ReferenceMuzzleFlash`, `ReferenceMagicCircle`, `ReferenceRainSnow` and `ReferencePortal` (#163; reference effects
  built with the Effect Graph only, frozen at 58cbb205).
- 2026-12-13: `CpuGlowTrails`, `GpuGlowTrails` and `ReferenceTrail` (#149; trails with Max Length and Tile (World)
  UVs, tapered by Normalized Age along the strip, frozen at a21d5c2a). The same change grows the package of every
  topology ribbon sample by the Trail's `maxLength` field (info only).
- 2026-12-20: `FieldSmokeSwirl` (four Fields summed with Composite Fields, a delayed one, Emitter Input > Effect Time in
  Spawn and Update, and a Direct Draw that shrinks to scale 0).
- 2026-12-20: `CpuPointSetFireworks` (a burst in the shape of a Point Set outline: Event Points and Sample Curve in Spawn). The
  frozen `CpuEventFireworks` and `Fireworks` are the older samples of those names, before the samples got a new look.
- 2026-12-15: `ReferenceLandingDust`, `ReferenceSplash`, `ReferenceAura` and `ReferenceBeam` (#163; the rest of the
  reference list, Effect Graph only: ground bounce with Collide Plane, a procedural Cylinder beam; frozen at f6a5b8fd).
- 2026-12-20: `GpuRibbonDust` (a Derived Field of CPU Trails with Point spacing and Smoothing, read by GPU particles).
- 2026-12-20: `GpuPointSetBand` (GPU particles that keep a random surface Location of an animated Procedural Model).
- 2026-12-20: `DirectPetals` (#192; a Procedural Model with branches: Merge and Copy to Points, with a wired Bend).
- 2026-12-20: `ReferenceToonFlame` (#343; a Masked Procedural Material, frozen at 486ccd2c).
- 2026-12-20: `DirectTornado` (#192; two Sweeps with two curves and a wired End, an animated Noise, Masked materials and dust).
- 2026-12-23: `DarkFlame` and `ToonFlame` (#357; a flame from Noise, Curve, Displace and Color Ramp in a Procedural Texture, frozen at a452dd9b2). The
  frozen `DarkFlame` and `ToonFlame` are older looks of the samples with these names.
- 2026-12-20: `DirectVine` (#192; a Sweep and a Copy to Points that read one spline Point Set) and `DirectSplineBeam` (#192; a Sweep along
  an Engine Spline, with a texture that tiles).
- 2026-12-26: `DirectDomeBurst` (#192; two Revolves, flat with a height curve and upright with a wired End).
- 2026-12-24: `CpuTextReveal` (#138; One by One over the letters of a Text card, a way kept from Spawn in custom attributes and walked in
  Update, nested Graph Groups with numbers of their own, forwards and backwards from one number, frozen at 7fcdd6a3b5).
- 2026-12-23: `CpuTextBurst` (#116; the points of a Text card with named attributes, one particle each, frozen at 1c044210d).
- 2026-12-24: three hand-built documents for the packages with a table per scope (#377, frozen at 28b0161ae; builders in
  `Tests/PastAssetFreeze.cs`): `FeatureScopeDraws` (every renderer inside a Spawnable group), `FeatureScopeLife` (how groups
  begin and end) and `FeatureEffectNodes` (`CpuPointSetFieldTopology` placed twice: Fields, topology and Point Sets of a placed
  effect). A saved Effect node holds only a relative link and its pins, so the played files lie in `Effects/` and the suite
  loads them from there, never from the samples.
- 2026-12-26: `SparkPortal` (#557; a portal of sparks: CPU and GPU particles, Light Renderers and a place behind it, bent by a
  Procedural Material). It took the place of the bundled sample `ReferencePortal`; the frozen `ReferencePortal` stays.

### The exceptions

Each was the user's decision for that one change, unless its entry says otherwise. They are not a precedent: another edit of a frozen project needs its own
decision.

**GPU operator names (2026-12-19, #294).** The 18 frozen projects with GPU Particles were converted once with
`python Tools/Convert-GpuOperatorNames.py Tests/PastAssets`. Graphs now store a GPU operator by its full name
(`libera.nodes.gpu/Add` instead of `Add`), and before the first release no reader for an older form is kept, so the
projects would no longer have opened. Only the `op` values changed (1,848 of them); every other byte, `asset.json` and
`expected.json` stayed, and the recorded summaries still match.

**Procedural textures and materials as graphs (2026-12-20, #114).** The 18 frozen projects with an edited
Procedural Texture or Material were converted once with a script (deleted 2026-12-22, like the other conversion scripts named here). A
list of stages became a graph of image nodes, and no reader for the list is kept. Nothing else in the files changed,
`asset.json` and `expected.json` stayed, and the recorded summaries still match.

**Procedural models as graphs (2026-12-20, #192).** The 18 frozen projects with an edited Procedural Model were converted
once with the same script, which now converts models too: CpuMeshSurface, CpuPointAttributes, CpuPointSetField,
CpuPointSetFieldTopology, CpuPointSetTopology, DirectBeamBetweenPoints, DirectRubberBand, FieldWebLines, ProceduralBeam,
ProceduralShockwave, ProceduralSlash and the References Aura, Beam, Explosion, HitImpact, MagicCircle, Portal and Splash.
`asset.json` and `expected.json` stayed. The ids of modifiers in the packages may differ; the geometry may not
(`--procedural-program-bytes` compares it with `Tests/Fixtures/Procedural/GeometryPlans.json`).

**Blending in the material (2026-12-20, #342).** 56 of the 84 frozen projects were converted once with the same script. In
48 of them an additive card's Procedural Material became additive; in the other 8 (DistortionShockwave,
DistortionTrailFade, the Features Bounds, DrawOrder and RenderTargets, and the References LandingDust, Smoke and Splash)
only the setting of the cards went away. GpuGlowTrails had additive cards without a material: they got a plain white
additive Procedural Material, with three more renderer input nodes and four wires. That is the only recorded summary that
changed (node and connection counts, one procedural resource); its `expected.json` was written by `--past-assets-update`.

**A particle's Constraint graph (2026-12-20, #193).** CpuConstraintRope and CpuConstraintCloth were converted once with
a script. The Constraint Solver left the Update stage for the particle's own Constraint graph, and
no reader for the older place is kept. `asset.json` stayed. In `expected.json` only the counts of nodes (one more: the
container) and connections (one fewer: the Signal wire) changed, and the uncompared package size and hash, which were out of
date. Every recorded particle count and position stayed, and the compiled packages have the same bytes as before the move.

**The stage Connect (2026-12-24, #469).** The user allowed this one conversion. Twelve frozen projects with a Topology or
a Constraint were converted with a script: one container more a particle, the Topology before the Constraint.
Their `expected.json` files were written again: one more node each, and in CpuConstraintCloth the recorded places moved by at
most 3 mm, because a link now exists from the birth of its particles. The files of the other assets stayed as they were.

**One Noise card (2026-12-22, #357).** The user allowed this one conversion. The 14 frozen projects with a Fractal were converted with
a script, and got the Seed and Scale of the samples (procedural-textures-2.md, section 3). Their pictures change;
what `--past-assets` compares did not, so only the package size and hash in `expected.json` are new.
HitMarkFire and HitMarkCritical, frozen the same day, were frozen again from the corrected samples: as converted, the ring of the
critical mark was gone.

**Shapes of the Attribute Graph (2026-12-23, #192).** The user allowed this once, before the first release. The 58 frozen projects
with Emitter Sphere, Emitter Box, Emitter Circle or a shape setting at a GPU Spawn step were converted with a script, and these
nodes are gone. 61 of the 96 nodes are now an Emit from Shape with a shape of its own; 5 GPU Spawn steps name a shape; 9 nodes
that nothing read went away; 21 that gave only a direction are a Random In Sphere. Everything else in the files stayed, and so did
`asset.json`. Places are the same to the last bit. A Random In Sphere draws other random numbers than Emitter Sphere did, with the
same spread, so the recorded positions of 14 projects are new: CpuCollideRain, CpuCollideSceneDepth, CpuCollideSparks,
CpuEventFireworks, CpuEventRainSplash, CpuFountain, CpuParticlePoints, CpuPointSetField, CpuRadial, CpuRibbonGlow, CpuTopologyRibbons,
FieldExplosion, Fireworks and HitFlash. No particle count changed. In the other 44 only the counts of nodes and wires, the package
size and its hash in `expected.json` are new.

**Custom attributes by name (2026-12-23, #359).** The user decided that numbers have no conversion, so the frozen
CpuDroneShowBreak could not compile any more. It was frozen again from the sample, which was made again with a named
attribute. Every recorded particle count and position is the same as before. Only the counts of nodes and connections differ (the
sample has frames and comments since #358), and the package size and hash.

**Fluids read by name (2026-12-25, #455).** Decided by our recommendation on 2026-12-25, under the user's standing instruction of that
day. The user has not looked at this single case and can object. Fluids and Flow Maps became ordinary Fields, which are read by name,
so two files that use the old way were changed as text, each in its graph and in its one history entry:
- FluidWind: the entry of `worldForces` in its Fluid 2D (Field `Air`, output `Force`, strength 1) became the parameter `pushedBy` = `Air`.
- GpuFluidVelocity: `fields` of the GPU program (`velocity` and `density` of the fluid) went away, and the two Sample Field nodes became
  World Field nodes that read `Fluid 2D smoke`.

A comparison of all values found no other difference, and `expected.json` of both stayed as it was. There is no reader for the old form.
It would be a second implementation of the same reading, kept for projects of a preview that was never released. What a person with
such a project meets:
- A project that never used it opens. Each texture was saved with an empty `flowMap`; empty members are passed over.
- A project that used it does not open. The message names the node and the Field or Flow Map and says what to do: take it out in the version that
  saved the project, save, then open the project here and choose the Field in **Pushed by** (a fluid), or read it with the **World Field**
  node (a GPU particle; a Flow Map becomes a **Flow Map Field**).
- `Tests/PastFluidFormTests.cs` holds these messages.

**One Set Material Param card (2026-12-25, #361).** Decided by our recommendation, under the user's standing instruction of
2026-12-25 that design questions are decided that way and listed for them. The user has not looked at this point themselves and can object.
The four Set Material Param cards of one type each became one card with a **Type**, and there is no stand-in for the old ones, so
CandleFlame, SimpleFlame and FieldSmokeSwirl, which have the card for a number, would not compile any more. In these three files only the
`Kind` of that card has a new name, changed as text. The edit is a commit of its own, so that it can be taken back alone.

**No node that changes the screen (2026-12-25, #526).** Decided by our recommendation, under the user's standing instruction of
2026-12-25. They were sent the pictures and can object. The node Post Process Screen goes before the first release, so HitFlash would not
compile any more. The node became seven Output Properties with the same values and the same wires, and five nodes that make the colour and the constants. In Godot no pixel of the
converted project differs by more than 5 of 255 from the old one, at five moments of the pulse. Unreal's flash now follows the exposure
(`post-process.md` §6.3): at most 11 of 255 apart in a dark room and in a bright scene (5.8). The project's one
history entry, its start, no longer keeps a copy of the graph, because that copy had the old node. No particle count or position changed; in `expected.json` the counts of nodes, wires and ports, the package size
and its hash are new.

**Interpolate instead of Smoothing (2026-12-23, #409).** The user allowed this one conversion (passed on by the coordinator).
GpuRibbonDust had Smoothing 2 on its Trail, and the setting is gone. It got an Interpolate node with 2 pieces a link below the
Trail: the parameter went away, and one node and one more wire came. Everything else in the file stayed, and so did
`asset.json`.

### Expectations that were wrong

**The rate of GpuCurl100k (2027-01-01, #637).** GpuCurl100k is the only frozen project with a GPU particle from before the Emission
stage. From 4071c4d750 (2026-12-31) on, opening it lost its 12500 particles a second and gave 30. The suite compared only counts and
structure of GPU particles, so it stayed green; the hash of the package in `expected.json` was recorded from the wrong package, and is new.
`gpuBirths` came with the repair. For the 17 projects that the build before that commit (d326916bf4) has, its values are the same as today's. The
three whose names end in `FormerWord` are younger; the conversion without the repair gives the same values for them.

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
- `info` (package byte size and SHA-256) is **not compared**. Any compiler or package change alters it; it is printed
  as "info only" so a reviewer sees that the bytes changed while the behaviour did not.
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

- A sample: add it to `Editor/Assets/Samples`, then run
  `--past-assets-freeze <repo>/Tests/PastAssets <repo>/Editor/Assets/Samples <commit> <Name>`; it copies only this sample.
  Without a name it copies every sample that has no folder yet. It never overwrites one.
- A real effect: create `Tests/PastAssets/<Name>/`, copy the `.lfxproj` in unchanged and write `asset.json`
  (source, frozen, commit, covers). Prefer effects that play without engine inputs (see above); an effect that needs a
  Signal or engine data still checks loading and compiling.
- A hand-built document: add a builder to `Tests/PastAssetFreeze.cs` and run the freeze switch.
- Then `--past-assets-update` to record `expected.json`, look at the new file, and commit the three files together.
- With a Procedural Texture, Material or Model in it (a new sample too): record its programs with
  `--procedural-program-fixture <repo>/Tests/Fixtures/Procedural/PixelPrograms.json` and
  `--geometry-plan-fixture <repo>/Tests/Fixtures/Procedural/GeometryPlans.json`. The diff must only add entries.
  `--procedural-program-bytes` fails without them.

## When to update expectations

Run `--past-assets-update [folder]` only when a change is meant to alter behaviour (a fixed bug, a new default that
applies to old projects, a deliberate change of random streams) and say why in the commit message. Read the printed
diff first: a change in an asset the change was not about is a regression, not an update. Only `expected.json` is
rewritten; the frozen project and `asset.json` stay as they are. Load problems and compile failures are never
recorded.

## After the release candidate

Once the formats are frozen at the RC (versions stay 1 until then), every format change must keep these assets
loading: the future converter (version-policy: versioning and converter after the first release) upgrades them on
load, and this suite runs on every change to a reader, the compiler or the package. Old past assets are never
re-saved in a new format; new ones are added next to them, so every format version that shipped keeps a frozen
example.
