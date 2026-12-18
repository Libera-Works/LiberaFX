# Particle sort methods (#226)

Status: design 2026-12-15. Builds on the per-renderer particle sort of #168 / #175 (particle-sort.md).

Today a Sprite or Model renderer picks **what** to sort by (Sort mode: none, view depth, distance, oldest first,
youngest first) and always sorts exactly. An exact sort costs O(N log N) on the CPU (≈ 8.6 ms for 100,000 particles)
and a bitonic network of log2(N)·(log2(N)+1)/2 dispatches on the GPU (153 dispatches at 131,072 slots). Smoke and
dust rarely need exact order: drawing roughly back to front is enough. #226 adds **how** to sort: a Sort method.

## 1. Methods

| Method | Package | Order guarantee | Cost |
| --- | --- | --- | --- |
| Exact | absent / `exact` | every particle in key order (today) | CPU O(N log N); GPU bitonic, ~log²N dispatches |
| Cells | `cells` | the renderer's box is cut into n×n×n cells (n = 2–8); cells are drawn back to front by their **centre**, particles inside one cell in spawn order | CPU O(N + n³ log n³); GPU 4 dispatches |
| Buckets | `buckets` | the key range is cut into B buckets (B = 16–512); buckets in key order, particles inside one bucket in spawn order | CPU O(N + B); GPU 4 dispatches |

- Cells is the "split the space, sort the cell centres" idea of the issue. A uniform grid is used rather than an
  adaptive octree: an octree of depth d over a box is the same set of cells as a 2^d grid, and a fixed grid keeps the
  cost and the error bound independent of where the particles are. n = 2, 4, 8 are octree depths 1, 2, 3.
- Buckets is the "few-bit key, one counting pass" idea: the same as a one-digit radix sort.
- The approximate methods apply to **View depth** and **Distance** only. Age modes are always exact (an age has no
  box to cut; Oldest First is nearly spawn order already). The Inspector hides the method for them; the compiler
  writes nothing.
- Frame-to-frame incremental sorting (also in the issue) is not added: it makes the order depend on history, which
  breaks "same frame, same order" (§3). Rejected.

### Error bound (what an artist can rely on)

- Cells: two particles are drawn in the wrong order only when their cells' centres compare the other way than they
  do. For View depth the wrong order is limited to particles whose depths differ by less than the depth extent of one
  cell (the cell diagonal projected on the forward axis, at most √3 × cell size). For Distance the same holds for the
  distance. Particles outside the box are placed in the nearest edge cell.
- Buckets: particles in the same bucket keep spawn order, so the wrong order is limited to key differences below one
  bucket width ((max − min) / B of the key range over the box). Keys outside the range go to the first or last bucket.
- The tests check exactly these bounds (§6).

## 2. Settings and format

Renderer parameters (CPU Sprite, CPU Model, their Direct cards, GPU Sprite, GPU Model), next to `sortMode`:

| Parameter | Values | Default |
| --- | --- | --- |
| `sortMethod` | `Exact`, `Cells`, `Buckets` | `Exact` |
| `sortCells` | 2–8 (cells per axis) | 4 |
| `sortBuckets` | 16–512 | 128 |

Package (draw entry and GPU renderer binding): `"sortMethod": "cells" | "buckets"` and `"sortResolution": n or B`,
written only when the mode is View depth or Distance and the method is not Exact. Absent = Exact, so every package
written before keeps its meaning (format versions stay 1). Core rejects an unknown method or a resolution out of range
(InvalidBinary).

Core: `ParticleSortSettings { mode, method, resolution }` replaces the bare `ParticleSortMode` in
`DrawDescription` and the GPU `Renderer` binding. C ABI: `LiberaDrawInfo` and `LiberaGpuRendererInfo` get
`sortMethod` and `sortResolution` appended (uint32 each); `libera_particle_sort` takes the method and resolution.

## 3. Determinism

- The same frame gives the same order on every run, platform and engine. No atomics decide an order; histograms use
  atomic adds only for counts (commutative), every rank is computed from integers.
