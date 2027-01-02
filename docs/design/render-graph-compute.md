# Render Graph in compute, per view (design study, #285, 2026-12-17)

Question: should every Render Graph (CPU and GPU particles, Direct Draws; sprites, models, ribbons, metaballs, decals)
be evaluated in a compute shader once per view, writing the vertex / instance buffers the engine draws with any
material? Then one `.lsl` path serves CPU and GPU, and per-view correctness comes from dispatching once per view.
Status: decided (§1.1); building in the §6 order.

## Short answer

Yes for **sprites, models and ribbons**: put the Render Graph and the expansion in compute, per view, on every
platform with compute. **Metaballs** and **decals** keep their own path; neither depends on the camera unless the graph
reads it. A minimal CPU path stays only where there is no compute (Godot Compatibility, WebGL / GLES2-class targets),
with bit-parity tests.

The constraint is the user's rule in §1: every material works with nothing added. Under it:
- Godot needs 4.8 for meshes (ribbons, metaballs);
- models on Unreal and Unity need a choice between memory (vertex expansion) and instancing (a flag or project setting).

## 1. Drawing GPU-written buffers with any material

### Rule (user decision, 2026-12-17)

Compute builds the **final vertex / instance buffers** ahead of the draw: Render Graph evaluation plus vertex expansion,
once per view. The engines then draw them as ordinary meshes with **any material**.

Nothing goes on the user's side:
- no shader include;
- no material usage flag, setting or edit a designer must make;
- no engine modification.

Installing the plugin is all it takes, because designers will build the samples. The CPU evaluates Render Graphs only
where there is no compute (Godot Compatibility and similar). Engine or material changes are acceptable only for people
who fork LIBERA FX.

### Per engine × renderer

