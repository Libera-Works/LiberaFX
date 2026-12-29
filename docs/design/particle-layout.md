# Declared GPU particle layout (#225 part B, #291 stage 1b)

Status, 2026-12-30: stages 0 to 5 are built (§7). A particle has 32 to 64 bytes in rows of 16, and its named attributes in
rows behind them; the buffer `CustomData` is gone. The time of the new record is not measured yet (§4.4). Sections 2 and 4 describe the record of 80 bytes before
stage 4. Section 10 lists the questions the user must answer.

This note replaces two older plans where they differ:
- "Part B: the declared particle layout" and the LGPK note in [vm-typed-values.md](vm-typed-values.md);
- the `Editor/Assets/Gpu/Layout.json` sketch in [shared-contracts.md](shared-contracts.md) §3.2.

Stage 1 puts a pointer to this note in both. Related: [gpu-children.md](gpu-children.md) (pools, batches),
[gpu-backends.md](../gpu-backends.md), [limits-and-costs.md](limits-and-costs.md).

## 1. In short

- Until stage 4 every GPU particle was 80 bytes, plus a second buffer (`CustomData`) for named attributes. The 80 bytes are
  written by hand in C++, C#, 13 shader files, three engines and about 90 test files.
- First we make one definition file and generate the rest from it, with **no change of bytes**. Then we change the bytes.
- New record: rows of 16 bytes. Two rows are always there. Two more (velocity and rotation, colour) are there only when
  the effect uses them. Named attributes follow in the same buffer. `Custom0..2` become normal named attributes.
- The 16 GPU programs of the bundled samples go from 80 to 64 bytes a particle when they have no named attributes.
  All together: 9.77 to 7.95 MiB (-19 %). If values that nobody reads are also dropped: 6.19 MiB (-37 %).
- **A declared layout alone does not save much.** Nearly every program writes colour, size and velocity, so few rows
  can go. The first 16 bytes come from removing the Alive word and the three Custom words. The next 16 come from dropping
  values nobody reads.
- The memory numbers are calculated from real packages. The speed of the new record is not measured yet; what 16 bytes more
  cost is (§4.5).

## 2. What knew the record before stage 1

Found by searching the code at 9384f0e4e (`80`, `+ 68`, `seedAlive`, `LiberaParticle`, `Custom0..2`, `CustomData`,
`customFloatStride`, `kLbParticleStride`). **H** = a copy kept by hand. **G** = generated or uses a shared name.

The record: `positionAge` (float4), `velocityLifetime` (float4), `color` (float4), `sizeRotation` (float4: size x, y,
rotation, Custom0), `seedAlive` (uint4: seed, alive, Custom1, Custom2). Alive is the word at byte 68.

### 2.1 Definition and generator

| Place | What it holds | |
|---|---|---|
| `Editor/Assets/Vm/Operations.json`, `Tools/Write-VmOperations.py` (l. 213-220) | the instruction numbers; stride 80 is a constant in the script and part of the table hash | source |
| `Core/include/liberafx/engine/Gpu/LbGpuInstructions.generated.h` | `kLbGpuTableParticleStride`, the hash | G |
| `Converter/Gpu/GpuInstructionOpcode.generated.cs` | numbers, hash | G |
| The interpreter shaders (`GpuInterpreterCore.lsl`, `GpuParticle.lsl`, `GpuRenderGraphEval.lsl`, `GpuTopologyCustom.lsl`) | instruction numbers as bare literals; the generator only checks that they exist | H, checked |

### 2.2 Core (C++)

| Place | What it holds | |
|---|---|---|
| `include/liberafx/engine/Gpu/LbGpuParticleLayout.h` | stride, 12 attribute slots and types, storage size, presentation stride, FieldMappings row numbers | H (the main copy) |
| `Gpu.h`, `LbInteropGpuLayout.cpp` | the same over the C ABI | uses the main copy |
| `LbGpuPayloadProgram.cpp` (l. 365), `LbGpuPayloadPacket.cpp`, `LbGpuPayloadOperators.cpp` (l. 16), `LbGpuPayloadTopology.cpp`, `LbGpuPayloadDetail.h`, `Gpu.h`, `LbInteropGpuPayload.cpp` | refuse another stride than 80; LGPK word 52 = custom stride; slot numbers of read and write instructions | H in parts |
| `LbGpuPointSetSource.h/.cpp` | a C++ `Particle` struct, `sizeof == 80` | H |
| `Renderer.h`, `LbRibbonTopologyCompute.cpp` | CPU particles written as GPU records | H |
| `LbCpuSpriteGpu.h`, `RenderGraph/LbCpuSpriteGpu.cpp`, `Renderer.h`, `LbInteropCpuSpriteGpu.cpp` | 20 words for each CPU sprite; the Custom1 word carries the instance random value | H |
| `LbGpuBatch.h/.cpp` | reads packet words to choose the batch | no bytes of the record |

**CPU particles** (`Core/Source/Particles/LbCpuParticlesInternal.h`, `ParticleStorage`) are separate columns (one array
for each value), with numbered custom channels. They do not use the GPU record. The only link is the upload above.

### 2.3 Converter and editor (C#)

| Place | What it holds | |
|---|---|---|
| `Converter/Gpu/Model.cs` | struct `LiberaGpuParticle`, `ParticleAbi.Stride`, the attribute list with Custom0..2, `ComputeExtendedLayout` (packs named attributes by name) | H |
| `Converter/Gpu/RegisterBytecode.cs` | slot enum; slot of a named attribute = 12 + its word | H |
| `Converter/Gpu/GpuCompiler.cs` (l. 157-166) | every program must declare all 12 fixed attributes | H |
| `Converter/Gpu/CompiledGpuProgram.cs`, `GpuConstraints.cs` | metadata: stride, custom stride, named attribute offsets | uses `ParticleAbi` |
| `Editor/Services/Gpu/GpuRenderGraph.cs` (l. 578) | Render Particle Custom read only Custom0..2 on GPU (until stage 3b) | H |
| `Editor/Services/Gpu/GpuRenderGraph.CpuSprite.cs`, `GpuPointSetSources.cs` (l. 214), `Editor/Services/Preview/GpuBatchReport.cs` (l. 18) | literal 80 or the fixed list | H |
| `Editor/Models/Graph/ParticleMaterialBindings.cs`, `Editor/Views/Graph/ParticleMaterialBindingsView.cs` | material links to Custom0..2 and `GpuCustom:<key>` | H |
| `Editor/Views/Gpu/GpuWorkspaceView.Inspector.cs`, `.StageNodes.cs`, `Editor/Assets/Translations/Gpu.*.json` | names and lists in the editor | H |
| `Editor/Services/Mcp/GpuParticleMcpTools.cs` | gives out `ParticleAbi.Attributes` | uses `ParticleAbi` |

