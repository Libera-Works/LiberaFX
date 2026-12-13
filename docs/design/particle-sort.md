# Per-particle sort inside one renderer (#168)

Status: CPU renderers done in Core and the Unreal, Godot and Unity glue (2026-12-13, engine runs pending). GPU sort
kernels and their CPU twin are done; the engines do not dispatch them yet (§5).

Alpha-blended smoke and clouds need their particles drawn back to front. The order between renderers and between
effects is the Draw Stack (sort-order.md, #130); this note is the order of the particles inside one renderer.

## 1. Authoring

The CPU Sprite and CPU Model renderer cards (and their Direct cards) have **Sort particles** (`sortMode`):

| Mode | Package | Order |
| --- | --- | --- |
| No (simulation order) | absent | the order the simulation keeps its particles (today's behaviour) |
| View depth | `viewDepth` | farthest along the camera's forward first |
| Distance from camera | `distance` | farthest from the camera position first |
| Oldest first | `oldestFirst` | larger age first (the youngest end on top) |
| Youngest first | `youngestFirst` | smaller age first |

Ribbons and metaballs have no Sort Mode: a ribbon is one strip and a metaball one surface. GPU cards get it when the
engines dispatch the GPU sort (§5).

## 2. Core rule (liberafx/LbParticleSort.h)

- The key uses the Render Graph's position output and the Render View, both in effect space, after the evaluation and
  before the host conversion (a similarity: the order is the same in host space). So a Camera Wrap, an offset or any
  graph-driven position sorts where it is drawn.
- View depth: −dot(p − camera, forward). Distance: −|p − camera|² (no square root). Oldest: −age. Youngest: age.
  Ascending keys give the draw order.
- The key is rounded to binary32, the GPU's precision. A non-finite key becomes +∞ (last).
- Equal keys keep ascending particle id on the CPU and ascending slot on the GPU, so every engine draws the same
  sequence. `sortParticles` is allocation-free (the caller owns the key scratch); `libera_particle_sort` is its C ABI.
- The view is the scope's Render View camera (the one the Render Graph is evaluated for). Split screen and VR eyes
  share that order; per-view sorting would need one evaluation per view and is not done.

## 3. Engines (CPU renderers)

- Unreal (`LiberaSpawnableRenderCpuSprites.cpp`, `LiberaSpawnableRenderCpuModels.cpp`): instances are written in the
  draw order; the material's particle index channel keeps pointing at the particle's own values.
- Godot (`LiberaFxGodotCpuParticles.cpp`): the particles, their Render Graph outputs and the procedural material rows
  are permuted into draw order once, so the instance writing below is unchanged.
- Unity (`LiberaFxCpuParticleRenderInstance.cs`, `LiberaFxCpuModelRenderer.cs`): sprite instances in draw order;
  models fill and submit their pooled per-particle submissions rank by rank.
- A sprite composition stays part-major (all particles' part 0, then part 1, …), each part's particles in draw order,
  so the composition's layer order is kept.
- One instanced draw keeps its instance order on the GPU, so the engine's own translucency sort (per draw, by the
  #130 anchor) and this per-particle order combine.

## 4. Cost

Measured by `liberafx_particle_sort_tests` (Release, one thread): 10,000 particles ≈ 0.7 ms, 100,000 ≈ 8.6 ms per
renderer and frame. No allocation after the first frame (the scratch grows with the particle count). Recorded in
`docs/site/limits-and-costs.md` with the limit `gpu-particle-sort`.

## 5. GPU (kernels done, engine dispatch remaining)

- Shader SDK module `gpu-particle-sort` (`Runtime/Shared/Shaders/GpuParticleSort`): **Keys** writes (sortable key bits,
  slot) for a power-of-two table (dead slots and padding 0xffffffff, last); **Step** is one bitonic compare-exchange pass
  for (j, k). log2(N)·(log2(N)+1)/2 Step dispatches sort N entries; the network gives the same result on every GPU.
- `LiberaGpu.Core.GpuParticleSort` is the CPU twin (gpu-core test: keys, the network against a stable sort, dead slots,
  ties).
- Core already reads `sortMode` on GPU renderer bindings (`LiberaGpuRendererInfo.sortMode`).
- Remaining per engine: allocate the Keys table (8 bytes per entry), run Keys + Steps after the renderer's Render Graph
  kernel, and let the sprite / model instance kernels read `Keys[rank].y` as the slot (a new `Order` input of
  gpu-sprite-instances and gpu-model-instances, identity when unsorted). Then the GPU cards offer Sort Mode and the
  `gpu-particle-sort` limit goes away.
