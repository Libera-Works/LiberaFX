# Render Graph in compute, per view (design study, #285, 2026-12-17)

Question: should every Render Graph (CPU and GPU particles, Direct Draws; sprites, models, ribbons, metaballs, decals)
be evaluated in a compute shader once per view, writing the vertex / instance buffers the engine draws with any
material? Then one `.lsl` path serves CPU and GPU, and per-view correctness comes from dispatching once per view.
Status: design only. No code beyond what #285 milestone 1 already holds.

## Short answer

Yes for **sprites, models and ribbons**: put the Render Graph and the expansion in compute, per view, on every
platform with compute. **Metaballs** and **decals** keep their own path; neither depends on the camera unless the graph
reads it. A minimal CPU path stays only where there is no compute (Godot Compatibility, WebGL / GLES2-class targets),
with bit-parity tests.

Two engine gaps decide the details:

- Godot cannot write a mesh's vertex buffer from RenderingDevice.
- Unity cannot draw GPU-written instances with an unmodified built-in-pipeline shader.

## 1. Drawing GPU-written buffers with any material

| Renderer | Unreal | Unity | Godot |
|---|---|---|---|
| **Sprites** (quads) | **Today:** ISM primitive whose GPU Scene instances compute writes (`UpdatePrimitiveInstancesFromCompute`). Any material works (ISM usage). | **Today:** `RenderMeshIndirect`; the shader must include `LiberaGpuModel.hlsl` (procedural instancing). **For any material:** write 4 vertices per sprite into a Mesh `GraphicsBuffer` (raw target). Works with built-in and URP. | **Today:** MultiMesh; compute writes `multimesh_get_buffer_rd_rid`. Any material works. |
| **Models** | Same ISM / GPU Scene path. Any material works. | **URP:** BatchRendererGroup with DOTS instancing (URP Lit / Shader Graph support it). Compute writes the instance `GraphicsBuffer`, and any SRP-Batcher shader works. **Built-in:** our include is still needed (no GPU-driven instancing for unmodified shaders). | MultiMesh. Any material works. |
| **Ribbons** (strips) | **Today, GPU ribbons with an Engine Material:** `FLocalVertexFactory` over buffers that compute writes. Any material works (`LiberaGpuSurfaceState.h`). **Alternative:** our own vertex factory that pulls from the centerline and faces the camera in its vertex shader. That costs no memory per view, but materials need a usage flag (the engine's ribbon usage flag can be set automatically, as the engine's own ribbons do). | **Today, GPU ribbons with an Engine Material:** compute → Mesh raw vertex buffer → `RenderMeshIndirect`. Any material works. | **No API** writes a mesh surface's vertex buffer from RD. **Today (#181):** the material must include `libera_metaball.gdshaderinc`, which pulls the vertices from an image. **Options:** keep that include contract; or inject the include into a StandardMaterial3D's generated shader code (to prototype); or a MultiMesh of segment quads (affine, so joins crack). |
| **Metaballs** | GPU marching cubes → `FLocalVertexFactory` (exists). | Compute → Mesh vertex buffer (exists). | Include contract (exists). |
| **Decals** | Engine decal components placed from a readback 2–3 frames late (exists, CPU and GPU). | Same. | Same. |
| **Per view** | GPU Scene / vertex-factory buffers are per scene, not per view. Each view needs its own primitive copy, relevant in that view only (`GetViewRelevance`), with N buffers; or the vertex-pulling VF. RDG transient aliasing does not help: the vertex factory needs its buffer bound when `GetDynamicMeshElements` runs. | Cameras render one after another. Dispatch in `beginCameraRendering` (URP) or `Camera.onPreCull` (built-in) right before that camera draws, so **one buffer** serves every camera. | One copy per camera on that camera's LOD view layer (the #249 / #285 copies), so N buffers. |

## 2. Values the CPU still needs

| Value | Today | Under compute |
|---|---|---|
| **Bounds (culling)** | CPU Auto box from CPU positions plus the reach of the Render Graph (Unreal reads it back asynchronously). GPU draws use Fixed bounds. | The same. The simulation box stays on the CPU for CPU particles. The Render Graph reach comes from the async readback (Unreal has it; Unity and Godot add it) or from Fixed bounds. |
| **Draw order between draws** | CPU anchor per draw (sort-order.md). | Unchanged. It is per draw, not per particle. |
| **Particle sort** | CPU sort for CPU draws; the gpu-particle-sort kernel for GPU draws. | GPU sort for everything, per view (sort depends on the camera). |
| **Engine registration** (instance counts, primitives) | Capacity on the CPU; the live count on the GPU through indirect args. | Unchanged. Capacity is known on the CPU, and the GPU writes the count. |
| **LOD band / fade** | Per scope and view on the CPU (anchor distance). | Unchanged. It is a per-view uniform. |
| **Statistics** | CPU particle counts come from the simulation. | Unchanged. Vertex and instance counts stay engine-side. |
| **Decal placement, Point Set / editor reads of Render Graph outputs** | Readback. | Readback (2–3 frames late, as now). Decals are view-independent unless the graph reads the camera, which is a compile error. |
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
- `per_view_smoke` / `LiberaPerViewVerification`. They are the acceptance tests.

**Stages:**
1. **CPU sprites.** Already on the GPU chain everywhere (#151). Make it the only path where compute exists. Delete the
   engines' CPU sprite instance builds there.
2. **CPU models.** Generalize `CompileCpuSprite` to every CPU renderer (`CompileCpuRenderer`: particle words uploaded,
   CPU-only inputs as custom attributes) and draw through the GPU model chain. Unity built-in keeps the include; URP
   moves to BatchRendererGroup for any material.
3. **Ribbons.** One centerline buffer (CPU ribbons upload theirs; GPU ribbons build theirs) and one shared Expand kernel
   (`GpuTopologySurface`, generalized):
   - indexed, 2 vertices per point instead of 6 per quad;
   - no 65 536-quad cap;
   - dispatched per view.

   Then delete `LbTopologyPaths` strip building and the CPU ribbon meshes on compute platforms. Godot keeps the include
   contract for Engine Materials until injection is proved. Unreal starts on buffers per view, with a vertex-pulling
   vertex factory as the follow-up if memory per view matters.
4. **Metaballs.** CPU metaballs move to the GPU metaball chain. The CPU mesher stays for no-compute only.
5. **Decals.** Run the Render Graph on the GPU and read back, for CPU decals too (GPU decals already do this).
6. **Batching.** Per-view dispatches go across effects in one list / one dispatch (#265, #278).
7. **Unreal per-view pass** (#285 remainder). Primitives per view, or the pulling vertex factory, inside #265's batches.

**Becomes deletable on compute platforms:** the CPU sprite / model instance builds, CPU ribbon strip generation and
upload, the CPU metaball mesh upload, and per-engine copies of facing math. The CPU VM and builders stay as the
no-compute path and the reference.

**Open decisions:**
- **Godot Engine Material ribbons:** the include contract, or shader-code injection.
- **Unreal ribbons:** buffers per view, or the vertex-pulling vertex factory.
- **Unity built-in models:** accept the include, or require URP for any material.