### 2.4 Shaders (`Core/Shared/Shaders`)

- **Their own copy of the struct (H), 13 files:** `GpuShared/GpuInterpreterCore.lsl`, and the modules `GpuConstraint`,
  `GpuFieldGather`, `GpuFieldReduce`, `GpuLiveInstances` (Godot only), `GpuMetaball`, `GpuModelInstances`,
  `GpuParticleBlend`, `GpuParticleSort`, `GpuPointSetParticles`, `GpuSpriteInstances`, `GpuTopology`.
- **Use the interpreter's struct:** `GpuParticle`, `GpuRenderGraph`, `GpuRenderGraphBatch`, `GpuTopologyCustom`,
  `GpuTopologyRender`.
- **Bind `CustomData`:** `GpuParticle`, `GpuRenderGraph`, `GpuRenderGraphBatch`, `GpuConstraint`, `GpuFieldGather`, and the
  material snippets `unreal-material-before.ush` and `unreal-material-custom.ush`.
- **Also know custom0:** `RenderTargetSprite/snippets/unity-shade.hlsl`.
- `GpuConstraint` writes Velocity itself (`FinishMain`) and its own named words, always of its own particle.

### 2.5 Engines

| Engine | Buffers, pools, blending, sorting, statistics | Draw side | |
|---|---|---|---|
| Unreal | literal 80 in `LiberaGpuBatchDispatch`, `LiberaGpuEffectAssetValidation`, `LiberaGpuEffectRuntimePointSets`, `LiberaGpuEffectRuntimeVerification`, `LiberaGpuParticleBlend`, `LiberaGpuParticleDispatch`, `LiberaGpuPool`, `LiberaGpuState`, `LiberaSpawnableComponentStatistics`; custom stride in `LiberaGpuConstraints` | hand-written `LiberaGpuBillboard.usf` (reads custom0), `LiberaGpuModelSceneWriter.usf` | H |
| Unity | literal 80 and the C# struct in `LiberaGpuParticleRuntime` (and `.Blend`, `.PointSets`, `.Pool`, `.Sort`), `LiberaGpuParticleResources`, `LiberaGpuPool`, `LiberaGpuInterpreterProbe`, `LiberaFxCpuSpriteGpu`, `LiberaFxTopologyCompute` | `LiberaSpritePass.hlsl`, `LiberaRenderTargetSprite.shader`, `LiberaGpuParticleCustom.hlsl` | H |
| Godot | the Core constant `kLbParticleStride` almost everywhere; literals left in `LiberaFxGodotGpuTestHooks.cpp` | a texture with 5 texels a particle, then the named words: `LgpkPublish.glsl.inc`, `LgpkBillboard.gdshader.inc`, `LgpkParticleCustom.gdshader.inc`, `LiberaFxGodotGpuSprites.cpp` | G / H |

### 2.6 Readbacks, events, tests, samples, docs

