# Format versions

Status: rule in force, 2026-12-10. It applies to every file, package and binary format the editor writes and the runtimes read.

## The rule

- **Until RC, every format is version 1.** Formats change in place, without a version bump.
- **There are no old-format readers.** The editor and the runtimes read only version 1 and reject every other value with an "unsupported version" error. A change that breaks a format updates the writer, every reader, the samples and the fixtures in the same commit.
- **Version names do not appear in code.** No `_vN` or `V2` identifiers, no `if (version >= N)` feature gates, and no comments of the form "added in version N".
- **The numbers live in one place per language.**
  - C#: `Editor/Models/FormatVersions.cs`. LiberaFx.Converter.Gpu cannot reference Models, so it mirrors two of these values: `GpuExportMetadata.CurrentVersion` and `CompiledRegisterKernel.PacketVersion`.
  - C++: `Core/include/liberafx/engine/Package/LbFormatVersions.h` (`liberafx::formatVersions`).
  - Engine glue: compares against these constants, or against the literal `1` where it cannot include the header.
  - SDK: `SDK/compatibility.json` records the same numbers.
- **One exception, the form before the text (#395, 2026-12-30).** Projects and modules used to be JSON graphs with a `FormatVersion`. They are recognised by that member, as both forms have number 1, and
  read only inside the upgrade path (`Editor/Services/Project/EarlierForm.cs`). Nothing writes them.
- **Graph-shape migrations are not version readers.** Loaders still normalise some graph shapes, for example `ParticleEmission.Migrate` and `TopologyLayer.Migrate`. Those steps depend on what the graph contains, not on a version number.

## After the first release

- **Authoring files and the runtime ABI are the compatibility contract.** Authoring files are `.lfxproj` and `.lfxgroup` and the assets they reference. From the first release on, a new editor opens older authoring files: a version bump comes with a converter in the editor and CLI. The native ABI (`abiVersion`) and the shader ABI keep their own numbers.
- **How an older file is opened (user, 2026-12-26, #564; to be built before the RC).** Steps, each one version up (1 to 2, 2 to 3), run in order.
  - A step is a project and a DLL of its own. It works on the JSON and does not reference the editor's classes, so a change of the editor cannot break it. After its release it does not change.
  - The reader of the editor knows only the present version. It has no branch for an older one.
  - **A file holds every setting, also those at their default.** Today it leaves them out (32,932 of 56,940 in the samples, 2026-12-26), so a changed default would silently change old effects. A setting that comes later has a default that keeps the behaviour from before.
  - Every released version has a frozen list of its nodes, written from the definitions: identity, saved name, pins, types, settings. It says what a node was when that node is gone or has become another one.
  - The file on disk stays as it is until the author saves.
- **Binaries are not kept compatible.** Cooked binaries are LFXP packages, bytecode, the CPU particle package, GPU payloads and LGPK packets. They are output, so they are re-cooked from the authoring files with the CLI for each runtime release; a runtime reads only the binary version it ships with.
- **These formats are outside the rule:**
  - third-party formats
  - protocol versions (preview, live game, debugger)

## Formats covered

| Format | Where the number lives (C#) | Where the number lives (C++) |
| --- | --- | --- |
| Project `.lfxproj` (`format`; [effect-ir.md](effect-ir.md) 1.1) | `FormatVersions.Project` | — |
| Group asset `.lfxgroup` (`format`, with a `module` member) | `FormatVersions.GroupAsset` | — |
| Topology settings JSON on nodes (`version` + `kind`) | `FormatVersions.ParticleTopology` | — |
| Material slot schema JSON on render nodes | `FormatVersions.MaterialSchema` | — |
| Inspector plugin preferences | `FormatVersions.InspectorPreferences` | — |
| Spawnable package (`packageVersion`) | `FormatVersions.SpawnablePackage` | `formatVersions::kLbSpawnablePackage` |
| LFXP container header | `FormatVersions.SpawnablePackageBinary` | `formatVersions::kLbSpawnablePackageBinary` |
| VFX bytecode (LFXB header) | `FormatVersions.VfxProgram` | `formatVersions::kLbVfxProgram` |
| CPU particle package payload | `FormatVersions.CpuParticlePackage` | `formatVersions::kLbCpuParticlePackage` |
| GPU program metadata (`version`), and what `libera_gpu_layout` states | `FormatVersions.GpuMetadata` | `formatVersions::kLbGpuMetadata` |
| GPU renderer bindings (`rendererBindingsVersion`), in the editor and the converter only | `FormatVersions.GpuRendererBindings` | — |
| GPU executable payload (`{"version":1,"programs":[…]}`), in the editor and the converter only | `FormatVersions.GpuExecutablePayload` | — |
| LFGE block: the GPU work of a scope in a package, and a `.lfxgpu` file ([effect-ir.md](effect-ir.md) 4.3) | `version` in `Editor/Assets/Package/Blocks.json`; `PackageBlocks.GpuBlock` is generated from it | `formatVersions::kLbGpuBlock`, and `blocks::kLbGpuBlock` from the same file |
| LFDR block: the render configuration of a scope in a package ([effect-ir.md](effect-ir.md) 4.3) | `version` in `Editor/Assets/Package/Blocks.json`; `PackageBlocks.DrawBlock` is generated from it | `formatVersions::kLbDrawBlock`, and `blocks::kLbDrawBlock` from the same file |
| LGPK register packet header | `FormatVersions.GpuPacket` | `formatVersions::kLbGpuPacket` |
| LFBK baked data (`.lfxbake`) | `FormatVersions.BakedData` | `formatVersions::kLbBakedData` |
| LFRS render target slot block ([slot-list-binary.md](slot-list-binary.md)); only Core writes and reads it | `FormatVersions.TargetSlotBlock` | `formatVersions::kLbTargetSlotBlock` |

Some sub-tables and side formats carry their own version 1:

- inside the bytecode: `LFEB`, `LFLE`, `LFTY`
- procedural resources: `LFGP` (a model, [geometry-plan.md](geometry-plan.md)), `PFX1` (a texture or material)
- other blocks and settings: `LFPA`, `LFTP`, `LFRG`, Fluid 2D and Fluid 3D settings, sprite animation data, shader module manifests

All of these follow the same rule.

## What a single version means for each layout

- **Bytecode** has one layout:
  - a 32-byte header, then the framed blocks NODE, SMAP, CODE, CNST, VALS, PMAP, TYPE, CURV and CLUT (#144 typed values, #270 F-Curve tables)
  - then the enum branch, optional Game I/O and logical event tables (LFEB, LFIO, LFLE); LFLE carries every Signal route

  [docs/design/bytecode.md](bytecode.md) is the layout. There is no reader for the earlier 256-byte records.
- **LFXP** always carries the root and per-template dynamic-emission keep-alive flags.
- **The CPU particle package** always has every section:
  - per system: rate source, emission byte, stages, tags, Draw Matrix rows, then the Rotation and Orientation channels (u32 each, `0xffffffff` = not stored; #127)
  - after the systems: the World Field table and the Point Set table, each possibly empty
- **GPU metadata** always carries `particleStride`, `hasSpawnRate` and `dynamicSpawnRate`. LGPK offset 52 of a Spawn or Update packet holds the layout word of a particle
  ([particle-layout.md](particle-layout.md) §3.1), and that of a Render packet the same word, or 0 where the reader gives it.
- **GPU operators (#294)** are stored by full name (`libera.nodes.gpu/Add`) in GPU graphs, and beside every LGPK packet in
  `operators` and `operatorPacks`. LGPK offset 24 holds a hash of the layout and the contract of the instructions; a runtime that differs refuses
  the package and names the node pack, and one that does not know an instruction names it. Rules: [shared-contracts.md](shared-contracts.md) §8.6. A project with bare names
  is converted with `python Tools/Convert-GpuOperatorNames.py <project or folder>`, before it is saved as text.
- **Custom attributes (#225, #359)** are stored by name: `attribute` and `type` in Render Particle Custom, `GpuCustom:<key>`
  (GPU) or `attribute:<name>` (CPU) in material links, `attributes` on a CPU particle and its stage cards. A number is
  refused when compiling: choose the attribute again ([particle-attributes.md](particle-attributes.md)).
- **Procedural Textures and Materials (#114)** are stored as a child graph of image nodes plus `resolution` (a material
  also `blend`, `emission`, `doubleSided`). Never edited ones have no graph and get the default one when the project
  opens. An image node's `exposed` parameter names the values that are pins of the Texture or Material; a wire to another
  value is an error. A project that still has the older stage list (`proceduralState`) or one of the image
  noises from before the Noise card (#357) is refused; there is no converter.
- **Procedural Models (#192)** are stored in the same way: a child graph of geometry nodes (Shape, one node for each
  modifier, Geometry Result) and no parameters of their own.
- **Blending belongs to materials (#342).** The renderer cards lost `blendMode` (sprites) and `additive` (GPU ribbon), the
  GPU state's sprite steps `builtin:default-sprite-additive`; render configuration and GPU payload lost the same fields,
  `LiberaDrawInfo` its `blend`. A project or package with them is refused: make the card again, and
  export the package again. A material stores `blend` as a name (`alpha`, `additive`, `opaque`, `masked`), and the
  material block (PFX1) as a number in header word 4 (0 to 3); larger numbers are refused. Word 7 is the cutoff of a masked
  material, 0 to 1, and 0 for every other blend (#343); the project saves it when it is masked or not the default 0.5.
- **CPU draws (#420)** in the render configuration name two ids: `nodeId` is the renderer's card, `systemNodeId` the CPU Particle or
  Direct Draw. Before, `nodeId` was the system, and a system with two renderers could not be played. A package without
  `systemNodeId` is refused: export it again. Projects did not change.
- **Topology settings** name their feature with `kind`; the version does not encode it.
- **Render configuration** carries `renderView` per scope (absent = `Game`; #127).
- **Constraint Shapes (#193)** are cards of their own (`CpuParticleConstraintShape`, `PointSetConstraintShape`) or entries of a
  GPU particle's `constraints.shapes`. The older `collidePlane`, `planeNormal` and `planeOffset` are gone, without a
  reader or converter. The Constraint Solver and the shapes of
  a CPU particle sit in a `ParticleConstraintLayer` container of the particle's Connect (`ParticleConnectLayer`, #469), not in Update. The
  compiled package format did not change.
- **Reserved `properties` section (#127 step 8).** The GPU executable payload and the render configuration may later gain a top-level `properties` member: inputs from external Properties to GPU Spawn / Update. Its shape is not fixed before RC. Today no package writes it. Both are blocks since #589 (`LFGE`, `LFDR`), where a new table needs a new export.