| Renderer | Unreal | Unity (built-in and URP) | Godot |
|---|---|---|---|
| **Sprites** (quads) | Compute writes 4 vertices per sprite into `FLocalVertexFactory` buffers; the primitive draws them as one dynamic mesh. Today's ISM / GPU Scene route needs `MATUSAGE_InstancedStaticMeshes`; the editor sets it on its own, but a designer has to save the material, so it breaks the rule. | Compute writes 4 vertices per sprite into a Mesh raw `GraphicsBuffer`, drawn by `RenderMeshIndirect` with the material as is (the GPU metaball / ribbon surface route; works on built-in and URP). | MultiMesh: compute writes `multimesh_get_buffer_rd_rid`. Any material (StandardMaterial3D included) reads the instance transform, `COLOR` and `INSTANCE_CUSTOM` with no change. Godot 4.7 and 4.8. |
| **Models** | **(a)** Expand instances into `FLocalVertexFactory` buffers: memory = instances × model vertices × 32 B per view. **(b)** ISM: memory per instance, but needs the usage flag (above). Decision needed (§1.1). | **(a)** Expand instances into a Mesh `GraphicsBuffer` (instances × vertices × 52–64 B). URP **BatchRendererGroup** needs no material change, since URP Lit / Unlit / Shader Graph carry DOTS instancing. But by default the project strips those variants ("BatchRendererGroup Variants" in Graphics settings) unless Entities Graphics is installed, and changing that is a project setting. Decision needed (§1.1). | MultiMesh, any material (4.7 and 4.8). |
| **Ribbons, metaballs** (meshes) | Compute writes `FLocalVertexFactory` position / tangent / UV / colour buffers (`LiberaGpuSurfaceState.h`). Every material compiles the local vertex factory, as a static mesh does: no flag. Still to confirm in a cooked build with an untouched user material (stage 0 test). | Compute writes the Mesh raw vertex buffer; `RenderMeshIndirect` draws it with the material. Works on built-in and URP. | **Godot 4.8:** `mesh_surface_get_vertex_buffer_rd_rid` / `_attribute_buffer_rd_rid` / `_index_buffer_rd_rid` on a surface created with `Mesh.ARRAY_FLAG_USE_STORAGE_BUFFER`, so compute writes the mesh directly and any material draws it (probe below). **Godot 4.7.2:** neither the RID getters nor the storage flag exist (`--dump-extension-api`, 4.7.2 vs 4.8), so there is no route without material work. |
| **Decals** | Engine decal components placed from a readback 2–3 frames late (all engines, as today). Not per view. | Same. | Same. |
| **Per view** | Pooled persistent buffers, one set per view that draws the effect, released when the view goes. RDG transient aliasing does not apply: the vertex factory's buffers are bound when `GetDynamicMeshElements` builds the mesh batches, before the graph runs, and a plugin cannot insert a pass between two views' base passes. | Cameras render in sequence. Dispatch in `beginCameraRendering` (URP) / `Camera.onPreCull` (built-in) just before that camera draws: **one buffer for every camera**. | One copy per camera on its LOD view layer bit (the #249 / #285 copies), N buffers. |

**Godot probe** (`mesh_rid_probe.gd`, Godot 4.8, Forward+ and Mobile). A triangle is placed off screen and a
StandardMaterial3D draws it; a compute shader on the main RenderingDevice rewrites its vertex buffer through
`mesh_surface_get_vertex_buffer_rd_rid`.
- **Without** `ARRAY_FLAG_USE_STORAGE_BUFFER`, Godot refuses the uniform set ("Vertex buffer supplied was not created
  with storage flag").
- **With** the flag: the compute write moves the triangle into view and the StandardMaterial3D draws it (200 red pixels of 4096, Forward+ and Mobile). The material is left untouched.

**Godot 4.7.** Since 4.8 is the first version with this route, the no-flag rule means raising the Godot minimum to 4.8
(cross-engine skill: "raise the minimum only when a needed API requires it"). The alternatives on 4.7:
- A triangle-per-instance MultiMesh places every triangle exactly (an affine map of the unit triangle), but each
  triangle gets the same fixed UVs and a flat normal, so textured ribbons and smooth metaballs look wrong.
- A CPU readback into `mesh_surface_update_vertex_region` is late (2–3 frames) and costs a bus round trip.

### 1.1 Decisions (user, 2026-12-17)

The plugin never changes user materials or engine project settings; it only reads them (at install or run time) and
sets LIBERA FX's own runtime settings.

1. **Models on Unreal.** ISM only when the material already has the instanced-static-mesh usage flag; otherwise compute
   expands the instances into `FLocalVertexFactory` buffers.
2. **Models on Unity.** BatchRendererGroup only when the project already keeps the BRG variants; otherwise compute
   expands into the Mesh raw vertex buffer. Built-in render pipeline: always expansion.
3. **Godot minimum: 4.8** (done: `compatibility_minimum`, godot-cpp API 4.8, docs and skills; the 4.7.2 suite is gone).
4. Statistics and the editor show which route each draw took.

### 1.2 Per-model values (#285, 2026-12-18): decision, then the study that led to it

**Decision (user, 2026-12-18).** One rule per engine; it replaces the §1.1 model choices ("ISM or expand",
"BRG or expand") and the UV6/UV7 and Allow CPU Access decisions made earlier the same day:

| Engine | Route | Where the material reads the per-model float4 | Condition |
|---|---|---|---|
| Unreal | ISM / GPU Scene (CPU and GPU) | `PerInstanceCustomData` 0-3 (sprites: system channels 0-19) | the material has *Used with Instanced Static Meshes*; the editor sets it (below); where it cannot be set, the renderer is **not drawn**, and the warning, the statistics (`NotDrawn`) and the import check name the material and the fix |
| Unity | vertex expansion (GPU chain) | the highest unused TexCoord, a float4 (usually TexCoord7) | always (a mesh without Read/Write: CPU path, `_LiberaCustomData`) |
| Godot | MultiMesh | `INSTANCE_CUSTOM` (and `INSTANCE_COLOR`) | any material |

**Unreal flag, editor auto-set (user, 2026-12-18).** In the editor, when an effect uses a material for a sprite or
model draw (import / `SetPackageBytes`, and the editor world when the draw binds), LIBERA FX sets *Used with Instanced
Static Meshes* through `UMaterial::SetMaterialUsage`, as the engine's own particle system does with its usage flags:
the material is marked dirty, one Output Log line names it, and the user saves it. Only that flag; no other material
property and no project setting. It follows the engine's own rule: not in a game or play-in-editor session, not on a
material with *Automatically Set Usage in Editor* off (`LiberaCpuGpuFrames::EnsureUsedWithInstances`). A cooked game
keeps the not-drawn rule above. `Libera.InstancedUsage.EditorSet 0` turns the editor setting off, so a test can take
the cooked path (`Libera.Editor.ModelDraw.CpuModelRoutes`). The plugin never multiplies into vertex colour. The Unreal
expansion route (`LiberaGpuModelExpansion`, `LiberaNativeExpandedModelPrimitive`) was built and then removed.

The study below is kept as the record.


The user asked whether to rethink the colour / custom-data route ("one model = one colour from a custom buffer")
instead of a per-vertex channel. The rules still hold: LIBERA FX never rewrites user materials or engine project
settings, and never multiplies into the vertex colour.

**(a) Today.** A model renderer's Render Graph has one colour output (slots: position, X/Y/Z axes, scale, colour). So
a particle gives a model exactly **one float4**: that colour, which we deliver as "custom data". There is no second
custom float4 and no per-vertex value. What reaches the material:

| Engine / route | Vertex colour | UVs | Per-model value |
|---|---|---|---|
| Unreal, instanced (CPU or GPU) | the mesh's, untouched | the mesh's | `PerInstanceCustomData` 0-3 |
| Unreal, expanded (CPU or GPU) | the mesh's, copied | the mesh's + UV6 = xy, UV7 = zw | the same value in every vertex of the copy |
| Unity, CPU path | the mesh's | the mesh's | `_LiberaCustomData` (a property per submission: one draw per model) |
| Unity, expanded (GPU) | the mesh's, copied | the mesh's + float4 in the highest free TexCoord | per vertex, as Unreal |
| Godot, MultiMesh (CPU or GPU) | the mesh's | the mesh's | `INSTANCE_CUSTOM` |

**Unreal UVs are two floats each.** This was checked in the installed UE 5.9:
- `Engine/Source/Runtime/Engine/Public/Rendering/StaticMeshVertexBuffer.h:62-63`: `TStaticMeshVertexUVsDatum { UVTypeT UVs; }`, a `FVector2f` / half2.
- `Engine/Source/Runtime/Engine/Public/Components.h:20`: `MAX_STATIC_TEXCOORDS = 8`.
- `HLSLMaterialTranslator.cpp:6744-6783` (`TextureCoordinate`): emits `Parameters.TexCoords[i].xy` as `MCT_Float2`.
- `Shaders/Private/MaterialTemplate.ush:432, 728`: `float2 TexCoords[...]`.
- `Shaders/Private/LocalVertexFactory.ush:63-87`: the vertex factory packs two UV channels per float4 attribute,
  but a material still sees each channel as a float2.

So the TexCoord node returns two values. Four values need two channels.

**(b) Per-instance values an unmodified material can read.**
- **Unreal:** `PerInstanceCustomData` (any count of floats, ISM / GPU Scene). It needs the instanced-static-mesh
  usage flag on the material: the editor sets it by itself and dirties the asset, and a cooked game draws the
  default material instead. Custom Primitive Data is per primitive, so "one value per model" there means one primitive
  per particle (one draw each, too slow for particle counts).
- **Unity:** BatchRendererGroup / DOTS instancing. The URP Lit shader declares `_BaseColor`, `_EmissionColor` and
  others as DOTS-instanced (`com.unity.render-pipelines.universal/Shaders/LitInput.hlsl:43-49`), so BRG can feed a
  per-instance `_BaseColor` to an unmodified URP Lit material. But it is a tint of base colour, not free custom data.
  A Shader Graph property is per instance only when its author ticks per-instance override. It also needs the
  project to keep the BRG variants (a project setting). The built-in pipeline has no BRG.
  `RenderMeshInstanced` property arrays need properties declared in the shader's instancing buffer, which the stock
  shaders do not do for colour.
- **Godot:** MultiMesh `INSTANCE_COLOR` / `INSTANCE_CUSTOM`, any material, no flag (today's route).

**(c) The expanded route: one value per model?** An unmodified material reads only per-vertex attributes and its own
parameters. A per-model buffer read by `vertex_id / verticesPerModel` needs code in the material: an Unreal Custom
node, Unity shader code, a Godot shader. So "one value per model" on the expanded route is possible only through a
material function LIBERA FX ships and the user adds (an opt-in material edit by the user, not by the plugin).
Without that, the value has to be per vertex: the same float4 written into each vertex of the copy. The cost is
16 B per vertex.

**(d) Cost and what the material does.**

| Option | Memory | Material work | Unchanged material sees |
|---|---|---|---|
| Unreal ISM + PerInstanceCustomData | 16 B / instance | reads PerInstanceCustomData 0-3; needs the usage flag (user sets it) | nothing |
| Unreal expanded + UV6/UV7 | 16 B / vertex | reads TexCoord 6 and 7 | nothing |
| Unity BRG + DOTS `_BaseColor` | 16 B / instance + BRG metadata | none for URP Lit (tint only); custom data needs a per-instance Shader Graph property | URP Lit base colour tinted |
| Unity expanded + TexCoord float4 | 16 B / vertex | Shader Graph UV node (Vector4) on that channel | nothing |
| Godot MultiMesh INSTANCE_CUSTOM | 16 B / instance | reads INSTANCE_CUSTOM | nothing |
| Per-model buffer by vertex id (all engines) | 16 B / instance + 0 per vertex | a LIBERA material function / include the user adds | nothing |

The expansion itself costs (instances × vertices) × ~40-90 B. The extra 16 B per vertex adds 20-40 % to that. In
time it is one more write in the same compute pass: below the noise next to the expansion (not measured separately).

**Recommendation (to decide with the user).** Keep one per-model float4 everywhere ("custom data").
1. Ship one LIBERA material function per engine, "Libera Particle Color", that each route fills its own way. A user who
   wants the colour adds it once; nothing is changed for them.
   - Unreal: `PerInstanceCustomData(0..3) + float4(UV6, UV7)`. On ISM the mesh has no UV6/UV7 (0); on the expanded
     route PerInstanceCustomData reads 0.
   - Unity: a Shader Graph sub-graph reading the custom TexCoord on the expanded route, `_LiberaCustomData` on the
     CPU path.
   - Godot: `INSTANCE_CUSTOM`.
2. Keep writing the per-vertex copy on the expanded route (no vertex-id buffer). It works with that function and
   with any hand-written material.
3. Unity BRG: only as a later speed route for URP when the project already keeps the variants. Its unmodified-material
   result is a base-colour tint, so it does not replace the function.
4. Never vertex colour.

## 2. Values the CPU still needs

| Value | Today | Under compute |
|---|---|---|
| **Bounds (culling)** | CPU Auto box from CPU positions plus the reach of the Render Graph (Unreal reads it back asynchronously). GPU draws use Fixed bounds. | The same. The simulation box stays on the CPU for CPU particles. The Render Graph reach comes from the async readback (Unreal has it; Unity and Godot add it) or from Fixed bounds. |
| **Draw order between draws** | CPU anchor per draw (sort-order.md). | Unchanged. It is per draw, not per particle. |
| **Particle sort** | CPU sort for CPU draws; the gpu-particle-sort kernel for GPU draws. | GPU sort for everything, per view (sort depends on the camera). |
| **Engine registration** (instance counts, primitives) | Capacity on the CPU; the live count on the GPU through indirect args. | Unchanged. Capacity is known on the CPU, and the GPU writes the count. |
| **LOD band / fade** | Per scope and view on the CPU (anchor distance). | Unchanged. It is a per-view uniform. |
| **Statistics** | CPU particle counts come from the simulation. | Unchanged. Vertex and instance counts stay engine-side. |
| **Decal placement, Point Set / editor reads of Render Graph outputs** | Readback. | Readback (2–3 frames late, as now). A decal whose graph reads the camera follows one camera (camera-views.md, "Decals follow one camera"). |
| **Editor preview** (native CPU runtime) | LFRG VM on the CPU. | It keeps the CPU VM as the reference (see §3). |

## 3. Platforms without compute

- **Godot Compatibility (GL)** has no RenderingDevice, and GPU particles already skip there. The CPU path that must
  stay is the LFRG VM, the CPU sprite / model instance build, the CPU ribbon strip (`LbTopologyPaths`) and the CPU
  metaball mesher.
- **Unity WebGL / GLES2-class targets** have no compute and need the same CPU path. Unreal targets are all SM5+ with
  compute.
- **Rule.** The CPU path is the reference implementation, not a fallback for missing features. Keep it minimal: one
  evaluation per view on these platforms, where the cost is accepted. Every chain has bit-parity tests between the CPU
  VM and the compute `.lsl` path, as `CpuSpriteGpuParityVerification` does for CPU sprites today.
- **Editor preview** uses the same CPU reference.

## 4. Cost (measured)

Machine: AMD Radeon RX 6700 XT, Godot 4.8 RenderingDevice, quiet machine (measure lock). GPU time comes from RD
timestamps; each figure is the median of 50 frames.

The kernels are fixed-function stand-ins for the per-view part:
- **Ribbon:** reads a 48 B centerline point, writes 2 camera-facing vertices of 48 B.
- **Sprite:** reads an 80 B particle, faces the camera, rolls, writes a 64 B instance.

The real Render Graph interpreter adds its own instructions on top (not measured here).

| Case | 1 camera | 2 cameras | Memory per view |
|---|---|---|---|
| Ribbon, 100k points | 0.036 ms | 0.070 ms | 9.2 MB of vertices (+4.6 MB centerline, shared) |
| Ribbon, 1M points | 0.56 ms | 1.19 ms | 91.6 MB (+45.8 MB centerline, shared) |
| Sprites, 100k | 0.027 ms | 0.053 ms | 6.1 MB |
| Sprites, 1M | 0.46 ms | 0.92 ms | 61 MB |
| 1000 small draws × 64 particles, one compute list | 0.017 ms | 0.14 ms | — |
| The same, one compute list per draw | 1.28 ms | 4.52 ms | — |
| The same, merged into one dispatch (batched) | 0.036 ms | 0.155 ms | — |

What the numbers show:

- **Large draws are memory-bound and scale linearly per view.** About 0.5 ms per million elements per view on this
  GPU, around 250 GB/s.
  - Today's CPU ribbon path builds the whole strip on the CPU every frame and uploads it.
  - With compute, a CPU ribbon uploads only the centerline (48 B/point, about half the strip) and the GPU expands it.
- **Many small effects cost compute-list and barrier overhead, not ALU.** One list per draw per view costs 1.3 ms for
  1000 draws; recorded into one list it costs 0.02 ms. So:
  - per-view dispatches must be recorded together;
  - better, they are batched across effects (#265 / #278 pools: one dispatch over every member per view, with the
    member segment table).
  - The small-case timings are noisy (GPU clocks at low load). The ratio is what counts.
- **Memory per view** is the expanded output.
  - Unity reuses one buffer for every camera (cameras render in sequence).
  - Unreal and Godot hold one copy per view (N × the vertex / instance buffer).
  - On Unreal a vertex-pulling vertex factory removes the per-view copy for ribbons and sprites, at the price of the
    material usage flag.
- **Compared with today:**
  - GPU particles already pay these passes once.
  - CPU sprites already pay them through #151 2b.
  - CPU ribbons and models move work from CPU build plus upload to GPU expansion.
  - One camera costs no more GPU work than today's GPU chains. It costs less CPU and less upload for CPU ribbons and
    models.

## 5. Metaballs

Neither mesher reads the camera:
- the CPU mesher (`LbMetaballMesher`);
- the GPU marching cubes (`GpuMetaball.lsl`).

The isosurface does not depend on the view. A metaball depends on the camera only when its Render Graph reads it
(the default graph's Render View is unconnected; #285 now ignores unconnected inputs). Then each camera needs its own
surface: a full marching-cubes pass per view, which is expensive. Rule: CPU metaballs that read the camera are a compile
error (already in place); GPU metaballs get one copy per camera (the existing variants).

Under the compute design, CPU metaballs upload their particles and use the GPU metaball chain, which already exists in
all three engines. The CPU mesher stays only for no-compute platforms.

## 6. Migration plan

**Stays from #285 milestone 1:**
- `viewDependent` bits on every draw, renderer binding and topology, plus the C ABI fields. Per-view dispatch needs them
  to dispatch only for view-dependent draws and share the rest.
- Live-input tracking.
- The compile error for CPU draws with no GPU form. It narrows to no-compute platforms once stages 2–4 land.
- The Godot / Unity per-camera copies. They are the per-view buffers of this design.
- `Tests/Engines/per_view.py`. It is the acceptance test.

**Stages:**
1. **CPU sprites.** Already on the GPU chain everywhere (#151). Make it the only path where compute exists. Delete the
   engines' CPU sprite instance builds there.

   What still keeps a CPU sprite on the CPU path where compute exists (survey, 2026-12-17), each to close before the
   CPU instance build can go:
   - **Compiler** (`GpuRenderGraph.CompileCpuRenderer`, reason in `gpuRenderFallback`):
     - a node not available in GPU Render Graphs (`NodeAvailability`), or a node with whole numbers, which have 32 bits on the CPU only (#562): needs that node's GPU form
       from the shared definition (#291); stays on the CPU path until then.
     - Render Particle Tangent (computed with the Draw Matrix on the CPU only): stays on the CPU path (#291).
     - `Random` and an F-Curve without the CPU VM table no longer occur for CPU sprites: Render Particle Seed is a CPU
       input (the CPU VM's value), and every F-Curve lowers to the convert-time table (#270) or the keys expression.
       The check stays as a guard.
   - **Render Texture targets: done** (2026-12-17). The GPU chain's instances go to the slot pass as the CPU path's
     quads did: Godot submits the chain's MultiMesh buffer and channel buffer, Unity binds the chain's buffers to the
     slot draw, Unreal's slot pass runs the chain itself (`FLiberaGpuCpuSprites::RenderTargetSource`). Engine Material
     sprites keep their primitive, now written by the chain, on the slot's layer (#132). One case stays on the CPU path
     in every engine: a **sorted Procedural Material** sprite under a target, because the slot pass reads particle
     values by instance and sorted GPU instances are not in particle order.
   - **Godot materials** that are not a `ShaderMaterial`: **done**; the chain sets its shader parameters only on a
     `ShaderMaterial`, and any other material reads the MultiMesh instance data.
   - **Debug switches** (`LIBERAFX_CPU_SPRITES_GPU=0`, Unreal `CVarLiberaCpuSpritesGpu`, Godot `setCpuSpritesOnGpu`):
     they stay as the parity tests' way to run the CPU reference, not as a user setting.
   - **CPU instance build on compute platforms: gone** (2026-12-17) for every sprite the chain takes. The GPU path
     returns before the Render Graph evaluation, the sort and the instance writes in every engine, and allocates none of
     their storage: Godot keeps no CPU instance array (the chain writes the MultiMesh buffer and resolves its box),
     Unity allocates the Render Graph outputs only on the CPU path, Unreal's are per-call locals. The builders stay for
     no-compute devices, the cases above and the parity reference.
2. **CPU models.** Generalize `CompileCpuSprite` to every CPU renderer (`CompileCpuRenderer`: particle words uploaded,
   CPU-only inputs as custom attributes) and draw through the GPU model chain, by the route decided in §1.1.
   - **Compiler: done** (2026-12-18). `GpuRenderGraph.CompileCpuRenderer` (was `CompileCpuSprite`) lowers a CPU
     Model Renderer's graph as it does a sprite's; the model draw carries `gpuRenderGraph` / `gpuRenderFallback`, and
     Core checks the packet against the model's output slots (position, X/Y/Z axes, scale, colour). A CPU
     model that reads the camera compiles like a sprite (2026-12-18) and is evaluated per camera in every engine; with a
     Procedural Model it stays a compile error, because Unity and Godot still place those on the CPU.
   - **Godot: done** (2026-12-18). The CPU sprite chain takes a model with the model-instances kernel (MultiMesh
     route, any material): Render Graph, sort, then each Transform3D and colour into the MultiMesh buffer. A Godot-only
     mirror pass moves members with a negative determinant to the mirrored MultiMesh (row 0 negated) and flags that it did;
     the mirrored instance shows until the first read-back says none, and at once when the placement itself mirrors.
     A Procedural Model stays on the CPU path (the kernel does not take its pivot). Statistics: `cpu_model_gpu_draws`.
     Verified by `cpu_sprite_gpu_parity_smoke` (Direct Draw model, `_test_cpu_model_parity`) and
     `Tests/Engines/mirrored_model.py` (both sides, Draw Matrix and Render Graph mirroring).
   - **Custom data on the expansion route (user decision, 2026-12-18).** The CPU model's four custom values (its
     Render Graph colour) go, as they are, into the last free UV channel; never into the vertex colour, which often
     carries packed 8-bit data a multiply would destroy. The material reads that channel itself.
   - **Unity: built** (2026-12-18). `LiberaFxCpuModelRenderer.Gpu.cs`: the GPU chain (`LiberaFxCpuSpriteGpu` with the
     model-instances kernel) then `LiberaFxCpuModelExpansion` + `LiberaCpuModelExpand.compute`: one Mesh with capacity
     copies of the model (raw vertex and index buffers), positions and the tangent frame transformed (normals by the
     cofactor matrix, mirrored instances wound the other way), UVs and vertex colour copied as they are, the colour as
     a float4 in the highest unused TexCoord (TexCoord7 unless the model uses it). Drawn per material slot through the
     usual submissions with an identity matrix. A model that is not readable, a Procedural Model or a device without
     compute keeps the CPU path. The **BatchRendererGroup** route (§1.1 item 2) is not built yet: every Unity model
     expands. Statistics: `cpuModelGpuDraws`, `cpuModelExpandedDraws`; `Route` / `CpuReason` / `CustomDataChannel` on
     the renderer. Verified by `LiberaCpuModelGpuVerification.Run`.
   - **Unreal: built** (2026-12-18; ISM only per §1.2). `LiberaSpawnableRenderCpuModelsGpu.cpp`: the GPU chain
     (`FLiberaGpuCpuSprites` configured for a model) writes model instances into the compute-written instanced
     primitive (colour in custom data 0-3, as before); the CPU path (no GPU form, or `Libera.CpuModels.Gpu 0`) places
     them as before (instanced-gpu / instanced-cpu). The plugin reads the instanced-static-mesh usage and never calls
     `CheckMaterialUsage` on a user's material (sprites included); a sprite or model whose material lacks it is not
     drawn (`CheckInstancedUsage`: a warning once per material, `FLiberaEffectStatistics::NotDrawn`, and at import
     `LiberaCheckInstancedMaterials` / `CheckDependencies`). `FLiberaNativeDrawInfo::Route` shows the route;
     inspection reads the GPU instances back. Verified by `Libera.Editor.ModelDraw.CpuModelRoutes` (both routes, and
     the unflagged material: nothing drawn, the message in the statistics, the flag unchanged). The vertex-expansion
     route built first was removed by the §1.2 decision.
   - **Unreal per view** (2026-12-18, `LiberaDrawViews.h`). GPU Scene instance data belongs to a primitive, so a draw
     that depends on the view (facing, Camera Wrap, projection, a View Depth / Distance sort) has one primitive per view
     while several views draw it: CPU and GPU sprites and models, CPU and GPU metaballs and ribbons. Each is
     built with its view's camera and LOD Fade. One view, or a draw that does not depend on the view, keeps one
     primitive, as before.
     - **Which views.** `SetupView` notes each view (`LiberaDrawViews::Note`): key, LOD key, camera, hidden Render View
       tokens. The next build asks `Of(scope)` for the views that draw the scope's Render View and the entry at their LOD
       band. Cameras are read live (player camera manager, scene capture), so a build does not use last frame's camera;
       other views use the last one noted. A view is forgotten after 60 rounds (a build followed by views) without it.
       Both eyes of a stereo pair are one view with the centre camera (`Libera.RenderViews.StereoFacing 1`: two).
     - **Which primitive a view draws.** The proxies carry the set's view keys and their own index
       (`FLiberaViewFilter`), tested in `GetViewRelevance`. A view the set does not know (new since the last build, or
       the effect is paused) draws the first one. The plan before used a `HiddenPrimitives` token per view; it was
       dropped because such a view would draw nothing until the next build, and because tokens keep a draw out of the
       #265 batches. The filter can change on a live primitive, so going from one view to two recreates nothing.
     - **How it is built.** `FScopedView` makes one view current: `LiberaReadRenderCamera` and `LiberaLodViews::LodFade`
       answer for it and new primitives take its filter, so the CPU and GPU chains need no view argument. Packed CPU
       particles are read once and used by every view. The batch key holds the filter: copies of different effects for
       one view batch together.
     - **Limits.** 16 views per draw; more share the first one's (logged once). Render Texture slots and decals stay
       evaluated once (one texture, and engine decal components, for every view).
     - **Test.** `Libera.Runtime.PerView`.

3. **Ribbons.** One centerline buffer (CPU ribbons upload theirs; GPU ribbons build theirs) and one shared Expand kernel
   (`GpuTopologySurface`, generalized):
   - indexed, 2 vertices per point instead of 6 per quad;
   - no 65 536-quad cap;
   - dispatched per view.

   Then delete `LbTopologyPaths` strip building and the CPU ribbon meshes on compute platforms. Godot writes the mesh
   buffers directly (4.8 storage-flag surfaces), Unity writes the Mesh raw vertex buffer, and Unreal writes
   `FLocalVertexFactory` buffers per view. The #181 include contract (Godot) and the instancing include (Unity) go.
4. **Metaballs.** CPU metaballs move to the GPU metaball chain. The CPU mesher stays for no-compute only.
5. **Decals.** Run the Render Graph on the GPU and read back, for CPU decals too (GPU decals already do this).
6. **Batching.** Per-view dispatches go across effects in one list / one dispatch (#265, #278).
7. **Unreal per view** (#285): done with primitives per view (stage 2 above), inside #265's batches.

**Progress of #285** (2026-12-18, branch `feat/285-per-view`):

| Stage | State |
|---|---|
| 1. Unreal per view, sprites and models, CPU and GPU | Built, its tests pass (5.9). One view costs what it did (below). |
| 2. Two-camera tests | Unity, Unreal and Godot pass, CPU and GPU. |
| 3. Unreal CPU Procedural Models as ISM | Built, tests pass (5.9). |
| 4. LOD Fade read by the material (quality-lod.md §8.2.9) | Built in every engine; the Render Graph node is gone (branch `feat/285-ribbons`). |
| 5. CPU ribbons, CPU metaballs, Unity GPU ribbons | Built (`feat/285-ribbons`; camera-views.md, "Status (2026-12-18)"). |
| 6. C ABI, MCP, docs | Done for stages 1 to 4. The C ABI needed no new function: `liberafx_minimal_adapter --two-cameras` draws for two cameras, and is a test. |
| 7. Timings | Unreal, Godot and Unity measured (below). |

Unreal 5.9, `Libera.Runtime.Benchmark.PerView`, ms per frame (effects, views and GPU), mean of four medians, builds in
the order A B C C B A. Before = batch/11; after = the branch with stages 1 to 4 (stage 1 alone measures the same).
The benchmark runs every 1-view case before the 2-view ones; an earlier version mixed them, and its 0.2 ms more for GPU
particles with one view came from that order.

| Draw | 1 view, before | 1 view, after | 2 views, before | 2 views, after |
|---|---|---|---|---|
| 16 effects of 1,000 CPU particles | 4.42 | 4.39 | 5.40 | 7.30 |
| 64 effects of one CPU sprite | 2.70 | 2.69 | 4.01 | 4.47 |
| 16 effects of GPU particles | 4.35 | 4.30 | 5.86 | 8.48 |
| 16 effects of a GPU model that does not read the view | 4.53 | 4.51 | 5.65 | 5.68 |
| No effect | 1.76 | 1.75 | 2.71 | 2.71 |

- One view costs what it did: the differences are below the spread of one build (up to 0.4 ms between its medians).
- A draw that does not depend on the view costs the same with two views.
- With two views, "before" drew the second view with the first one's facing, so the increase is the price of a correct
  second view. For the CPU particles 0.4 ms of it is the effect update (the Render Graph runs again) and 1.4 ms the
  rest of the frame (0.4 ms of GPU time); for the GPU particles 0.06 ms is the update and 2.5 ms the rest (0.9 ms of GPU
  time).
- This table is older than the shared stages of #336, which do the Render Graphs, sorts and instances of all effects **and all views** in shared
  passes. What a second view of GPU particles costs since then is not measured: camera-views.md, "The second view (#303)".

Godot 4.8, ms per frame, mean of four medians, before = batch/11 without #285 (c44b9ee24), after = batch/11 (ba7577518):

| Draw | 1 view, before | 1 view, after | 2 views, before | 2 views, after |
|---|---|---|---|---|
| 64 effects of one CPU sprite | 0.78 | 0.75 | 1.32 | 1.28 |
| 16 effects of 1,000 CPU particles | 2.08 | 2.17 | 4.02 | 4.00 |
| 16 effects of a GPU model that does not read the view | 0.88 | 0.90 | 1.14 | 1.14 |
| 16 effects of GPU particles | 0.76 | 0.79 | 1.30 | 1.29 |
| No effect | 0.31 | 0.39 | 0.51 | 0.53 |

The same within the noise (the empty scene alone differs by 0.08 ms): Godot already made one copy per camera.

**CPU ribbons and metaballs** (stage 5, 2026-12-19). ms per frame, mean of the medians, before = batch/11 (9ccf6b5b6),
after = `feat/285-ribbons` (01380a13c). `CpuRibbonFaceCamera` (camera-facing) and `direct-metaball` (does not read the
camera). Builds alternate in each series.

| Engine, draw | 1 view, before | 1 view, after | 2 views, before | 2 views, after |
|---|---|---|---|---|
| Unreal 5.9, 16 ribbons | 4.46 | 4.45 | 13.7 | 15.0 |
| Unreal 5.9, 64 ribbons | 12.61 | 12.59 | 42.2 | 47.2 |
| Unreal 5.9, 16 metaballs | 17.19 | 17.15 | 26.6 | 26.1 |
| Godot 4.8, 16 ribbons | 1.14 | 1.14 | 1.19 | 1.86 |
| Godot 4.8, 4 metaballs | 3.88 | 3.79 | 4.03 | 3.84 |
| Unity 6000.3, 16 ribbons | 1.62 | 1.57 | 1.92 | 2.45 |
| Unity 6000.3, 4 metaballs | 6.50 | 6.53 | 6.77 | 6.85 |

- Samples: Unreal 1 view 8, Unreal 2 views 2 (one run per build, so a rough figure), Godot and Unity 4.
- One view costs what it did in every engine.
- With two views, "before" drew the second view with the first one's facing. A ribbon now builds one strip per view; a
  metaball that does not read the camera stays one mesh and costs the same.
- Unreal's times rise within a run in both builds (the same 16 ribbons: 3.8 ms, then 5.1 ms later in the run), so
  compare only the two builds, not the rows with each other or with the first table.
- Unreal: `Libera.Runtime.Benchmark.PerView` with these packages in its slots (a fixtures folder of their own: the test
  runner's own arguments win over `-Extra`), and `-LiberaOneView` for the 1-view series.

Unity 6000.3, the other draws, four samples; "before #285" = c44b9ee24:

| Draw | 1 view, before #285 | 1 view, batch/11 | 1 view, after | 2 views, before #285 | 2 views, batch/11 | 2 views, after |
|---|---|---|---|---|---|---|
| 64 effects of one CPU sprite | 2.05 | 2.08 | 1.99 | 9.31 | 9.21 | 8.83 |
| 16 effects of 1,000 CPU particles | 3.44 | 3.70 | 3.67 | 29.7 | 30.5 | 29.9 |
| 16 effects of a GPU model that does not read the view | 2.29 | 2.21 | 2.21 | 3.81 | 3.81 | 3.72 |
| 16 effects of GPU particles | 2.40 | 2.35 | 2.37 | 4.15 | 3.63 | 3.81 |
| No effect | 0.48 | 0.50 | 0.41 | 0.70 | 0.70 | 0.59 |

- A second camera on 1,000 CPU particles cost about 26 ms in all three builds, so it predates #285. Fixed in #307, below.

Unity 6000.3, split screen (#307, 2026-12-19): play mode, two enabled cameras with half-screen viewports on one 1280x720
target, URP, D3D12, no manual Render; median ms per frame, two runs per build (before, after, after, before):

| Draw | 1 camera, before | 1 camera, after | 2 cameras, before | 2 cameras, after |
|---|---|---|---|---|
| 16 effects of 1,000 CPU sprites | 4.47, 4.51 | 2.89, 2.98 | 31.6, 30.8 | 5.35, 5.53 |
| 16 effects of 1,000 CPU models that do not read the view | 15.9, 16.1 | 3.93, 3.43 | 16.4, 16.4 | 3.26, 3.09 |
| 16 effects of 1,000 CPU models that read the view | 16.0, 15.9 | 3.02, 2.90 | 31.8, 31.9 | 7.94, 6.84 |
| No effect | 0.77, 0.77 | 0.78, 0.78 | 1.07, 1.07 | 1.09, 1.12 |

- The table above was taken on the built-in pipeline with a full target per camera. There the sprites went from 4.05 to 2.99
  (one camera) and from 31.5 to 5.49 (two), one run each.
- Cause: each GPU chain of a CPU sprite or model read all its instances back every frame to measure the Auto bounds. On
  D3D12 Unity makes a committed resource for each such read-back, about 0.5 ms of the main thread. One camera hid it for
  sprites, because 16 effects were one batch and so one chain; a card built per camera was not batched, so two cameras
  ran 32 chains. CPU models never batch and paid it with one camera too.
- Fix: the GPU reduces the instances to one number and 4 bytes are read back (cpu-particle-speed.md, "Bounds"), and the
  copies of one camera batch across effects (draw-batching.md). The batching is needed as well: without the read-back but
  unbatched, two cameras on the sprites still cost 11.5 ms (one run).
- Test: `LiberaSplitScreenVerification` counts the chains and the bytes read back per frame; it does not time.

**Becomes deletable on compute platforms:** the CPU sprite / model instance builds, CPU ribbon strip generation and
upload, the CPU metaball mesh upload, and per-engine copies of facing math. The CPU VM and builders stay as the
no-compute path and the reference.

**Decisions:** §1.1 (all made on 2026-12-17).