- **Events (#212, #175):** the `Events` buffer holds two whole records for each slot. Alive = 1 marks a copy as used, also
  for a particle that just died.
- **Tests that decode bytes:** 7 native files, about 15 .NET files, 18 Godot smokes, 20 Unreal test files, and 29 files in
  the Unity `Editor` folder that use the C# struct.
- **Samples:** 21 `Editor/Assets/Samples` and 18 `Tests/PastAssets` projects list Custom0..2 (every GPU program must, §2.3). Only
  `GpuGlowTrails` uses one (Custom0 = the particle id).
- **Docs:** `gpu-backends.md`, `gpu-resource-plan.md`, `particle-material.md`, `ENGINE_PARITY_MATRIX.md`,
  `design/gpu-children.md`, `design/topology-backend.md`, `site/custom-engine.md`, `site/render-graph.md` (and Japanese),
  `Plugins/*/USAGE.txt`, `GPU-USAGE.txt`.

## 3. The new record

### 3.1 Rows

`Particles` becomes a buffer of 16-byte rows (`uint4`). A particle is a whole number of rows:

```
row index = (ParticleBase + particle) × rows per particle + row
```

| Row | Holds | There when |
|---|---|---|
| 0 | Position x y z, Age | always |
| 1 | Lifetime, Seed, Size x y | always |
| V | Velocity x y z, Rotation | Velocity or Rotation is stored |
| C | Color | Color is stored |
| then | named attributes | any is stored |

- Smallest record 32 bytes; all fixed attributes 64 bytes. Today it is 80.
- The fixed attributes have fixed places inside their row. A shader needs no table of offsets for them.
- `uint4` and not `float4`, because a float load may change the bits of an id or a NaN.

**The layout word.** One `uint` says all a kernel needs. `Layout.json` (`layout`) has its bits, and the generator writes the functions that make,
check and read it (`gpuParticleLayout`, `gpuParticleLayoutKnown`, `gpuParticleRows` in C++; `GpuParticleLayout.Of` in C#).

| Bits | Meaning |
|---|---|
| 0 to 5 | rows of a particle, those of its named attributes included |
| 6 (64) | row V is there |
| 7 (128) | row C is there |
| 8 (256) | uploaded CPU particles: each one lives, whatever its Lifetime is |

So a program without named attributes has one of four words: 2 (32 bytes), 67 (V), 131 (C) and 196 (both, 64 bytes); each named row adds 1. 196 is also the
word of event copies, which have no named attributes, and of what a test gets from a readback. 0 is not a layout.

| Kernel | Where the word is |
|---|---|
| GpuParticle | byte 52 of the packet header. Its 128 bytes of push constants in Godot are full |
| GpuTopology, GpuTopologyCustom | the constant `ParticleLayout` in the last word of the block that was free |
| others (Render Graph, blend, sort, instances, metaballs, Point Set, Fields, constraints) | the constant `ParticleLayout` |

A Render Graph packet has the word of its program at byte 52, and Core refuses another one; the kernel still reads its constant. The packet of a CPU sprite has
the word of the upload, that of a ribbon 0, as a point has lanes and no rows.

**Who checks it.** The converter works it out from the write instructions of the lowered program and the constraint pass (`GpuStoredAttributes`), and
writes it in both kernels. Core works it out again from the instructions of the packets and refuses a program when the word, the word of the other kernel or
`particleStride` in the metadata is not the same: "export the effect again". The work lists refuse a word that is no layout: rows that cannot be, or more than 32.

### 3.2 What is declared, what is stored

- **Always there:** Position, Age, Lifetime, Seed, Alive. The particle id is not stored; it stays calculated from the slot
  and the spawn count, as now.
- **A program declares** only its named attributes (name and type, as now). It no longer has to list the fixed ones.
- **Stored** = a Spawn stage, an Update stage **or the constraint pass** writes it. The old plan missed the constraint pass,
  which writes Velocity.
- **Not stored** = every reader gets the spawn default: Velocity 0, Color 1, Size 1, Rotation 0, named 0. This is the same
  value as today, because nobody ever changed it.
- The converter decides this and writes it into the packet. Core works it out again from the write instructions and refuses a
  package that does not match.

### 3.3 Alive has no word of its own

A living particle always has a Lifetime above 0; else the step kills it. So the record stores Lifetime for a living particle
and 0 for a dead one. Cleared memory is dead, as today. Inside a step, Alive stays a normal local value, so graphs that write
it work as before. Without this, the record would be 80 bytes again and stage 4 would save nothing.

Places that need care:
- **An event copy** (agreed with #347): the lane of Lifetime holds the mask of the event's names, the lane of Age holds the fraction
  `life > 0 ? clamp(age / life, 0, 1) : 0`, as the publisher calculates it today. So a particle that dies with a Lifetime of 0 or less, or not
  finite, needs no rule of its own. The mask is stored as a float value (1.0 to 255.0) and not as bits: the bits of small numbers are
  floats that a GPU may take for 0, and the copy would look free.
- **An event copy always has all four rows** (64 bytes), whatever the program stores: a broken link writes Velocity, Rotation, Color and Size
  too. A link needs no mark, because its spawn numbers start at 1. The spray of water must write a mask of 1; today it sets only Alive.
- **CPU particles uploaded** for sprites and topology: the upload must write a Lifetime above 0 for a living particle. To be
  checked: which readers use the uploaded Lifetime as a value.
- **Verification code** that compares the word with exactly 1.

Cases that stage 4 must test, each against the code before it (same living particles, same values, same events), on all three
engines and through the Event Points reader:

| Case | Expected |
|---|---|
| Spawn writes Lifetime 0, a negative value, NaN, or plus or minus infinity | the particle is dead at the end of its first step, its death event is recorded with the same values as today, its slot is free again |
| Update writes one of these values to a living particle | it dies in that step, with one death event |
| A graph writes Alive = 0 with a good Lifetime | dead; the stored Lifetime is 0, the event copy still has the real one |
| A graph writes Alive = 1 after Alive = 0 in the same step | alive, with its own Lifetime |
| A graph tries to bring a dead particle back in a later step | as today: the graph does not run for a dead slot, so nothing happens; only Spawn fills it |
| A frame with a delta of 0, also as the first frame after a spawn | alive particles stay alive, their values do not change, no event twice |

### 3.4 Named attributes, and Custom0..2

- They join the record and the `CustomData` buffer and its binding go away. This gives one buffer less in `GpuParticle`.
- Order: largest first, then attribute id. A value takes the first place that is free in the named rows, else a new row. A value never crosses a row.
  The free lanes of row V are not used (§7, stage 5).
- The converter writes the final word number into each instruction. Nothing is looked up while the effect runs.
- `Custom0..2` are no longer special. A project that lists them now simply has three named attributes with these names. They
  cost nothing until something writes them.
- The attributes of the constraint solver (links, rest lengths, last position, id) are reserved words in the same record.
  Link words stay one block, so `offset + link` still works.

**Status of stage 3:** part a is in. A named attribute that nothing writes is not stored and reads 0.

- The last step of `GpuCompiler.Lower` (`GpuStoredAttributes`) removes it from the program and turns its reads into the constant
  0. Every reader of the layout uses the attributes of the lowered program.
- A write in a Spawn or Update kernel counts, also one that the compiler adds (Home, SourceColor, Orientation, InvMass). With
  constraints, the words of the solver, Tension and Rest Scale count too. Nothing else writes a named attribute: events, Spawn
  inheritance and game parameters only fill the fixed ones.
- A material link to it gets a word past the last one, which reads 0. A Particle Field of it gathers the count alone, so its
  Influence stays and its value is 0.
- The compiled metadata lists the names (`unwrittenAttributes`). The statistics, MCP and the attribute list in the Inspector show them.

Part b is in. Every card of a GPU Particle reads each named attribute in its Render Graph, and Procedural Materials of sprites,
models and ribbons in their links. The points of a ribbon carry the attributes that are read
([ribbon-materials.md](ribbon-materials.md), "GPU ribbons"):

- Render Particle Custom on GPU particles keeps the **name** and the type of the attribute. Its pin has the attribute's type; a
  Bool is a Float, 1 or 0. It follows a rename and a change of type in the GPU Particle; wires that no longer fit go.
- Whole numbers (Int, UInt) are not offered there and not passed to a model's material: the GPU evaluator has no operation that
  makes a Float of them. The materials of sprites and ribbons can read them.
- A material link names its attribute by key (`GpuCustom:<key>`), Custom0..2 too. A model passes it through its Render Graph, up
  to 12 values (#337).
- A parameter of a material without a link reads the attribute with its own name and number of values. When there is none,
  compiling refuses it and names the parameter. It never reads a word by its number, and never 0 without a message. A metaball's
  material can have no such parameter.
- There is no reader for the old slot numbers. Compiling refuses them, and the attribute is chosen again by its name. A link that took
  several numbers at once needs one Float2 or Float3 attribute.

Part c is in: `Custom0..2` are out of the fixed list. The first named slot of a packet is 9, and lane 3 of `sizeRotation` and lanes 2
and 3 of `seedAlive` are free. A new GPU Particle has no custom attribute until the author adds one. A project that lists
`Custom0..2` has three named attributes with these names; their keys, and so its material links, stay as they are. The number check
of a particle (it dies when a value is not finite) covers the fixed attributes only, as it always did for the named ones.

**Limit:** 32 rows (512 bytes) a particle, `gpu-particle-stride` in `Editor/Assets/Limits/Limits.json`. The old plan said 256, but an
existing test program has 83 named words (412 bytes today, 400 in the new layout). See question 2.

### 3.5 How the readers find their values

One generated file, `GpuShared/GpuLayout.generated.lsl`, gives functions: load row 0, load row 1, load velocity (or its
default), load a named value, store a row. No shader writes a row number or a byte offset itself.

| Reader | What it needs |
|---|---|
| Particle and Render Graph interpreters | keep their local struct of today; only load and store change, so the cost of an instruction does not change. A Render Graph loads only rows that its packet reads |
| Sprite and model instances, metaballs, Unreal billboard, Unity sprite pass | rows 0 and 1, plus V and C if stored |
| Materials with named attributes | the word number from the material binding |
| Constraints (#193) | row 0, Velocity, its reserved words. A project shader (#326) includes the generated file |
| Topology, Field gather and reduce, Point Set publish, sort | rows 0 and 1; V, C or one named value only when asked for |
| Blending (fixed step) | all rows, but it blends only the fixed values, as today |
| Events (#212) | two records with all four fixed rows for each slot (§3.3) |
| Live list (#309) | row 1 only (Lifetime) |
| Godot materials | still read a texture with today's shape (5 texels, then named words). The publish pass unpacks the record, so the Godot materials change little |

### 3.6 Pools, batches, CPU

- **Pools (#278)** are keyed by the program content. The layout comes from the program, so all slots of one pool have the
  same layout. Two programs with different layouts never share a pool; today two different programs do not share one either.
- **Batches of GPU systems (#274)** are batches inside a pool, so they need nothing new.
- **Uploaded CPU particles (#394)** have only the rows that the draw reads, dense. `Layout.json` (`upload`) says which attribute is in
  which row; the generator writes the function that packs them, the one that reads them in a shader, and the list of what a packet may read. The values of the CPU that the
  packet reads (`cpuInputs`) are named attributes in rows behind them.

  | Row | x | y | z | w | There when |
  |---|---|---|---|---|---|
  | 0 | Position | | | Age | always |
  | 1 | Lifetime | instance random | Size | | always |
  | V | Velocity | | | Rotation | the packet reads Velocity or Rotation |
  | C | Color | | | | the packet reads Color |

  That is 32 to 64 bytes for each particle instead of 80, before the named rows. Core works the rows out from the packet when it loads the program
  (`CpuSpriteGpuProgram::particleLayout`), so the package does not change. The word goes to the kernels as the constant
  `ParticleLayout`. Since stage 4 it is the word of §3.1 with bit 8.
  - **The instance random value** has the lane of Seed. The seed of a CPU particle is never read there: its Render Graph reads Seed as
    a named attribute. So no word of Custom1 is needed.
  - **Alive:** only living particles are uploaded, close together, so the shader does not look for it. A living CPU particle with a
    Lifetime of 0 keeps its value.
  - **A packet that reads Seed or Alive** cannot have an uploaded particle. The converter then leaves the draw on the CPU
    path and names the node in the reason; Core refuses such a package when it loads. All packages of our samples and tests load.
  - **A row that is absent** reads its default (Velocity and Rotation 0, Color 1). Nothing but the packet reads those attributes.
  - **Batches of several effects (#265):** all members of a batch run the same Render Graph packet, because its hash is part of the
    batch key. So they have the same rows, and the number of batches does not change. Nothing new goes into the key.
  - **Buffers of rows:** every particle buffer has elements of 16 bytes (`uint4`), so one kernel reads both forms. A shader source still
    loads a `LiberaParticle`; the resource has `"rows": true` and, for these kernels, `"layout": "ParticleLayout"` (`shader-sdk.md`).
- **CPU particles** keep their columns. The CPU and GPU sides share names, types and defaults, not bytes.

### 3.7 Other layouts we looked at

| Idea | Why not |
|---|---|
| Keep 80 bytes, only make it declared | no gain: the samples would be 80 to 144 bytes |
| Offsets for every attribute, packed without fixed places | same 64 bytes, but each read needs a table |
| A buffer of single words | simple, but four loads where one is enough. Not measured |
| 16-bit colour and size | saves 8 to 12 bytes, but changes results. It could come later as an option; not part of this work |
| One column for each row inside a slot (all row 0, then all row 1) | may be faster for kernels that read only rows 0 and 1, slower for drawing. Measure it in stage 7; the generated functions hide the choice |

## 4. Cost

### 4.1 Memory

Calculated with a script from the packages of the bundled samples (GPU programs only). "Today" is 80 plus `CustomData`.
"New" is stage 5. "Only read" also drops values that nobody reads (stage 6).

| Sample (program) | Particles | Today | New | Only read |
|---|---:|---:|---:|---:|
| GpuCurl100k | 100,000 | 80 | 64 | 48 |
| GpuCurlTurbulence | 4,096 | 80 | 64 | 48 |
| GpuCameraSnowFollow | 4,096 | 80 | 64 | 64 |
| GpuCameraDustAhead | 2,048 | 80 | 64 | 64 |
| GpuFluidVelocity | 2,048 | 80 | 64 | 48 |
| GpuCollideDebris | 1,024 | 80 | 64 | 64 |
| GpuCollideSplash | 256 | 80 | 64 | 64 |
| GpuEventRockets (sparks; the check graph) | 512 | 80 | 64 | 48 |
| GpuEventRockets (rockets) | 64 | 80 | 64 | 64 |
| GpuGlowTrails (sparks) | 1,024 | 80 | 64 | 64 |
| GpuGlowTrails (heads, Custom0) | 16 | 80 | 64 | 64 |
| GpuStandardModules | 16 | 80 | 64 | 64 |
| GpuDecalSplats | 16 | 80 | 64 | 64 |
| GpuDriftHome (Home) | 512 | 92 | 80 | 80 |
| GpuPointSetMorph (Home, Target) | 4,096 | 104 | 96 | 80 |
| GpuLogoMorph (4 named) | 4,096 | 136 | 128 | 112 |
| **All, at full capacity** | | **9.77 MiB** | **7.95 MiB (-19 %)** | **6.19 MiB (-37 %)** |

GpuCurl100k is 78 % of this total. "Only read" counts what the Spawn, Update and Render Graph packets read. It does not
count fixed readers such as topology, metaballs, Fields and material links, so some values in that column can be too low.

A rope or cloth with the solver's 21 words (no tension, no rest scale, no rotation): 164 to 144 bytes, calculated by hand.

### 4.2 Speed: what should get faster

Not measured, except for the trial in §4.5. These are only the bytes that move.
- A live particle in one Update: 80 read + 80 written today, 64 + 64 new, 48 + 48 with "only read" (named values extra).
- A dead slot in Update: the whole record today (the code loads it, then tests Alive; a compiler may load less), one row of 16 bytes new. This helps
  pools with many empty slots until the live list (#309) comes, and the list itself.
- A named Float4: four loads today, one new.
- Pool clears, copies and blending move fewer bytes, and there is one buffer less to copy and bind.

### 4.3 Speed: where it could get slower

| Risk | How we avoid it |
|---|---|
| A kernel loads whole rows but needs one value (sort and the live list need only Position or Lifetime) | load one row at a time; never load "the particle" outside the interpreter |
| Effects with many named attributes: the fixed values are further apart in memory, so a draw or sort touches more memory | no draw kernel loads named rows it does not need. If measuring still shows a loss, use columns (§3.7) |
| Writing one lane of a row needs a read first | the packing puts large values in full rows; the interpreter holds rows V and 1 already. Only small named values and the solver's link words need it; write those grouped by row |
| A test for "row V stored?" in each kernel | the flag is the same for the whole dispatch, so it is a cheap branch, not one for each particle |
| The solver reads and writes many named words in each pass | keep its words in full rows: links 2 rows, rest lengths 2 rows, last position and id 1 row |
| Longer shader compile (the interpreter is already large) | the load and store functions are called from one place each; measure FXC time before and after |

**Rule for landing stages 4 and 5: no measured case gets slower.** A case that does is fixed or reported to the user with
numbers before it lands.

### 4.4 What to measure, and how

- **Cases:** 100k particles (memory speed); 64 copies of one small effect (pools); the sparse case with many dead slots from
  #309; a rope and a cloth (solver); many named values; sprites with sorting on.
- **Value:** ms per frame after warm-up, and the CPU part of it. Unreal and Unity are timed without a view and, with `--drawn`,
  with one; Godot always draws.
- **How:** stage 0 makes the baseline. Then old and new builds in turns, at least four runs, on Unreal, Unity and Godot,
  under the measure lock, with nothing else running.
- **Same result:** for each case, compare the logical values (position, age, ... by name) of old and new bit for bit, at a
  fixed time step.

**Stage 0, the script:** `Tools/Benchmarks/measure-gpu-live.py` (`--help` explains the options). Its default plan is this table.
The number of living particles of each case is steady for the whole run; a case whose particles come and go would compare two
moments, not two builds. For this reason the list has fixtures in place of two samples: the 12 s particles of `GpuCurl100k` meet a
ring that turns in 8 s, so their number goes up and down, and `GpuLogoMorph` is empty after 6 s.

| Case | Package | Children |
|---|---|---|
| memory speed 100k | `gpu-live-100000-100-curl`: the curl Update, 95 % alive | 1 |
| lane operations 100k | `gpu-live-100000-100-math`: an Update of operations that run lane by lane | 1 |
| small effects x64 | `gpu-live-256-100` | 64 |
| dead slots x1, x60 | `gpu-live-16384-1` | 1, 60 |
| dead slots x60 heavy Update | `gpu-live-16384-2-curl` | 60 |
| solver rope, solver cloth | the fixtures of `--gpu-constraint-fixtures` (32 and 64 particles) | - |
| many named values | `gpu-live-named`: `GpuLogoMorph` with 16,384 particles that stay | - |
| sorted x16 | `gpu-children-sorted`, sorted by view depth | 16 |

- **Baseline:** `--runs 4 --drawn` on one build.
- **Old against new:** `--base <checkout>` with the base's own test binary, fixtures and engine builds. Each build converts its own
  packages, because from stage 3 on the old build refuses new ones. The builds take turns, and the order changes at each run. The
  table shows new - base with its 95 % interval over the runs.
- The sort runs only when something is drawn, so on Unity and Unreal the last case needs `--drawn`.
- The base must have this version of the engine tests, so stage 0 lands before the stages it measures.

### 4.5 Measured: 96 bytes against 80

The question was whether the size of the record costs time at all. A trial build got one more row of 16 bytes that nobody uses. It
was loaded, stored, blended and copied like the other rows (checked in the compiled shaders of Unity and Godot). Everything else was
the same commit. The trial was thrown away.

**Measured** (2026-12-20; measure lock, quiet machine, Windows, RX 6700 XT; Godot 4.8, Unity 6000.3, Unreal 5.9; 4 runs of each build
in turns, Spawn as shipped; ms per frame, the middle of the runs, and the mean difference with its 95 % interval; "~" = cannot be
told from zero). Godot draws, Unity and Unreal only simulate.

| Case | Godot: 80 bytes | 96 bytes cost | Unity: 80 bytes | 96 bytes cost | Unreal: 80 bytes | 96 bytes cost |
|---|---:|---:|---:|---:|---:|---:|
| cheap Update, 983,040 slots | 7.943 | +0.074 ± 0.095 ~ | 1.143 | **+0.073 ± 0.035 (+6.4 %)** | 1.226 | **+0.136 ± 0.020 (+11.1 %)** |
| cheap Update, 262,144 slots | 2.661 | +0.018 ± 0.057 ~ | 0.371 | +0.005 ± 0.017 ~ | 0.666 | **+0.043 ± 0.020 (+6.4 %)** |
| memory speed 100k | 0.979 | +0.008 ± 0.020 ~ | 0.391 | **+0.004 ± 0.003 (+1.1 %)** | 0.696 | **+0.032 ± 0.008 (+4.6 %)** |
| small effects x64 | 0.593 | +0.002 ± 0.011 ~ | 0.925 | +0.003 ± 0.013 ~ | 0.731 | +0.003 ± 0.002 (+0.4 %) |
| dead slots x60 | 1.875 | **+0.127 ± 0.095 (+6.8 %)** | 1.882 | not usable | 0.803 | **+0.033 ± 0.005 (+4.1 %)** |
| many named values | 0.487 | +0.002 ± 0.017 ~ | 0.522 | -0.000 ± 0.018 ~ | 0.651 | +0.003 ± 0.046 ~ |

- The cost is in the wait for the GPU, not in CPU time. It shows with many slots, also when most of them are dead. Small effects do
  not notice it.
- Unity's dead slots jumped between about 1.2 and 1.9 ms inside the runs of both builds (-0.298 ± 0.566), so that cell says nothing.
- In Godot most of the frame is drawing, which hides a small difference.
- This is the cost of 16 bytes **more**. It makes a gain from 16 bytes **less** (stage 4) likely, but does not prove it: stage 4 is
  measured again with the same cases.

### 4.6 Measured: operations that run lane by lane

The same stage of work made the interpreter's lane by lane operations smaller (one loop instead of a copy for each lane). It changes
no result and no bytes. Old against new, same machine and day, 4 runs of each build in turns, Spawn with a thread for every slot:

| Case | Godot | Unity | Unreal |
|---|---:|---:|---:|
| lane operations 100k | 1.057 → 0.992 ms (-6.2 %) | 0.516 → 0.465 ms (-10.1 %) | 0.928 → 0.770 ms (-17.0 %) |
| memory speed 100k | 0.979 → 0.954 ms (-2.8 %) | 0.399 → 0.405 ms ~ | 0.831 → 0.703 ms (-14.9 %) |
| solver rope | 0.426 → 0.435 ms ~ | - | - |
| solver cloth | 0.540 → 0.544 ms ~ | - | - |
| dead slots x60 | 1.748 → 1.720 ms ~ | - | - |

Percent is the mean of the runs' differences. A "-" was not run.

## 5. One definition, generated copies

**Source:** `Editor/Assets/Gpu/Layout.json` (JSON with comments, like the other definitions). It holds the rows, the fixed attributes
(name, type, row, lane, default, slot number), the bits of the layout word, the limit, packet header word numbers and the
instruction size.

**Generator:** `Tools/Write-GpuLayout.py`, with `--check`, in the style of `Write-VmOperations.py`; shared parts go to
`Tools/liberatools`. Generated files are committed.

| Output | Contents |
|---|---|
| `Core/include/liberafx/engine/Gpu/LbGpuLayout.generated.h` | constants, offsets, read and write functions; used by Core, Unreal and Godot |
| `Core/Shared/Shaders/GpuShared/GpuLayout.generated.lsl` | struct, get and set functions |
| `Core/Shared/Shaders/GpuShared/GpuInstructions.generated.lsl` | instruction names, from `Operations.json`; made by `Write-VmOperations.py` |
| `Core/tests/Gpu/GpuLayoutShader.generated.h` | the same as C++, for the native tests that compile shader modules |
| `Converter/Gpu/GpuLayout.generated.cs` | the fixed attributes, slots, struct |
| `Plugins/Unity/Runtime/Gpu/LiberaGpuLayout.generated.cs` | the same for the Unity package, and the C# type of one particle |
| `Plugins/Godot/Tests/gpu_particles.generated.gd` | read functions for the Godot smokes |

The engine shaders are then generated from the `.lsl` as now.

**Stays by hand:**

| Part | Check in CI |
|---|---|
| C ABI (`Gpu.h`) | `static_assert` against the generated header |
| The packing rule for named attributes: the converter packs, Core checks | a native test compares both for every sample and a list of edge cases |
| CPU upload structs | `static_assert`; native test reads them with the generated reader |
| `LiberaGpuBillboard.usf`, `LiberaGpuModelSceneWriter.usf`, Unity sprite pass | include the generated shader file |
| Tests that decode bytes | they use the generated read functions; `--check` scans the tests too |
| New literals | the generator's `--check` scans Core, engine code and shaders for the old struct name and `* 80`, with a short list of allowed places |

**Table hash.** The instruction table hash of #294 covers the number 80. It will cover the text of the layout definition
instead. The rows of one program are in its packet (word 52), not in the hash.

## 6. Formats and existing projects

Before the first release we keep every format at version 1 and have no readers for older forms
([format-versions.md](format-versions.md)).

- **Packages (`.lfxp`) and GPU files:** must be converted again in stages 3 to 6; engine projects import them again. The
  table hash refuses an old package with a clear message. Stages 1 and 2 change no package.
- **Projects (`.lfxproj`):** open without a change. The listed fixed attributes are ignored if the type is right;
  `Custom0..2` in the list become named attributes with the same name, and graphs already read them by name. This is the
  normal rule for named attributes, not a reader for an old form.
- **The one thing to choose again** is a slot number in a GPU renderer: in a Render Particle Custom node and in a material link
  (question 1). No bundled sample or past asset has one (searched by its type id).
- **Past assets:** the 18 frozen GPU projects are not edited. Their `expected.json` holds the package
  size and hash (in its `info` part), which change; recording them again follows the rules of [past-assets.md](past-assets.md).
- **After the first release (read from the code, not tried):** the rows can still change without breaking packages. A packet names the
  fixed attributes by slot number and has no byte offset of the record. `particleStride` and the layout word tie a package to the rows; a later
  Core can work both out from the write instructions, as it does for checking. Stages 3c and 5 are harder:
  the slots of Custom0..2 go, and named attributes are stored as word numbers in instructions, material links and the solver's data.
  Each of these places needs a translation at load. If stages 3c and 5 are wanted, before the release is cheaper.
- **Custom engines** that read the buffer themselves must use the new header and the C ABI function. We write this in the
  release notes and in `site/custom-engine.md`.

## 7. Stages

**Status of stage 1:** the record has one definition and product code uses the generated names. Still by hand until #318 has
landed: the struct and the attribute list in `Converter/Gpu/Model.cs`, the instruction numbers in shaders, the number 80 in
`Write-VmOperations.py`, and the packet header words and the instruction size, which are not in `Layout.json` yet.

**Status of stage 2:** only generated code knows the rows. The generator writes these, and its `--check` finds code that does
not use them, tests included:

| Where | What to use |
|---|---|
| Shaders (shared modules, Unity, Unreal) and Godot's hand-written GLSL | `LiberaParticleGet<Name>(p)`, `LiberaParticleSet<Name>(p, value)`, `LiberaParticleEmpty()`; `LiberaParticleAttribute(p, slot)` and `LiberaParticleSetAttribute(p, slot, bits)` for a slot number of a packet |
| C++ (Core, Unreal, Godot, tests) | `readGpuParticle(buffer, index)`, `writeGpuParticle(buffer, index, values)`, `gpuParticleCount(bytes)` in `LbGpuLayout.generated.h` |
| Unity C# | `LiberaGpuParticle` with the properties `Position`, `Velocity`, `Color`, `Size`, `Rotation`, `Age`, `Lifetime`, `Alive`, `Seed`; its fields are private |
| Godot smokes | `gpu_particles.generated.gd` |

The old names, for code that has to move to the new ones:

| Old row or field | Shaders: `LiberaParticleGet…` / `Set…` | Unity C# | C++ `LbGpuParticleValues` | Godot smokes |
|---|---|---|---|---|
| `positionAge.xyz` | `Position` | `Position` | `position[3]` | `position()` |
| `positionAge.w` | `Age` | `Age` | `age` | `age()` |
| `velocityLifetime.xyz` | `Velocity` | `Velocity` | `velocity[3]` | `velocity()` |
| `velocityLifetime.w` | `Lifetime` | `Lifetime` | `lifetime` | `lifetime()` |
| `color` | `Color` | `Color` | `color[4]` | `color()` |
| `sizeRotation.xy` | `Size` | `Size` | `size[2]` | `size()` |
| `sizeRotation.z` | `Rotation` | `Rotation` | `rotation` | `rotation()` |
| `sizeRotation.w` | (free since stage 3c) | | | |
| `seed`, `seedAlive.x` | `Seed` | `Seed` | `seed` | `seed()` |
| `alive`, `seedAlive.y` | `Alive` | `Alive` (bool) | `alive` (bool) | `alive()` |
| `spare0`, `spare1`, `seedAlive.zw` | (free since stage 3c) | | | |

`Position` and `Velocity` have three values now. A test that read the age or the lifetime as their fourth value gets 0 in
Unity without an error (`Vector3` becomes `Vector4` by itself): read `Age` or `Lifetime`. In a C++ test, fill an
`LbGpuParticleValues` and write it with `writeGpuParticle`.

**Status of stage 4 (2026-12-30):** the record has the rows of §3.1.

- **One definition:** `Layout.json` says which attribute is in which lane and which rows can be absent. The generator writes the load and the store of a
  particle, the layout word, the event copy and the readers of C++, C# and GDScript. Its `--check` also finds code that has the bytes of a particle or a bit of the word
  by hand.
- **In a shader** the value of a particle (`LiberaParticle`) stays what it was, with Alive. Only loading and storing changed: `"rows": true` with
  `"layout"` in the resource (`shader-sdk.md`).
- **Alive** (§3.3): a dead particle is stored with a Lifetime of 0, and loading makes Alive from it.
- **Readbacks for tests** give every row (`fullGpuParticles`), so a test does not know the rows of a program. Each engine does this at one place.
- **How it was checked:** the shader text of the simulation and the Render Graph, before and after, compiled as C++, ran over every program of the samples and
  the fixtures (160 steps, with steps of 0 s, long ones and spread births), and over the cases of §3.3 with each layout. Values, events and drawn rows had the same bits.
  `liberafx_gpu_particle_record_tests` keeps the cases.
- **Bytes:** the programs of the samples store Velocity and Color, so all go from 80 to 64 bytes. Fewer need stage 6.

Godot's texture for drawing has five texels a particle in an order of its own; it is a separate format and did not change.

**Status of stage 5 (2026-12-30):** built as planned here; the times are not measured.

- **Place.** A named attribute has slot 9 + its word **in the record**, counted from the start of the particle. The row count in the layout word includes the named
  rows, so the size of a particle and of its buffer needs no second number. Header byte 52 is the layout word and nothing else.
- **Order.** `GpuParticleRecord` is the one place that gives the words: largest first, then id, none across a row, behind the fixed rows. Core
  (`LbGpuNamedRows.h`) takes the words from the instructions, checks that none cross a row or lie on each other, and works out the count of rows again.
- **Open:** the free lanes of row V. A store of the whole fixed part writes them, so the word would need to say that Velocity or Rotation is not stored.
  16 of the 17 GPU programs of the samples store no Rotation, so one lane is free there. One number in it would take a row from GpuFireworks (80 to 64), GpuPointSetBand
  (112 to 96) and SparkPortal (96 to 80): 1.2 MiB of 24.6.
- **Memory**, counted in the packages of the samples of 2026-12-30 (the table in §4.1 has the samples of the plan). The other 10 programs have no named attribute and stay at 64.

  | Program | Particles | Before stage 4 | Stage 4 | Stage 5 |
  |---|---:|---:|---:|---:|
  | GpuFireworks (one of four) | 1,024 | 80 + 4 | 64 + 4 | 80 |
  | GpuRibbonDust, GpuRibbonSleeve | 70,000 each | 80 + 12 | 64 + 12 | 80 |
  | SparkPortal (three) | 71,680 | 80 + 20 | 64 + 20 | 96 |
  | GpuPointSetBand | 3,600 | 80 + 36 | 64 + 36 | 112 |
  | **All 17 programs, at full capacity** | | **28.3 MiB** | **23.2 MiB** | **24.6 MiB** |

  A few single numbers do not fill a row of 16 bytes, so these programs have 4 to 12 bytes more than after stage 4. What they get for it is one buffer less and one load for a row.
- **Shaders.** A resource of rows has an access to one row (`LIBERA_LOAD_ROW`, `LIBERA_STORE_ROW`, `shader-sdk.md`) besides the one to the struct. `GpuParticle` (Spawn
  sets the rows to 0), `GpuRenderGraphEval`, `RibbonPointValues`, `GpuFieldGather` and `GpuConstraint` use it; the blend and the batch copy whole records.
- **Uploaded CPU particles** have their named words in the same rows (`LbCpuSpriteUpload.h`, `CpuSpriteGpuProgram`).
- **Materials** read a row of the particle: `LiberaGpuParticleCustom.hlsl` (Unity), the snippets of `Procedural` for Unreal, `LgpkPublish.glsl.inc` (Godot).
- **Limit.** `gpu-particle-stride` (512 bytes) replaces the limit on words. The converter refuses more, and Core too. A Constraint takes 64 bytes, so a particle
  has room for six of them; before it was eight.
- **Storage buffers.** One less in each kernel that bound `CustomData` (counted in the shader manifests; in brackets the written ones, which Direct3D 11 limits to 8): `GpuParticle` 8 (4),
  `GpuConstraint` 7 (4), `GpuTopology` 9 (5), `GpuTopologyCustom` 10 (6), `GpuRenderGraph` 4 (2), `GpuRenderGraphBatch` 6, `GpuFieldGather` 2 (1). Vulkan promises only 4 in a stage, and 30 with
  the Roadmap 2022 profile; both cards of our PC say 4,294,967,295. So stage 5 takes one away and is needed by no device that we know of.

- **How it was checked:** as stage 4: the shader text before and after, compiled as C++, ran over every program of the samples and the fixtures with their Render Graphs, over the
  Render Graphs of uploaded CPU particles, and over the cases of §3.3 with each layout and seven sets of named attributes (all types; up to 28 Float4). The solver and the points of
  a ribbon ran the scenes of `liberafx_constraint_parity_tests` and `liberafx_ribbon_loop_tests`. All values, events and drawn rows had the same bits. `liberafx_gpu_named_attribute_tests`
  keeps what Core refuses.
- **What that did not see (2026-12-30):** the rig gives a kernel its buffers by name, so it says nothing about what an engine binds. Godot lends its own buffers to a module by the
  number of the resource, and two of those numbers were still the ones before `CustomData` went: the Render Graph wrote into a buffer that nothing read, and no sprite was drawn.
  The numbers are now names out of the generated header of the module (`GpuRenderSlot::Outputs`), a plain number does not compile, and Core's tests check that a list binds
  every buffer it makes at the place it names (`WorkListSlots.h`). Unity and Unreal take these buffers from the list and have no such numbers.

Places with the size written by hand that the trial of §4.5 had to change too: `Write-VmOperations.py`, `Converter/Gpu/Model.cs`,
`Renderer.h`, the words of a CPU sprite (also `Renderer.h`, and Unity's `LiberaFxNativeCpuSpriteGpu.cs`), and a few
tests.

Each stage can land alone, with all tests passing on Unreal, Unity and Godot.

| Stage | Content | Bytes change | Needs an answer |
|---|---|---|---|
| **0** | Baseline: the cases of §4.4 as repeatable runs (the script is ready), numbers for today's code | no | no |
| **1** | `Layout.json` with **today's 80 bytes**, generator, instruction names in shaders; every struct copy and literal 80 / 68 in product code uses the generated names. This is #291 stage 1b | no | no |
| **2** | All shaders read and write through the generated functions; one read helper for each engine's tests and readbacks | no | no |
| **3** | Custom0..2 become named attributes (converter, editor, materials, Render Particle Custom, MCP, docs). Their three words stay unused in the record. **In** | packages | 1 |
| **4** | The new rows: 64 bytes or less, Alive without a word, optional rows, the layout word. Named attributes still in `CustomData`. **In** | yes | no |
| **5** | Named attributes join the record; `CustomData` goes away; solver, Fields, materials. **In** | yes | 2 |
| **6** | Values nobody reads are not stored, if stage 0 and 4 numbers show it is worth it | yes | 3 |
| **7** | Final timings, the column test (§3.7), limits page, docs in English and Japanese, operator skill | no | no |

Stages 0 to 5 are in.

How we know a stage is right:
- Stages 1 and 2: the buffers are equal byte for byte to the code before (existing readback tests), and
  `shaders --verify` passes. The compiled shader of stage 1 should not change; compare it.
- Stages 3 to 6: the logical values are equal bit for bit (§4.4), and the picture tests pass.

Stages 4 and 5 touch all three engines at once, because the shaders are shared. To keep them small, stage 2 must be complete:
then stage 4 changes the definition, the generated functions, buffer sizes, the event copies and the CPU uploads.

## 8. Work in flight

| Work | Files we both change | Order |
|---|---|---|
| `feat/309-spawn-range` (stage 1 of #309; not in batch/13) | `GpuParticle.lsl` and `.shader.json` with their generated files, `LbGpuBatch`, GPU dispatch and pool files in Unreal, Unity and Godot | it lands first; our stages 1 and 2 start on top of it |
| #309 stage 2 (live list) and stage 3 (Render Graph) | the same kernels; a new module that reads Alive of every slot | best after our stage 2, so it uses the generated functions and stage 4 does not touch it. If it lands earlier, we change one reader |
| `feat/318-operator-table` (not in batch/13) | `Operations.json`, `Write-VmOperations.py`, `Converter/Gpu/Model.cs`, `GpuRenderGraph.cs` (moved to a second file), `shared-contracts.md` | it lands first; our stage 1 changes the same generator |
| #308 (`fix/unreal-compiling-material-308`) | none: it changes Unreal material refresh and tests. `test-features.json` only | any order |
| #320, #293, #326 (node packs, project shaders) | they use the definition | after stage 1; a project shader that reads particles after stage 2 |
| #277 | not checked | coordinator decided: after this work |

Stage 0 and the new files of stage 1 (definition, generator, outputs) meet no one. The replacement part of stage 1 waits for
the two branches above.

## 9. Not checked

- The speed of the new record. Only §4.5 and §4.6 are measured; every other speed sentence is an expectation.
- The "only read" column does not know the fixed readers (§4.1).
- How uploaded CPU particles with a Lifetime of 0 or less behave today.
- One kernel for both records before stage 4 (§3.6): a buffer whose elements have 80 bytes cannot be read as rows of 16 bytes in every
  engine. Either the GPU pools become buffers of rows too, or the kernels get one variant more until stage 4.
- Whether the shader SDK can write one lane of a `uint4` row in all three engines. The plan does not need it; it would save the
  read before a small write.
- Godot kernels with more than 128 bytes of constants: we suppose they use a uniform buffer.
- The Debugger and Live Game views, and private copies of the record in other repositories or user code.
- The search looked for the names and numbers listed in §2. A place that uses another form (for example `20` words or
  `0x50`) could be missing. The trial of §4.5 found five of them in Unity and Unreal, which are fixed. The byte-for-byte tests
  cannot find such a place while the record has 80 bytes; a build with another size does.

## 10. Questions for the user

**1. The Render Particle Custom node on GPU particles: how does it choose a value?**
**Decided (user, 2026-12-20): A, by name.** CPU particles keep their numbers. There is no reader for old numbers: the script of §6
converts them once. The options were:

Today it has a number, 0 to 2. After this work there are only named attributes.
- A. The node gets a list of the particle's named attributes, and you choose by name. Number 0 of an old node becomes
  the name `Custom0`; if the particle has no such attribute, it shows an error. CPU particles keep their numbers (until #359: [particle-attributes.md](particle-attributes.md)).
- B. Keep the number: it always reads `Custom0`, `Custom1` or `Custom2`.
- C. Remove it from GPU Render Graphs and use another node for named attributes.
- *Recommended: A.* It can read every attribute, also colours and vectors, and old graphs still work.

**2. How large may one particle be?**
- A. 512 bytes. An effect with about 110 named numbers still works.
- B. 256 bytes, as the old plan said. This protects against slow effects, but refuses some that work today.
- C. No limit except the total memory limit of 256 MiB for each system.
- *Recommended: A.* Nothing that we know of today would be refused, and it still stops mistakes.

**3. May we leave out values that nobody reads?** (stage 6 only)
Example: GpuCurl100k calculates a velocity but no node, renderer or material uses it later. Leaving it out saves 16 of 64 bytes
for 100,000 particles.
- A. Yes, always. The effect looks the same. Debug views and code that reads the buffer show the default value (0) for it, with
  a note "not stored".
- B. Yes, but only in exported packages; the editor preview stores everything.
- C. No.
- *Recommended: A,* if the timings show a gain. B means the preview and the game do not run the same thing.