- Ties: equal cells or buckets keep spawn order — ascending particle id on the CPU, ascending slot on the GPU (the
  #168 rule).
- Cell index: floor((p − boxMin) × invCellSize) per axis, clamped to [0, n − 1]. invCellSize is computed once by the
  host in binary32; the shader does one multiply per axis (no division, no fused add), so CPU twin and GPU agree.
- The cell order (sorting n³ ≤ 512 cell centres) and the bucket range are computed on the host by Core
  (`particleSortPlan`) and uploaded; every engine calls the same Core function, so the GPU gets identical plans.

## 4. CPU (Core `LbParticleSort.cpp`)

- Cells: measure the box of the live sort positions (min/max per axis; exact), cut it into n³ cells, sort the cells by
  their centre's key (ties: cell index), give each particle its cell's rank as a digit, counting sort by digit.
- Buckets: key per particle as today; min/max over the keys; digit = clamp(floor((key − min) × B / (max − min)), 0,
  B − 1); counting sort. A non-finite key goes last (digit B).
- Counting sort is stable over particle index. Ties must keep ascending particle id (#168), so Core checks in one pass
  whether ids already ascend with the index (the usual case) and otherwise sorts each digit's range by id.
- Allocation-free as before: the caller's scratch grows to count floats + count uint32 + digits.

## 5. GPU (Shader SDK module `gpu-particle-bucket-sort`)

The grid for a GPU renderer is its **Fixed bounds box** (bounds.md; GPU renderers are always Fixed). A renderer without
bounds sorts Exact. The kernels write the same `Keys` / Order table as the exact sort, so the instance kernels are
unchanged (rank r draws slot `Order[r].y`).

1. **Digits** (per slot): live slot → digit from its cell (`CellRanks[cell]`) or bucket; dead slot → digit D (last).
   `Digits[slot] = d`; `Counts[d × blocks + slot / 256] += 1` (atomic add, a count).
2. **Offsets** (per digit): walks its blocks in order and turns the counts into running offsets; writes the digit's
   total.
3. **Bases** (one thread): exclusive sum over the D + 1 totals.
4. **Scatter** (per slot): its rank inside its block = the number of earlier slots of the same block with the same digit
   (≤ 255 reads, no shared memory needed); writes `Order[base + blockOffset + rank] = (digit, slot)`.

Four dispatches instead of ~log²N; the scatter reads at most 255 words per slot. The Shader SDK has no group-shared
memory, so the design uses global counts only. Buffers per renderer: Digits (Capacity), Counts ((D + 1) × blocks),
Totals (D + 1), CellRanks (≤ 512, uploaded with the plan).

The C# twin (`LiberaFx.Converter.Gpu.GpuParticleBucketSort`) computes the same order; the engines check a fixture against it.

## 6. Tests

- Core (`liberafx_particle_sort_tests`): Exact unchanged; Cells and Buckets produce a permutation, keep spawn order inside
  a cell / bucket, and every inverted pair is within the §1 bound; timings for 10k / 100k / 1M (Exact vs Cells vs
  Buckets).
- gpu-core: the twin against a reference counting sort (dead slots, ties, capacities 5, 37, 300, 70,000).
- Engines: the `--gpu-particle-sort-fixture` gains Cells and Buckets cases; Unreal `Libera.GPU.Compute.ParticleSort`,
  Godot `gpu_particle_sort_smoke`, Unity `LiberaGpuParticleSortVerification` must match the twin exactly.
- Visual: overlapping translucent particles drawn with Exact and with Cells differ by at most the bound (the existing
  sort visual check, run per method).

## 7. Editor

- Inspector, under Sort mode: **Sort method** (Exact / Cells / Buckets) and its detail (cells per axis, buckets), shown
  only for View depth and Distance.
- The tooltip and the docs give the cost in plain numbers from §6 (for example "100,000 particles: Exact ≈ 8.6 ms,
  Cells ≈ x ms on the CPU") and the error in metres for Cells ("order can be wrong only between particles closer than
  one cell"). GPU: "Exact: about 150 passes at 100,000 slots; Cells and Buckets: 4 passes".
- The renderer card shows the method next to the mode when it is not Exact.

## Progress

- [x] Design (this note)
- [x] Core CPU methods + C ABI + tests (`liberafx_particle_sort_tests`, `liberafx_interop_draw_rules_tests`; timings
  10k / 100k / 1M: Exact 0.55 / 6.9 / 93 ms, Cells 8 0.10 / 1.2 / 16 ms, Buckets 512 0.04 / 0.47 / 16 ms, Release)
- [x] Package / compiler / editor / node JSON / docs (`--particle-sort`; cpu-particles.md#sort-method, limits-and-costs.md)
- [x] Shader module + C# twin + gpu-core test (`GpuParticleBucketSort`, `VerifyParticleBucketSort`; shader-sdk DXC)
- [x] Unreal, Godot, Unity CPU method + GPU dispatch + fixture cases `viewDepthCells`, `distanceBuckets` (engine runs:
  see the #226 report)
- [x] Visual check per method in the engines: the sort row of the visual-check fixture (visual-checks.md, Particle sort
  methods): Unreal `Libera.Runtime.VisualDecalSoft`, Godot `visual_decal_soft_smoke`, Unity
  `LiberaVisualDecalSoftVerification`
