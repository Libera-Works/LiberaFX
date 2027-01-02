# Shared materials and named material parameters

Issue #300. Status: design, 2026-12-18; stages in §9. The decisions this follows are in
`.agents/skills/liberafx-design-decisions/references/drawing.md` (*Materials*).

## 1. Goal and contract

A material object made per effect stops the draws of one template from merging (#265). So:

- **Core / compiler** say which values a draw passes to its material, under which full name, and whether each one is
  constant, per effect or per particle.
- **Engines** make one material object per (source material, constant values, textures) and carry every other value in
  instance data.
- With no parameter wired, nothing changes: the material reads its own default.
- A name missing from the lists is an error naming the parameter, never a silent zero.
- The user's material asset is never changed (only the decided Unreal *Used with Instanced Static Meshes* flag).

**What sharing does and does not merge.** One shared material object is needed for a merge, not enough for one: draws
merge where `draw-batching.md` (CPU sprites) and the engine (opaque instances) already can. This issue removes the
material as the reason they cannot.

## 2. Inventory (batch/11)

*Constant* = the same for every effect of the template. Paths are short names under each integration.

### Unreal (`UMaterialInstanceDynamic::Create`)

| Place | What it sets | Replacement |
|---|---|---|
| `MakeSpriteMaterial` (CPU, GPU sprites, GPU procedural models) | constant: white texture, soft particles, metres per unit, textures, input defaults. Per effect: procedural program, its time and textures | constant set → shared; procedural → §3.2 (CPU sprites done) |
| `MakeModelMaterials` (CPU, GPU models) | constant: textures, input defaults. Per effect: wired inputs (`UpdateModelMaterialInputs`) | shared unless an input is wired; wired → own instance + reason (§6), or a named parameter |
| `MakeDecalMaterial` | constant only (the colour is the component's `DecalColor`) | shared |
| `MakeMetaballMaterial` (metaballs, ribbon surfaces) | constant, wired inputs, procedural | as sprites / models |
| `FLiberaRibbonRenderer::Create` | texture, wired inputs, procedural | as metaballs |
| `UpdateCpuProceduralModel` (CPU Procedural Models, instanced since #285) | per effect: program, time, texture | stage 7; one per effect, shared by its views |
| `LiberaCpuSpriteBatches` | one per batch: the members' values texture | stays: per batch, not per effect |

### Unity (`new Material`)

| Place | What it sets | Replacement |
|---|---|---|
| `LiberaFxSpriteMaterialInstance` (engine material copy) | `enableInstancing`, GPU keyword | shared per (source, keyword) |
| same (built-in, procedural) | constant: blend, soft particles. Per effect: pixel program, time, textures | blend and soft set → shared; the program → the draw's property block |
| `LiberaGpuParticleRuntime.Model` (slot copies) | `enableInstancing` | shared per source |
| `ConfigureProceduralModel`, `LiberaFxCpuModelRenderer`, `LiberaFxMetaballMaterialInstance`, `LiberaFxRibbon`, `LiberaGpuTopology` | constant: blend, cull. Per effect: pivot, emission, texture, program | blend and cull → shared; the rest → property block |
| `LiberaFxDecalProjectors` | colour, one copy **per decal** | §3.3 |
| `LiberaFxDrawOrderMaterials`, `LiberaFxRenderTargetMeshDraw` | queue / blend, per source | already per source: they shrink with the sources |
| `recordedMaterial` (Selected), Fluid 2D / 3D, slot sprites, depth | test-only, or one simulation's own textures | stay: nothing to merge |

### Godot (`duplicate()`, `instantiate()`)

| Place | What it sets | Replacement |
|---|---|---|
| `makeMaterial` (CPU sprites, GPU sprites) | constant: parameters, soft particles. Per draw: the channel texture | shared when the material takes no per-draw texture (any non-`ShaderMaterial`); otherwise §3.4 |
| `applyMaterials` (models) | constant textures; inputs; also duplicates the **mesh** | shared material and mesh unless an input is wired |
| `prepareGpuModelInputMaterials` | wired inputs | own instance + reason |
| `prioritized` / `prioritizedMesh` | render priority, per draw | shared per (source, priority) |
| GPU sprites / topology / metaballs / LOD Fade variants | the draw's data textures and layout | §3.4 |

## 3. Replacement

### 3.1 The shared cache

One cache per engine, the same rule: key = source object + every value set on the copy (parameter name, type, value
bits, texture identity) + what the engine needs on it (keyword, queue, priority). Entries are reference counted and
freed with the last user. Only constant values may be set, and only when the entry is made; code that wants to change a
shared material later is a bug. If the source asset is edited, entries follow it as the engine's own instances do
(Unreal: by parent; Unity and Godot: re-copied when a draw next takes the entry).

An engine looks with the values and makes a material only when it finds no equal one, so the start of a further effect makes none.
A draw that sets a value later (a wired input, a pixel program, the model of a Procedural Model) asks for its own material at the
start. Unreal's cache does not hold its entries: only the draws do, so the garbage collector takes a material and its textures
after the last draw. The test `Libera.Render.SharedMaterialsOfEffects` plays effects twice and fails when one of them has changed a
shared material.

### 3.2 Procedural Materials

The pixel program, its textures and its time are per effect today.

- **Unity**: the program, its textures and emission go in the draw's property block (the same for the template), and the
  **local time** in the instance data of CPU sprites: lane y of the particle index vector (channel 21). Effects of one
  template started at different times therefore have the same batch key.
- **Unreal and Godot** have no per-draw way to set a texture on a shared material. The program texture is built from the
  package, so it is one per template (key: the operation bytes) unless an input is connected. CPU sprites carry the
  **local time** in their particle values: the x of the colour texel, which is free because a sprite's colour is the
  Render Graph's, in the instance. The material's time parameter is then -1 ("read it per particle"); a time of 0 or
  more is used as before (GPU sprites, slot draws). This needs no instance channel and no change to the instance writers
  (the first plan was channel 21). A program that does not read the time gets 0.
- The **evaluated texture** of a Procedural Material (its program drawn into a texture) is made only when something asks
  for it: a draw that runs the program in its pixels never does, and it cost every time-reading effect a pass per frame.
- In every engine, a texture another node generates per effect still keeps the draw apart, with the reason shown.

**Views and LOD Fade** (#285, quality-lod.md §8.2.9) never make a material. The value of a view is outside it: Unity the
draw's property block, Unreal Custom Primitive Data, Godot the instance uniform. A view's own copy of a draw uses the same
material: constant ones come out of the cache, and in Unreal and Godot a model's or metaball's wired or procedural one, and in Unreal a
sprite's wired one, is the first view's. Unity's are always the cache's, and a ribbon has one material in every engine. Whether a pixel
program *reads* LOD Fade is a constant of the program, so it is in the key (Unity) or in the shader (Godot): at most two
materials for equal other values. What keeps one material per view: a CPU sprite with a Procedural Material in Unreal and
Godot, whose particle values texture is a material parameter and is in each view's own order; and in Godot a CPU sprite with a
material that does not read the shared parameter texture (its `libera_sprite_data` and slots are such
parameters too). Each view's copy is a draw of
its own anyway, so sharing would save a material object and no draw.

**Which Unity draws merge after stage 2**

| Draw | Merges across effects |
|---|---|
| CPU sprites of the shared simulation, default or Engine Material | yes, as before (#265) |
| CPU sprites, Procedural Material without time or animated values | yes, as before |
| CPU sprites, Procedural Material that reads the local time | **new**: at any ages (the time was in the key) |
| CPU sprites whose program values or textures differ per effect | no: the program itself differs |
| Opaque CPU models on the per-particle route with one material and equal values | yes, as before |
| CPU models by vertex expansion, GPU sprites and models, ribbons, metaballs | no: each is its own mesh or indirect draw. They share the material object, so they cost no material each |
| Decals | §3.3 |

Property blocks take a renderer off the SRP Batcher. None of these draws was on it: sprites, GPU models and surfaces are
instanced or indirect draws, and CPU models already had a block for their colour.

### 3.3 Unity decals

A URP `DecalProjector` has no property block and no per-instance value: its material is the only way to give it a
colour. Decided (user, 2026-12-18): **one shared material per distinct colour** (8 bits per channel), capped; past the
cap a decal takes the nearest colour already there, and the statistics say so.

Done in `LiberaFxDecalColors`: at most 256 colours of one source material at a time, told apart in sRGB (what a screen
resolves; 8 linear bits are too coarse in the dark). A white decal draws with the source itself. A copy no decal uses is
recoloured for the next new colour, so decals that change colour make no new materials (16 such copies are kept); a decal in the nearest colour
takes its own as soon as there is room. The copies follow a source the game changes.
The sort order of a decal is in its material too (#647): a card that is not at order 0 has its copies with that order, white ones as well, and every
card with the same source and order shares them.

`_LiberaDecalColor` and the fade factor work as before. There is no extra interface for custom decals: a project that
wants to draw them its own way adds its own renderer card (user, 2026-12-18).

### 3.4 Godot per-draw textures

A `MultiMesh` instance has only `INSTANCE_CUSTOM` (4 floats: the colour), so channels 4 and up are a texture, and a
texture is a material parameter. One material for several draws therefore needs one texture for several draws:

- one channel texture per effect world, each draw owning a range of rows;
- the draw's first row as an `instance uniform` (a per-node value, not a material parameter).

This belongs to phase 2 of `draw-batching.md`; until then such draws share the shader, not the material.

## 4. Parameter lists

| | LIBERA's list | The project's list |
|---|---|---|
| Names | `libera.params/<Name>` | `<owner>.params/<Name>` |
| Channels | 0-31 | 32 and up, four per parameter |
| Source | `Core/Shared/MaterialParameters/libera.params.json` | `materialParameters` in the project settings file (`project.lfxsettings`, #216) |
| Who changes it | LIBERA FX releases | Project settings in the editor, MCP |

```json
"owner": "studio",
"materialParameters": [
  { "name": "Glow", "meaning": "Edge glow", "lanes": ["red", "green", "blue", "strength"], "default": [0, 0, 0, 1] }
]
```

- **Numbering**: a parameter's position in the list is its number (channels 32 + 4n to 35 + 4n). Append only. Removing
  one leaves a retired entry, so its channels are never given to another name. Renaming is remove + add.
- Graphs store the **full name**; packages store it with its channel (§4.1). In an engine's editor the project's shader file
  (§5) must have the name at that channel, else the package is refused with the name. A game build has no shader files to
  read, so there the package's channel is used: numbers never change (append only).
- **`owner`** is the project's one name, at the top level of the file, because node packs (#294, `<owner>.nodes.<area>`) use
  it too. Lower-case letters, digits and single `_`; `libera` is refused. It may change until something uses it
  (`ProjectSettings.OwnerUsers`: a material parameter today, a pack later) and stays after that. `ProjectOwner` holds the
  rules, and every save of the project file checks them.
- Two people appending to a shared file at once is a merge conflict in the file, not a silent renumbering.
- **At most 32 project parameters** (channels 32-159; user, 2026-12-18). A 33rd is refused with an error that names the
  limit. A draw allocates channels up to the highest one it uses.

### 4.1 From the Render Graph to an instance

- The **Render Output** of a Sprite or Model Renderer (CPU, GPU and Direct Draw) has the parameter `materialParameters`: the
  full names it passes, comma-separated. Each is a Float4 pin; unconnected, it is the parameter's default. At most 10 per
  renderer: an output row has 64 floats, 19 of them a model's placement and colour.
- LIBERA's list (`libera.params.json`) is `Color` 0, `FlipbookCurrent` 4, `FlipbookNext` 8, `FlipbookTime` 12 and
  `ParticleTime` 16 (age, age / lifetime, lifetime, random). A sprite always has all of them; a model has `Color`, and
  `ParticleTime` when its Render Output names it (unconnected = the particle's values). Channels 20-31 are internal.
- A Model Renderer whose **Procedural Material** reads its particle (age, lifetime, random, a linked parameter) passes those
  values by itself (#337, `ModelParticleValues.cs`), and only those: the time values as `ParticleTime`, and up to 12 custom
  lanes in `FlipbookCurrent`, `FlipbookNext` and `FlipbookTime`, which a model has no other use for. The compiler writes them
  on its copy of the Render Output; they count towards the 10. LIBERA's own Procedural Model shaders read them (Unity
  `LiberaModelParticle.hlsl`, Godot `proceduralModelShader`, Unreal `ParticleValuesEnabled` 2 and 3 of the sprite masters). A
  GPU model links the built-in attributes and named ones (#225), but no whole numbers: the GPU cannot make a Float of them.
  Random is what Render Particle **Seed** gives, the same number on the CPU and on the GPU (#562, `RenderParticle::random`).
- Package: `materialParameters` of a `cpuParticles[]` draw or a `rendererBindings[]` renderer: `{ name, channel, default,
  offset }`, offset = the first float in the output row (the same for the CPU and GPU programs). Without offset every
  instance holds the default: the project's lower-numbered parameters, so a material that reads one this draw does not pass
  gets its default and not zeros.
- LIBERA's own parameters below the first block that a draw does not pass (a model has no sprite sheet) show their defaults too.
  Unity's and Godot's readers return the default for a channel before the first block. Unreal's node gets it only past the end
  of the instance's custom data, so there the CPU path and the GPU Scene writer put LIBERA's defaults, taken from
  `Parameters.ush`, in those channels. Channels 20-31 are 0: they are internal.
- Core reads it into `draw::MaterialParameters` (`Draw` and `gpu_payload::Renderer`): contiguous blocks of four channels from
  `firstChannel`. CPU rows: `MaterialParameters::write`. GPU: the kernel `gpu-instance-parameters` after the instance kernel,
  the same instance order. C ABI: `LIBERA_DRAW_LIST_MATERIAL_PARAMETERS`, `LIBERA_GPU_VALUES_RENDERER_MATERIAL_PARAMETERS`.
- The constants of that kernel are filled once, in Core (#574): `draw::materialParameterConstants()` takes the blocks and what the
  pass knows (the instance count, the origin and axes of the emitter, a movement of the vertices) and returns the 752 bytes that the
  shader reads; a plugin uploads them as they are. Before, each plugin had its own table of built-in channels and its own copy of the
  block. C ABI: `libera_material_parameter_constants` with `LiberaMaterialParameterPass` (its `structSize` first). For each block, `use`
  tells which of LIBERA's own values its four channels carry, so a plugin does not compare channel numbers either.
- A draw without parameters has no blocks: no dispatch, no buffer, no channel more than before.
- Effects of one template merge as before: the blocks are the same for all, only the values differ. A merge key must include
  the blocks (a template with other parameters has other channels).

| Renderer | Parameters | Why not |
|---|---|---|
| Sprite, Model (CPU, GPU, Direct Draw) | yes | |
| Metaball | no | one surface fuses many particles |
| Ribbon | no | one mesh per strip, no instances |
| Decal | no | the engines' decals take no values per instance (Unity: a material per colour, §3.3) |

## 5. Helper files

One folder per list, in the engine's own include mechanism. #284 (exposure) and #285 (LOD Fade) add **one file each**
to LIBERA's folder; nobody edits a shared file.

| | LIBERA's (shipped, generated by the Shader SDK) | The project's (default place; `--outdir` decides) |
|---|---|---|
| Unreal | `Shaders/Public/LiberaParams/<File>.ush`, included as `/LiberaGpu/Public/LiberaParams/…` | `<Project>/LiberaFx/Shaders/<owner>.ush`, as `/LiberaProject/…` |
| Unity | `Runtime/LiberaParams/<File>.hlsl` + sub graphs | `Assets/LiberaFxProject/Params/<owner>.hlsl` + sub graph |
| Godot | `addons/liberafx/shaders/params/<file>.gdshaderinc` | `res://liberafx/params/<owner>.gdshaderinc` |

`<File>`: `Parameters` (this issue), `LodFade` (#285), `Exposure` (#284, generated from `Exposure/Exposure.lsl`), and in Unity `ModelSpace` (#403: the transform of a particle whose
model is one copy in an expanded mesh, read from the instance kernel's own buffer by the row in TexCoord6; the mark `_LiberaReadsParameters` asks for the row). The existing `LiberaSprite*` helpers stay
where they are. Values that are per view (LOD Fade, exposure) are **not** channels: they share the folder, not the
storage.

### 5.0 Writing the project's files

A command of the published converter writes them, so a project's CI can (user, 2026-12-18). The editor calls the same
code; the engine plugins never write them.

```
LiberaFxConverter parameters --project <project.lfxsettings> --plugin unreal|unity|godot --outdir <dir> [--verify]
```

- Deterministic output; an unchanged file is not rewritten; nothing outside `--outdir` is touched; no window, no engine.
- `--verify` writes nothing, lists the stale or missing files and ends with a non-zero exit code.
- Exit codes: 0 done or up to date, 1 stale (`--verify`) or failed, 2 wrong arguments.
- It is not the `shaders` command, whose `--plugins <directory>` loads shader back ends.
- A CI example goes in the docs (EN/JA).

### 5.1 What the engines allow (tried in our own copies, 2026-12-18)

| | Result |
|---|---|
| Godot 4.8, text shader | `#include` of a project file that includes an add-on file works. `instance` is a reserved word and cannot be an argument name |
| Godot 4.8, Visual Shader | `VisualShaderNodeCustom`: `_get_global_code` may hold the `#include`; `_get_property_options` gives a **pick list** read from the project's list. Instance data exists only in the vertex stage, so the node is a vertex node and the user carries the value to the fragment stage with a varying |
| Unity 6.3 URP, Shader Graph | A generated sub graph with a **Dropdown** (pick list; the graph stores the entry by name) whose entries feed a File-mode Custom Function. Pixels checked: two instances in one mesh read their own rows, both parameters. Instances are told apart by a row index in a TexCoord; the values are in a buffer bound by the draw's property block |
| Unreal 5.9 | A Custom node includes a project file through a mapped folder, and that file includes a plugin file; the shaders compile. An edited file is picked up at the next compile, without flushing the shader file cache. A plugin material node (name in, `PerInstanceCustomData` out) compiles and gives a compile error naming a parameter the list lacks. A missing include file makes the shader fail to compile |

Unreal notes from the engine source: a plugin material node can offer a pick list with `GetOptions` (the engine's own
*Primitive Data* node does, and stores the name); mapping a virtual shader folder asserts that the folder exists; the
contents of included files are part of the material's shader key; an include path that does not exist is only
logged (verbose) before the shader fails on the missing names, so our node must report it.

### 5.2 The node

- **Unreal**: *Libera Parameter*, a material expression in the plugin: name from the list, outputs x/y/z/w. It emits
  `PerInstanceCustomData` itself. The `.ush` is for people who write Custom nodes. It supports the standard material
  translator; the prototype one (`r.Material.Translator.EnableNew`, off by default in 5.9)
  needs its own path, not tried yet.
- **Unity**: the sub graph above. **Godot**: the Visual Shader node above, and the include for text shaders.

### 5.3 Unity storage

`LiberaFxParameterRows`: one buffer of float4 per draw (or sprite batch), `_LiberaParameters`, and `_LiberaParameterLayout`
(first channel, float4 per instance, whether the mesh is expanded, the row of a draw of one particle), set in the draw's
property block. The shader finds its row

- by the instance id in a procedural draw (sprites, GPU models);
- in **TexCoord 6** of an expanded CPU model (#285): always that one, because a shader is compiled for one channel. The row
  is written only when the draw binds parameters;
- in the layout, when the CPU path draws one particle per call.

A model whose mesh already has UV channel 6 takes the CPU path (right values, one draw per particle), and the statistics'
`Unmerged` say so. A model's first block is its colour, so `libera.params/Color` is readable on any mesh.

Unity does not tell which buffers a shader declares (`Material.HasBuffer` is true only after a `SetBuffer`; tried in 6.3), so
a draw that passes parameters always writes and binds them, and one that passes none never does. The exception is a model
material with the hidden property `_LiberaReadsParameters`: it gets the colour without other parameters. A global stand-in
buffer without blocks is bound once, so a shader that reads parameters shows the defaults everywhere else.

Files: the `.hlsl` of a project stands alone (the plugin's folder is not the same in every project) and the sub graph
`<owner>Parameter` offers both lists. Shader Graph falls back to the first entry of a dropdown for a name the list lacks,
without an error, so the first entry is "(no parameter)", which is magenta. The `.meta` files have fixed GUIDs, so
materials keep their reference when the files are written again. Shader Graph cannot write the procedural instancing
pragma: the sub graph serves CPU models, sprites and GPU models need a text shader.

The editor checks a package's names and channels against the files when it loads an effect; a build uses the package's numbers.

## 6. Draws that do not merge

Core decides it once, when it reads a render configuration (`draw::Draw::unmerged`, C ABI `LIBERA_DRAW_STRING_UNMERGED`),
so the engines and the editor say the same:

`<material>: animated material parameter <names>: each effect has its own material, so its draws do not merge with other effects`

- Only Sprite, Model and Decal Renderers have a reason. A metaball surface and a ribbon are one draw per effect anyway.
- Engines: effect statistics `Unmerged` (Godot `unmerged`), one line per material and reason, and `SharedMaterials`
  (Godot `shared_materials`): the material objects shared over every effect, so a test can check it is one per template.
- A Metaball, Ribbon or Decal Renderer whose material reads parameters gets a line too: it cannot pass them, so the
  material shows the defaults (§4.1). Unity
  sees it from the shader's files in the editor, and in a build from the property of §5.3. LIBERA FX's editor says it on the Render Output
  of such a renderer and in the parameter list.
- Editor: the Statistics card and MCP `libera_statistics` (`unmerged`, with the renderer's node id).
- Unity adds a line while decals are past the colour cap (§3.3).
- To come: a texture that another node generates per effect (Core's render configuration does not hold that binding). Once Libera Parameter nodes exist, the line names the one to use instead.

## 7. Editor

**Settings ▸ Project ▸ Material Parameters** lists both lists: full name (copy button), meaning, what x / y / z / w hold, defaults. It
adds and retires; a used name cannot be edited. The Inspector shows the same list read-only for an Engine Material, and on a
Render Output with a check box per name (*Pass to the material*), which edits `materialParameters`. MCP
(`libera_material_parameters`) lists both, appends and retires through the same service.

## 8. Tests and measurement

- Cache: N effects of one template hold one material object; a different constant makes a second; the last release frees it.
- Values: each engine's existing pixel tests unchanged; two effects with different parameter values in one merged draw
  each show their own.
- Lists: append-only, retired entries, `libera` refused, unknown name refused with its name; generated files up to date.
- Measurement (measure lock, ms per frame, steady state): 200 effects of one template; draw calls, material objects and
  ms per frame, before and after, for sprites, models and decals.

## 9. Stages

1. Design, engine checks (this file).
2. Unity shared cache; pixel programs in property blocks, the local time per instance.
3. Unreal shared cache for constant sets; Godot shared cache (models, priority copies, non-shader sprites).
4. `Unmerged` and `materials` in the statistics of the three engines, the editor and MCP.
5. The project's parameter list (project settings, MCP) and the converter's `parameters` command.
6. LIBERA's own list (JSON), helper files and nodes per engine; channels 32-159 from the Render Graph; the list in the
   editor's settings window (not before values reach the engines, or it would edit something without effect).
7. Unreal and Godot procedural materials (program per template, time per particle; regenerate the shipped masters with
   the oldest supported Unreal). Unity decals: a material per colour.
8. Measurement for every stage (no case slower), docs EN/JA.

**Progress** (2026-12-18). The first landing is stages 1-5. Stages 6 and 7 go on a new branch after it.

| Stage | State |
|---|---|
| 1 Design | done |
| 2 Unity shared cache, time per instance | done |
| 3 Unreal and Godot shared caches | done |
| 4 `Unmerged` and shared material count in the statistics | done |
| 5 Parameter list, top-level `owner`, MCP, `parameters` command | done |
| 6 LIBERA's list, helper files and nodes, channels 32 and up, editor list | done: Sprite and Model Renderers, CPU and GPU, in the three engines |
| 7 Unreal / Godot time per particle, Unity decal material per colour, one material for a view's copies | done |
| 8 Measurement | for stages 2-4 and 6; again with 7 |

**Measured** (2026-12-19, stages 2-4 against batch/11 before them; measure lock, Windows, D3D11 / D3D12, RX 6700 XT;
mean ms per frame of each run, before → after). Draw calls in brackets where they changed.

| Effects of one template | Unity (2 runs) | Unreal (3 runs) | Godot (2 runs) |
|---|---|---|---|
| 200 CPU sprites whose material reads the time, started at different times | 58.7, 59.9 → **42.5, 42.8** (201 → 2 draws) | 71.8, 71.0, 71.7 → 71.3, 71.2, 71.2* | 40.7, 37.6 → 35.9, 35.1 |
| 200 CPU sprites, default material | 43.6, 45.9 → 43.4, 42.9 | 20.7, 20.2, 20.4 → 18.7, 19.7, 19.5 | 31.0, 32.5 → 31.2, 29.6 |
| 200 CPU models | 13.2, 13.6 → 14.7, 10.9 | 15.7, 16.6, 16.7 → 16.8, 16.6, 16.4 | 4.6, 5.1 → 4.2, 4.2 |
| GPU models (50; Godot 10) | 2.1, 2.3 → 2.1, 2.2 | 7.3, 7.2, 6.9 → 7.1, 7.0, 7.2 | 0.51, 0.51 → 0.47, 0.52 |
| 10 CPU metaballs | 18.1, 18.7 → 17.8, 18.1 | 10.7, 10.8, 10.5 → 10.7, 10.4, 10.7 | 10.0, 9.6 → 9.9, 9.6 |
| 200 CPU models with a wired material parameter | 13.5, 15.4 → 13.6, 13.6 | 16.4, 16.5, 16.4 → 16.1, 16.5, 16.2 | 4.8, 5.0 → 5.0, 4.2 |

\* Measured again after #285, with one untimed warm-up process per build: the first process after a fresh build is slow
(84.5 ms here). The first series had no warm-up: 83.5, 80.9, 73.9 → 125.9, 76.7, 73.8. Material objects in Unity: 218 → 19 for 200 sprites, 68 → 19 for 50 GPU models.
Only Unity merges more draws so far: in Unreal and Godot the time-reading sprites still have a material of their own
(stage 7), and the gain there is fewer material objects.

**Measured, stage 6** (2026-12-19; measure lock, Windows, RX 6700 XT; mean ms per frame; about four live particles per effect).
*Before* is the batch without named parameters, *without* the same effects after it, *with* the effects that pass parameters,
read by their material. An effect that passes none must cost what it did.

| Effects of one template | Godot: before / without | Godot: with | Unity: before / without | Unity: with* | Unreal: before / without | Unreal: with |
|---|---|---|---|---|---|---|
| 200 CPU sprites | 2.488 / 2.479 | 2.58 | 2.25 / 2.25 | 2.9 (2.6) | 4.662 / 4.686 | 4.88 |
| 200 CPU models | 3.965 / 3.936 | 4.50 | 13.86 / 13.79 | 16.8 (15.0) | 16.055 / 16.065 | 18.60 |
| GPU sprites (Godot 100, Unity 200, Unreal 50) | 1.123 / 1.122 | 1.31 | 16.54 / 16.48 | 19.0 (16.3) | 3.850 / 3.842 | 4.14 |
| GPU models (Godot 100, Unity 200, Unreal 50) | 1.012 / 1.010 | 1.19 | 25.46 / 25.41 | 29.5 (25.5) | 4.197 / 4.265 | 4.56 |
| 10 GPU sprites | 0.412 / 0.425 | 0.42 | | | | |
| 10 GPU models | 0.421 / 0.414 | 0.44 | | | | |

\* A noisier series of its own; in brackets the same effects without parameters in that series.

- Godot: 12 processes per build in the order before, after, after, before; at least 1.5 s of warm-up, then 3 x 1000 frames (CPU effects
  3 x 300). The largest increase, 0.013 ms for 10 GPU sprites, is one standard error of the difference; with ten times the effects
  it is 0.001 ms. The *with* column is from a second series whose own values without parameters were 2.52, 4.00, 1.15, 1.02, 0.43, 0.44.
- Unreal: 8 processes per build in the order before, after, after, before, then reversed, after one warm-up process each; 270 frames
  of warm-up, then 240 frames. No difference exceeds 1.3 standard errors (GPU models, 0.07 ms). The *with* column is from a series of
  4 processes whose own values without parameters were 4.75, 16.36, 3.93, 4.24. Draw calls are equal with and without.
- In that Unreal series the CPU models without parameters looked 0.22 ms (1.4%) slower than before. Only the new build played the
  effects with parameters in between. With the same cases in both builds (`-LiberaMaterialParameterPlain`) the difference is 0.01 ms.
- An earlier Godot series showed effects without parameters slower (10 GPU sprites 0.69 → 0.87 ms). It always ran the new build first
  and warmed up for 240 frames, a fifth of a second. With a balanced order and a longer warm-up the difference is gone.

Not in a stage: Unreal ribbons keep their own instance (they set textures and inputs each frame, and a ribbon is one
primitive per draw, so nothing merges).

## 10. Decisions (user, 2026-12-18)

1. Unity decals: one shared material per distinct colour, capped. No interface for custom decals: a project adds its
   own renderer card (§3.3).
2. At most 32 project parameters (§4).
3. A command-line converter writes the project's files (§5.0).
