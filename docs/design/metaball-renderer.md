# CPU / GPU Metaball Renderer

Status: design (2026-12-09). Implementation order: definition and editor → compiler and package → C++ Core → Shader SDK → Unreal → Godot → Unity.

This page is about balls. Boxes, capsules and rings (#489) are in [metaball-shapes.md](metaball-shapes.md).

## 1. Goals

- Add **CPU Metaball Renderer** (`CpuParticleMetaballRenderer`, also available as Direct Metaball Renderer in `directDraw`) and **GPU Metaball Renderer** (`GpuParticleMetaballRenderer`).
- Both renderers share the same Render Graph contract (`position`, `radius`, `weight`, `color`) and produce a fused 3D iso-surface triangle mesh using **Marching Cubes**.
- Support **existing materials** (`EngineMaterial` and `ProceduralMaterial`; the compiler adds a plain one when unconnected, [plain-material.md](plain-material.md)) and **per-vertex color** blended across contributing metaballs.
- Zero CPU readback on the GPU path: the Shader SDK compute kernels splat particles into a 3D voxel grid, extract Marching Cubes triangles into a GPU vertex buffer, and draw via indirect draw / engine procedural mesh primitives.

## 2. Render Graph Contract

Both `CpuParticleMetaballRenderer` and `GpuParticleMetaballRenderer` declare the same Render Graph outputs:

| Output ID | Port Type | Space | Default | Meaning |
|---|---|---|---|---|
| `position` | `FloatX3` | `Position` | `particle.position` | Metaball center in effect/world space |
| `radius` | `Float` | `Length` | `0.25` | Influence radius (field reaches 0 at `d >= radius`) |
| `weight` | `Float` | `None` | `1.0` | Scalar weight (positive; 0 disables particle) |
| `color` | `Color` | `None` | `particle.color` | RGBA color blended onto surface vertices |

Renderer parameters (on the renderer node / GPU renderer settings):

- `isoLevel` (`float`, default `0.5`, clamped `0.01..4.0`): surface threshold $F(p) = \text{isoLevel}$.
- `voxelSize` (`float`, default `0.1`, clamped `0.01..10.0`): target voxel edge length in effect metres.
- `maxGridResolution` (`int`, default `48`, clamped `8..96`): maximum grid cells per axis. If the particle bounds exceed `maxGridResolution * voxelSize`, the effective voxel size scales up so the grid never exceeds `maxGridResolution^3` cells.
- `material` (`Material` input port on CPU / Direct, `materialSchema` + `material` binding on GPU): `EngineMaterial`, `ProceduralMaterial`, or built-in default when unconnected.

## 3. Scalar Field, Normals & Color Blending

For each active particle $i$ with center $c_i$, radius $r_i > 0$, weight $w_i > 0$, and color $C_i$:

- Let $d = \|p - c_i\|$ and $q = \text{clamp}(1 - (d / r_i)^2, 0, 1)$.
- Wyvill polynomial kernel:
  $$f_i(p) = w_i \cdot q^3$$
  This kernel has $C^2$ continuity and vanishes smoothly with zero derivative at $d = r_i$, giving strictly bounded support.
- Total field: $F(p) = \sum_i f_i(p)$.
- Blended vertex color:
  $$C(p) = \frac{\sum_i f_i(p) \, C_i}{\sum_i f_i(p)}$$
  All weights are positive, so a blended colour lies between the colours of its spheres. Nothing clamps it (#567): light above 1 and an alpha outside 0 to 1 reach the material, as on the other renderers.
- Surface normal at vertex $p$: central-difference gradient of $F$ on the voxel grid (or analytical gradient $-\sum_i \nabla f_i(p)$), normalized. Using central differences on the evaluated scalar grid keeps CPU and GPU Marching Cubes identical and requires only 6 grid reads per edge/vertex.

## 4. Architecture Across Layers

### 4.1 Definition & Editor
- `Editor/Assets/Nodes/CpuParticleMetaballRenderer.json`: `rendererTarget: "Cpu"`, `rendererCards` for `cpuParticle` ("CPU Metaball Renderer") and `directDraw` ("Direct Metaball Renderer"), `inputPorts`: `material`, `parameters`: `isoLevel`, `voxelSize`, `maxGridResolution`, `particleMaterialBindings`.
- `Editor/Assets/Nodes/GpuParticleMetaballRenderer.json`: `rendererTarget: "Gpu"`, `rendererCards` for `gpuParticle` ("GPU Metaball Renderer"), `parameters`: `flowId`, `materialSchema`, `isoLevel`, `voxelSize`, `maxGridResolution`.
- `RenderGraphSchema.CreateDefault`: wires `particle.position -> position` and `particle.color -> color` (no billboard `MatrixAxes` needed).
- `GpuSpriteRenderer` enum / `GpuRenderGraph` / `GpuParticleEditorService`: add `Metaball` renderer option alongside `Sprite` and `Model`.

### 4.2 Compiler & Package
- Package renderer binding `kind = "builtin:metaball"` with `isoLevel`, `voxelSize`, `maxGridResolution`, and `material`.
- `LbSpawnablePackage` (C# writer + C++ reader): serialize/deserialize metaball renderer settings cleanly (prerelease policy: bump package version if needed, no legacy readers).
- Fixture generator in `Tests/` (`--metaball-fixture <dir>` or part of renderer fixtures) producing CPU and GPU metaball test packages.

### 4.3 C++ Core (CPU Metaball Mesher)
- `Core/include/liberafx/engine/Renderer/LbMetaballMesher.h` & `Core/Source/Renderer/Metaball/LbMetaballMesher.cpp` (+ `LbUnrealMetaballMesher.cpp` wrapper).
- Input: array of metaball spheres (`position[3]`, `radius`, `weight`, `color[4]`), `isoLevel`, `voxelSize`, `maxGridResolution`.
- Steps:
  1. Compute tight AABB of active spheres (`radius > 0`, `weight > 0`), padded by 1 voxel.
  2. Determine grid dimensions `(nx, ny, nz)` clamped to `maxGridResolution`.
  3. Keep the grid in bricks of 8 x 8 x 8 points. Only bricks that a ball reaches exist; each has the list of its balls in their given order. Sum `density` there, and note for each point if it is inside (one bit a point, a row of bits for each `(y, z)`).
  4. Sum `density * color` again only for the rows of points next to the surface.
  5. One vertex for each pair of neighbouring points with the surface between them, numbered row by row: position, central-difference normal, blended color.
  6. Run Marching Cubes over the cells with inside and outside corners (found from the bits), x fastest, then y, then z. A triangle finds its vertices by counting bits.
- Output: vertices (`position`, `normal`, `uv`, `color`), shared by the triangles around them, and triangle `indices` in effect space (transformed to host space by the engine glue).
- Balls at rest keep their mesh (#492). `LbMetaballMemory.h` holds what a surface was last built from: the balls after the
  Render Graph, the settings and what the host works into the vertices (its basis). Each engine asks `mustBuild` first and
  neither builds nor uploads when every bit is the same. A Render Graph that reads the camera changes the balls, so such a
  surface follows the camera as before. C ABI: `libera_metaball_memory_*`.
- One surface for several renderers (#499): when an earlier CPU metaball of the same scope has the same balls, settings and place (`SurfaceMemory::sameAs`), Godot and Unity draw its mesh (one build, one upload) and Unreal takes its Core mesh (one build; each scene proxy has GPU buffers of its own, so the upload stays). A mesh that two renderers draw is not written again by the borrower.
- The adapters give the game's threads to `BuildMesh` (docs/design/thread-provider.md); the bits do not depend on them.
- Covered by native `ctest` in `Core/tests/Renderer/Metaball/MetaballMesherTests.cpp` and `MetaballSurfaceTests.cpp` (the same surface as summing every ball at every point and looking at every cell).

### 4.4 Shader SDK (GPU Metaball)
- `Core/Shared/Shaders/GpuMetaball/GpuMetaball.shader.json` + `GpuMetaball.lsl`.
- Density and colour accumulate as fixed-point `uint` (scaled by `4096.0`; colours signed, in two's complement) with `LIBERA_ATOMIC_ADD`; the bounds use `LIBERA_ATOMIC_MIN` / `LIBERA_ATOMIC_MAX` on order-preserving float encodings (single hardware atomics, no compare-exchange retry loop).
- A sphere takes part only when its position, radius, weight and colour are finite and radius and weight are positive (the same rule as Core's mesher).
- Kernels, in dispatch order:
  1. `Clear` [1]: resets `Bounds` (min sentinels) and `DrawArgs` (`vertexCount = 0`, `instanceCount = 1`).
  2. `ReduceBounds` [per particle]: effect-space AABB of the active spheres.
  3. `FinalizeBounds` [1]: grid origin, voxel size and `(nx, ny, nz)` clamped to `maxGridResolution` (8..96).
  4. `ClearGrid` [per grid cell, `ceil(res^3 / 64)` groups]: zeroes the cell's five words (density, r, g, b, a). One thread a cell keeps the 96^3 maximum at 13824 groups, inside the 65535 groups-per-dimension limit.
  5. `Splat` [per particle]: the Wyvill contribution into the covered grid vertices.
  6. `March` [per cell, 4x4x4 groups]: Marching Cubes with the triangle table (`libera_metaball_tri_table` / `liberafx::metaball::TriTable()`), host-space vertices through `Rows`, appended three at a time; a triangle that would pass `MaxVertices` is dropped.
  7. `FinalizeDraw` [1]: clamps `DrawArgs[0]` to the whole triangles written (`MaxVertices - MaxVertices % 3`), so the indirect draw never reads past the buffer.
- `MaxVertices` is `liberafx::metaball::GpuVertexBudget(maxGridResolution)` in every engine: `72 * res^2`, clamped to 49152..786432, a multiple of 3 (Unity replicates the formula in C#).
- Generated for Unreal (`.usf`), Unity (`.compute`), and Godot (`.h` GLSL) via `LiberaFxConverter shaders`.

### 4.5 Engine Glue (Unreal → Godot → Unity)
Every engine: the CPU renderer evaluates the Render Graph with the Draw Matrix and the Render View, builds the mesh with Core (`BuildMesh`, or `libera_metaball_memory_build` from C#) and draws it with the Material pin: an Engine Material (textures, inputs and Fluid generated textures), or a Procedural Material. The GPU renderer runs its Render Graph, the seven SDK kernels and a small engine glue pass, then draws indirectly with no readback.
- **Unreal**:
  - Vertex colour: linear light in four half floats (8 bytes instead of the 4 of `FColor`), read through the view of the local vertex factory's manual vertex fetch. Its declaration takes `VET_Color` only, so where the platform has no manual fetch (mobile renderer, some Metal) both renderers write 8-bit colours from 0 to 1. Before #567 the bytes were sRGB-encoded and the material read them as they were: too bright. A GPU ribbon's surface has the same buffers.
  - CPU: `FLiberaCpuMetaballSurface` (host space; position 12, tangents 8, UV 8, colour 8: 36 bytes a vertex), drawn by `FLiberaNativeRibbonPrimitive`. The buffers stay until the surface is built again; before #567 each view uploaded 56 bytes a vertex in every frame. Engine Materials need no instanced-mesh usage flag. The batch's upload arrays and fence are declared before the primitive so the primitive is removed first.
  - GPU: `FLiberaGpuEffectRuntime::WriteMetaballSurface` (one render command a frame after the simulation) → `LiberaGpuMetaballVertexWriter.usf` copies the SDK vertices into `FLocalVertexFactory` buffers and writes `FRHIDrawIndexedIndirectParameters`; `FLiberaGpuMetaballSurface::Draw` submits an indirect mesh batch over an identity index buffer. World-size bounds (the extent is only known on the GPU).
- **Godot**:
  - CPU: `ArrayMesh` in effect space under the draw transform (the basis is applied once). Godot's axes mirror the effect's, and under a mirrored instance Godot turns the normals of a two-sided material inwards, so the mirror is in the vertices and not in the instance (as for models); visibility follows the CPU scope. `COLOR` of a Godot mesh has 8 bits, so the exact colour is in `CUSTOM0` as half floats (8 bytes a vertex more); the built-in shaders and `LIBERA_METABALL_VERTEX` read that one.
  - GPU: one compute list (Render Graph, the seven kernels, a publish kernel into an RGBA32F texture with the vertex count in its last row); a `MultiMeshInstance3D` of index-only chunks whose vertex shader fetches by vertex index.
  - Godot cannot write a mesh's vertices from the GPU, so a GPU surface's Engine Material must fetch them: a `ShaderMaterial` whose shader includes `shaders/libera_metaball.gdshaderinc` and calls `LIBERA_METABALL_VERTEX` first in `vertex()` (the built-in GPU shaders embed the same include; the runtime turns `libera_metaball_gpu` on only for the GPU surface, so the material also draws CPU meshes). With any other material only the vertex colour is drawn, with one warning.
- **Unity**:
  - CPU: a reused `Mesh` in Unity world space, triangle winding reversed for a mirrored basis.
  - GPU: `LiberaGpuMetaballMesh.compute` copies the SDK vertices into the mesh's raw vertex buffer and writes `IndirectDrawIndexedArgs`; drawn with `Graphics.RenderMeshIndirect`.

### 4.6 Material links
Particle material links (a particle value per material input) are rejected on Metaball cards, CPU and GPU: the surface fuses many particles, so no single particle owns a surface point. Drive the surface through the Render Graph's Color output. Fluid generated textures bound to a CPU or Direct Metaball card's Engine Material are supported; a GPU Metaball card's Engine Material takes none (as for GPU Sprite cards).

## 5. Progress
- [x] Design document written (`docs/design/metaball-renderer.md`)
- [x] Layer 1: Node definitions & editor rules
- [x] Layer 2: Compiler, package & fixtures (`CommentImageSmokeTests --metaball-fixture <dir>`; material links rejected)
- [x] Layer 3: C++ Core & `ctest` (`MetaballMesherTests` incl. non-finite spheres, `MetaballInteropTests`)
- [x] Layer 4: Shader SDK (`GpuMetaball`: atomic min/max, vertex cap, per-cell grid clear)
- [x] Layer 5: Unreal runtime: CPU (materials, lifetime fix, built-in `Emission = 1.0f`) and GPU (compute + indirect mesh draw) verified (`Libera.Runtime.Spawnable.MetaballFixtures`, `Tests/Engines/metaball.py` in D3D12 for CPU, GPU and Direct)
- [x] Layer 6: Godot runtime: CPU (Draw Matrix, Render View, materials, visibility, basis) and GPU (`TEXTURE_USAGE_CAN_COPY_TO_BIT` fix) verified (`Tests/metaball_smoke.gd` on Forward Mobile and Forward+ for CPU, GPU and Direct)
- [x] Layer 7: Unity runtime: CPU metaball renderer and GPU surface verified (`LiberaMetaballVerification` for CPU, GPU and Direct)
- [x] Layer 8: Full verification & user docs (EN/JA)
