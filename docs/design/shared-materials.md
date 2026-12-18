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
| `MakeSpriteMaterial` (CPU, GPU sprites, GPU procedural models) | constant: white texture, soft particles, metres per unit, textures, input defaults. Per effect: procedural program, its time and textures | constant set → shared; procedural → §3.2 |
| `MakeModelMaterials` (CPU, GPU models) | constant: textures, input defaults. Per effect: wired inputs (`UpdateModelMaterialInputs`) | shared unless an input is wired; wired → own instance + reason (§6), or a named parameter |
| `MakeDecalMaterial` | constant only (the colour is the component's `DecalColor`) | shared |
| `MakeMetaballMaterial` (metaballs, ribbon surfaces) | constant, wired inputs, procedural | as sprites / models |
| `FLiberaRibbonRenderer::Create` | texture, wired inputs, procedural | as metaballs |
| `FLiberaProceduralScope::PresentModel` | one instance **per particle**: tint, emission, program | goes away with #285 (CPU procedural models to ISM): not done here |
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

### 3.2 Procedural Materials

The pixel program, its textures and its time are per effect today.

- **Unity**: property block, so the material is shared at once.
- **Unreal and Godot** have no per-draw way to set a texture on a shared material. The program texture is built from the
  package, so it becomes one per template (key: the operation bytes). **Local time** goes to system channel **21**
  (per instance; 22-31 stay reserved). A generated texture that animates per effect still needs its own instance, with
  the reason shown.

### 3.3 Unity decals

A URP `DecalProjector` has no property block and no per-instance value: its material is the only way to give it a
colour. So instance data is not possible here. See question 1 (§10).

### 3.4 Godot per-draw textures

A `MultiMesh` instance has only `INSTANCE_CUSTOM` (4 floats: the colour), so channels 4 and up are a texture, and a
texture is a material parameter. One material for several draws therefore needs one texture for several draws:

- one channel texture per effect world, each draw owning a range of rows;
- the draw's first row as an `instance uniform` (a per-node value, not a material parameter).

This is the last Godot stage; until then such draws share the shader, not the material.

## 4. Parameter lists

| | LIBERA's list | The project's list |
|---|---|---|
| Names | `libera.params/<Name>` | `<owner>.params/<Name>` |
| Channels | 0-31 | 32 and up, four per parameter |
| Source | `Runtime/Shared/MaterialParameters/libera.params.json` | `materialParameters` in the project settings file (`project.lfxsettings`, #216) |
| Who changes it | LIBERA FX releases | Project settings in the editor, MCP |

```json
"materialParameters": { "owner": "studio", "parameters": [
  { "name": "Glow", "meaning": "Edge glow", "lanes": ["red", "green", "blue", "strength"], "default": [0, 0, 0, 1] }
] }
```

- **Numbering**: a parameter's position in the list is its number (channels 32 + 4n to 35 + 4n). Append only. Removing
  one leaves a retired entry, so its channels are never given to another name. Renaming is remove + add.
- Graphs and packages store the **full name**. The engine's list gives the number; a package naming a parameter the
  engine's list lacks is refused with the name.
- `owner` is fixed once a parameter exists; `libera` is refused.
- Two people appending to a shared file at once is a merge conflict in the file, not a silent renumbering.
- Cost: a draw allocates channels up to the highest one it uses. See question 2 (§10) for the cap.

## 5. Helper files

One folder per list, in the engine's own include mechanism. #284 (exposure) and #285 (LOD Fade) add **one file each**
to LIBERA's folder; nobody edits a shared file.

| | LIBERA's (shipped, generated by the Shader SDK) | The project's (written from its list) |
|---|---|---|
| Unreal | `Shaders/Public/LiberaParams/<File>.ush`, included as `/LiberaGpu/Public/LiberaParams/…` | `<Project>/LiberaFx/Shaders/<owner>.ush`, as `/LiberaProject/…` |
| Unity | `Runtime/LiberaParams/<File>.hlsl` + sub graphs | `Assets/LiberaFxProject/Params/<owner>.hlsl` + sub graph |
| Godot | `addons/liberafx/shaders/params/<file>.gdshaderinc` | `res://liberafx/params/<owner>.gdshaderinc` |

`<File>`: `Parameters` (this issue), `LodFade` (#285), `Exposure` (#284). The existing `LiberaSprite*` helpers stay
where they are. Values that are per view (LOD Fade, exposure) are **not** channels: they share the folder, not the
storage.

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

Models are expanded vertices (#285) with the colour in the highest free TexCoord. The row index goes in the next free
one, only when the draw uses a parameter. A mesh with no free TexCoord is reported like a missing one for the colour.

## 6. Draws that do not merge

Statistics (next to `NotDrawn`) and the editor list them: `Unmerged`, one line per material and reason.

- `<material>: parameter <name> is animated as an engine parameter. Use Libera Parameter(<full name>) to merge it.`
- `<material>: texture <name> is generated per effect.`
- `<material>: decal colour is per decal (URP decal projectors take no instance data).`

Counter: `materials` = material objects LIBERA FX holds, so a test can check it is one per template.

## 7. Editor

Project settings gets a **Material parameters** list, and the same list opens read-only from an Engine Material node:
full name (copy button), meaning, and what x / y / z / w hold, for both lists. Adding appends; a used name cannot be
edited. MCP reads and appends through the same service.

## 8. Tests and measurement

- Cache: N effects of one template hold one material object; a different constant makes a second; the last release frees it.
- Values: each engine's existing pixel tests unchanged; two effects with different parameter values in one merged draw
  each show their own.
- Lists: append-only, retired entries, `libera` refused, unknown name refused with its name; generated files up to date.
- Measurement (measure lock, ms per frame, steady state): 200 effects of one template; draw calls, material objects and
  ms per frame, before and after, for sprites, models and decals.

## 9. Stages

1. Design, engine checks (this file).
2. Unity shared cache; procedural values in property blocks.
3. Unreal shared cache for constant sets; Godot shared cache (models, priority copies, non-shader sprites).
4. `Unmerged` and `materials` in the statistics of the three engines, the editor and MCP.
5. Parameter lists: LIBERA's JSON, project settings, editor list, MCP.
6. Helper files and nodes per engine; channels 32+ from the Render Graph.
7. Unreal and Godot procedural materials (program per template, time in channel 21; regenerate the shipped masters with
   the oldest supported Unreal). Godot per-world channel texture.
8. Measurement, docs EN/JA.

## 10. Open questions (user)

1. **Unity decal colour.** (a) Share one material per distinct colour (8 bits per channel), capped, **recommended**:
   decals of one colour share, nothing changes on screen. (b) Draw decals with our own pass instead of URP projectors:
   merges fully, but loses the engine's decal materials.
2. **Cap on project parameters.** An effect using the 40th parameter carries every channel below it. (a) 16 parameters
   (channels 32-95), **recommended** to start, can grow later without renumbering; (b) 32; (c) no cap.
3. **Who writes the project's files into an engine project.** (a) The editor sends the list with the effect and the
   engine plugin writes its own files, **recommended**: it knows the folders and import rules; (b) the LIBERA FX editor
   writes into engine project folders the user sets.
