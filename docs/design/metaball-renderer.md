# CPU / GPU Metaball Renderer

Status: design (2026-12-09). Implementation order: definition and editor → compiler and package → C++ Core → Shader SDK → Unreal → Godot → Unity.

## 1. Goals

- Add **CPU Metaball Renderer** (`CpuParticleMetaballRenderer`, also available as Direct Metaball Renderer in `directDraw`) and **GPU Metaball Renderer** (`GpuParticleMetaballRenderer`).
- Both renderers share the same Render Graph contract (`position`, `radius`, `weight`, `color`) and produce a fused 3D iso-surface triangle mesh using **Marching Cubes**.
- Support **existing materials** (`EngineMaterial` and `ProceduralMaterial`, or a built-in default opaque/lit material when unconnected) and **per-vertex color** blended across contributing metaballs.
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
- Surface normal at vertex $p$: central-difference gradient of $F$ on the voxel grid (or analytical gradient $-\sum_i \nabla f_i(p)$), normalized. Using central differences on the evaluated scalar grid keeps CPU and GPU Marching Cubes identical and requires only 6 grid reads per edge/vertex.

## 4. Architecture Across Layers

### 4.1 Definition & Editor
- `Assets/Nodes/CpuParticleMetaballRenderer.json`: `rendererTarget: "Cpu"`, `rendererCards` for `cpuParticle` ("CPU Metaball Renderer") and `directDraw` ("Direct Metaball Renderer"), `inputPorts`: `material`, `parameters`: `isoLevel`, `voxelSize`, `maxGridResolution`, `particleMaterialBindings`.
- `Assets/Nodes/GpuParticleMetaballRenderer.json`: `rendererTarget: "Gpu"`, `rendererCards` for `gpuParticle` ("GPU Metaball Renderer"), `parameters`: `flowId`, `materialSchema`, `isoLevel`, `voxelSize`, `maxGridResolution`.
- `RenderGraphSchema.CreateDefault`: wires `particle.position -> position` and `particle.color -> color` (no billboard `MatrixAxes` needed).
- `GpuSpriteRenderer` enum / `GpuRenderGraph` / `GpuParticleEditorService`: add `Metaball` renderer option alongside `Sprite` and `Model`.

### 4.2 Compiler & Package
- Package renderer binding `kind = "builtin:metaball"` with `isoLevel`, `voxelSize`, `maxGridResolution`, and `material`.
- `LbSpawnablePackage` (C# writer + C++ reader): serialize/deserialize metaball renderer settings cleanly (prerelease policy: bump package version if needed, no legacy readers).
- Fixture generator in `Tests/` (`--metaball-fixture <dir>` or part of renderer fixtures) producing CPU and GPU metaball test packages.

### 4.3 C++ Core (CPU Metaball Mesher)
- `Runtime/include/liberafx/LbMetaballMesher.h` & `Runtime/Core/LbMetaballMesher.cpp` (+ `LbUnrealMetaballMesher.cpp` wrapper).
- Input: array of metaball spheres (`position[3]`, `radius`, `weight`, `color[4]`), `isoLevel`, `voxelSize`, `maxGridResolution`.
- Steps:
  1. Compute tight AABB of active spheres (`radius > 0`, `weight > 0`), padded by 1 voxel.
  2. Determine grid dimensions `(nx, ny, nz)` clamped to `maxGridResolution`.
  3. Splat each sphere only into its local AABB of grid vertices, accumulating `density` and `density * color`.
  4. Run Marching Cubes over `(nx - 1) x (ny - 1) x (nz - 1)` cells, interpolating edge positions, central-difference normals, and blended vertex colors.
- Output: flat vertex array (`position`, `normal`, `uv`, `color`) and triangle `indices` in effect space (transformed to host space by the engine glue).
- Covered by native `ctest` in `Runtime/tests/MetaballMesherTests.cpp`.

### 4.4 Shader SDK (GPU Metaball)
- `Runtime/Shared/Shaders/GpuMetaball/GpuMetaball.shader.json` + `GpuMetaball.lsl`.
- Portable compute kernels using `LiberaAtomicAdd_` (fixed-point `uint` scaled by e.g. `4096.0` for density and color accumulation):
  1. `Clear`: resets `Bounds` (atomic min/max initialized to sentinel) and `DrawArgs` (`vertexCount = 0`, `instanceCount = 1`).
  2. `ReduceBounds`: computes effect-space AABB from active `Particles` + `Outputs` (`position`, `radius`, `weight`), stores `Bounds` + derived grid origin & voxel size.
  3. `ClearGrid`: zeroes `Grid` buffer (`5 * gridVertexCount` `uint`s: density, r, g, b, a).
  4. `Splat`: each thread (per particle) splats its Wyvill contribution into the covered voxel vertices via `LiberaAtomicAdd_Grid`.
  5. `March`: each thread (per voxel cell) evaluates the 8 corners, looks up the Marching Cubes edge/triangle table, interpolates vertex position (transformed to host space via `Rows`), normal, and RGBA color, and appends triangles to `Vertices` via `LiberaAtomicAdd_DrawArgs`.
- Generated for Unreal (`.usf`), Unity (`.compute`), and Godot (`.h` GLSL) via `LiberaFxConverter shaders`, verified with `--verify` and `--shader-sdk`.

### 4.5 Engine Glue (Unreal → Godot → Unity)
- **Unreal**:
  - CPU: `FLiberaDynamicMeshPrimitive` / `ULiberaProceduralMesh` or `LiberaNativeRenderPrimitives` triangle mesh with vertex colors + material.
  - GPU: RDG compute passes (`Clear` → `ReduceBounds` → `ClearGrid` → `Splat` → `March`) writing vertex buffer + indirect draw args, rendered with bound `UMaterialInterface` (VertexColor + ProceduralMaterial support).
- **Godot**:
  - CPU: `ArrayMesh` / `RenderingServer::mesh_add_surface_from_arrays` with `ARRAY_VERTEX`, `ARRAY_NORMAL`, `ARRAY_COLOR`, `ARRAY_INDEX` + material.
  - GPU: `RenderingDevice` compute dispatches writing storage vertex buffer + indirect draw / mesh surface, rendered with bound material.
- **Unity**:
  - CPU: `UnityEngine.Mesh` (`vertices`, `normals`, `colors`, `triangles`) drawn via `Graphics.RenderMesh` / `MeshFilter` + material.
  - GPU: `ComputeShader` dispatches writing `GraphicsBuffer` (`StructuredBuffer<MetaballVertex>` + `IndirectArguments`) drawn via `Graphics.RenderPrimitivesIndirect` with material reading vertex buffer by `SV_VertexID`.

## 5. Progress
- [x] Design document written (`docs/design/metaball-renderer.md`)
- [x] Layer 1: Node definitions & editor rules
- [x] Layer 2: Compiler, package & fixtures
- [x] Layer 3: C++ Core & `ctest` (`MetaballMesherTests` passed)
- [x] Layer 4: Shader SDK (`GpuMetaball` generated & DXC verified)
- [x] Layer 5: Unreal runtime wired (pending engine build & test)
- [x] Layer 6: Godot runtime wired (pending engine build & test)
- [x] Layer 7: Unity runtime wired (pending engine build & test)
- [ ] Layer 8: Full verification & user docs (EN/JA)
