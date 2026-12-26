# GPU particles and GPU topologies as Point Set sources (#140)

Status: implemented (#140, split from #101). Builds on `point-sets-attributes.md` (Particle Points, Topology Points, the GPU block) and `world-layers.md` §14.1 (W6-2 GPU topology, W6-3 GPU readback).

**Particle Points** and **Topology Points** take a GPU particle system, or a topology built by GPU particles, as well as the CPU ones. GPU particles that read the set get the points on the GPU, without a readback. CPU readers get them through an asynchronous readback, a few frames late, and only when something on the CPU reads them.

## 1. Decisions (2026-12-12)

| Question | Decision | Why |
|---|---|---|
| New nodes or the same ones | The same nodes. **Particle Points** names "a particle system" (CPU or GPU) of the scope; **Topology Points** names a topology built by CPU or GPU particles. The compiler sees which one it is. | The Particle Field node (`WorldFieldGather`) already names a CPU or GPU system the same way. |
| What GPU readers see | The source's particles **as they were at the end of the previous frame**, whatever order the engine steps the systems in. | Same as CPU Particle Points ("readers see the previous frame"); the engines take every snapshot before any system of the frame steps, so reading your own particles has no cycle and no order rule. |
| What CPU readers see | An asynchronous readback of the same snapshot: **2–3 frames late** (ring of 3, a busy ring skips a frame and never waits). | Same wording and mechanism as Particle Field and Collect Libera Particles from GPU systems (field-kinds.md §10.6). |
| When the readback runs | Only when something on the CPU reads the set: a CPU particle system's Point Set node, an Emission graph's Point Set Count, World Field tags on the Point Set Output, or Topology Points / a Ribbon renderer built from it. The package flags it per set (§3); otherwise no readback and no CPU cost. | Zero cost when unused, like every GPU readback. |
| How users see the lag | The Particle Points / Topology Points card shows "GPU · readers see the previous frame", and when CPU readers exist "GPU readback for CPU readers · 2–3 frames late · about N KB/frame". | Same text family as the Particle Field note. |
| Point Set Weight, Point Attributes | **Compile errors** on a GPU source. | Both run in Core on the CPU when the set is built; GPU readers would read an unweighted, uncoloured set while CPU readers read the weighted one. |
| Size | At most **65536 points and 65536 segments** a GPU source (`gpu-point-set-points`). A bigger system or topology publishes the first 65536 in slot (buffer) order; the rest is dropped. | Each GPU reader keeps the reserved columns (72 bytes a point + 16 a segment) in its World Field buffer. |
| Order of points | Particles: live particles in **slot order**. Topology: built points in buffer order, segments in buffer order. | Deterministic without sorting; index picks (#101 morph) stay stable while particles live. |

## 2. Core guarantees (the meaning)

Everything below is in Core (`liberafx/engine/PointSets/LbGpuPointSetSource.h`, `Core/Source/PointSets/LbGpuPointSetSource.cpp`) and in the shader modules that mirror it (`GpuPointSetParticles`, `GpuPointSetTopology`, `GpuPointSetInstall`).

### 2.1 The point a particle becomes

One function, `gpu_point_set::particleVertex`, used by the CPU capture (`capturePointSetParticles`) and by the reference publisher; `GpuPointSetParticles.lsl` writes the same formula:

- **Position** = the particle position (simulation space).
- **Normal** = the velocity direction; +Y when the speed is 0.
- **Tangent** = (1, 0, 0, 1).
- **UV0** = (age ÷ life clamped to 0..1, 0 when life ≤ 0; the particle's random value). The random value is `particleRandom(key)`: `h = key * 0x9E3779B1; h ^= h >> 15; (h >> 8) / 2^24`. The key is the CPU particle id folded to 32 bits (`id ^ id >> 32`) or the GPU particle seed.
- **UV1** = (Size.x, Size.y). **Color** = the particle colour.
- A particle with a non-finite position, velocity, colour or size is skipped (the CPU path already did this).

CPU and GPU give the same Point Set for the same particles in the same order. The GPU computes in float, the CPU in double: values agree within float rounding (the tests use 1e-5 relative).

### 2.2 The topology as lines

GPU Topology Points use the topology's built points (`GpuTopology` Points: position + width, colour, (u, normal, first, last)) and segments (start point; `0xffffffff` = dropped by Filter):

- Every built point is a point: Position, Color, **Tangent** = direction to the next point of its strip (the last point: from the previous one), **Normal** = +Y, **UV0** = (position along its strip `(i − first) ÷ (last − first)`, strip number), **UV1** = (width, strip number). The strip number counts strip starts (`i == first`) before the point in buffer order.
- Every kept segment `s` is a primitive `(s, s + 1, s + 1)` weighted by its length, in buffer order.

This is the same rule as CPU Topology Points (`buildPointSetTopologies`) applied to the same strips, so the conversion matches; the topologies themselves differ where the GPU rules already differ from the CPU rules (world-layers.md W6-2: Chain follows slots, …). GPU topology points are in effect world (the system's and the Ribbon renderer's Draw Matrix, as drawn); CPU Topology Points are in simulation space. Without a Draw Matrix the two are the same.

### 2.3 The published region

A GPU source owns a **region** of `regionWords(P, S) = 8 + 18 P + 4 S` words (P point capacity, S segment capacity, both ≤ 65536):

| Words | Content |
|---|---|
| 0 | points written |
| 1 | primitives written |
| 2 | total segment length (float bits; 0 for particles) |
| 3, 4 | P, S |
| 5 | kind (0 particles, 1 topology, 2 broken links) |
| 6, 7 | 0 |
| 8 | Position (3 P), Normal (3 P), Tangent (4 P), UV0 (2 P), UV1 (2 P), Color (4 P) |
| 8 + 18 P | primitive corners (3 S), then the running length table (S floats) |

Kind 2 (#193, the broken links of a GPU Constraint) has 8 P words more, after the 18 P: the Float columns `PointA` and `PointB`, 4 floats a point each as in the GPU block's user columns.

`gpu_point_set::publishParticles` / `publishTopology` are the C++ reference of the shader kernels (same order, same formulas); `gpu_point_set::decode` turns a region back into a `PointSet` (`configure`, lines for topology). Unit tests compare CPU capture, the reference publisher and decode.

### 2.4 The GPU block

`point_set::packGpu` takes a reservation per GPU source (P, S, lines). Its set header points the column, corner and area offsets into a region that is placed **after everything else** in the World Field data; header words 0, 1 and 10 (counts, total length) are 0 until the GPU writes them, and flags bit 4 (value 16) marks the set as GPU-published. World Field pack header word **27** is the first word of these GPU-written regions (0 = none): engines upload only the words before it and size the buffer for all of them, so no zeros cross the bus every frame.

The Point Set shader module does not change: a published set reads like any other once installed.

### 2.5 Readback hand-off

`libera_spawnable_host_gpu_point_set_read_back(host, container, instance, set, &wanted)` says whether a CPU consumer reads the set (package flag). `libera_spawnable_host_set_gpu_point_set(host, container, instance, set, words, count)` hands over a region (count = regionWords); Core validates it (P, S, kind, counts within capacity, finite values) and decodes it into the set CPU readers use. The GPU block keeps its reservation; the CPU copy never reaches the GPU.

## 3. Package

Point Set table source kinds (after kind 8 Baked Points):

- **9 GPU Particle Points:** u32 P, u8 flags (1 = CPU readers: read back; 2 = broken links, then u8 the user column of `PointA` and u8 of `PointB`).
- **10 GPU Topology Points:** u32 P, u32 S, u8 flags.

Then the usual tags, the weighting byte (must be 0) and the Point Attributes length (must be 0).

The GPU program delivery of the source system carries `pointSetPublishes` (at most 8): `{ set, topology, points, primitives }` — the set's index in the scope table, the index of the `topologyDraws` entry it publishes (−1 for particles), P and S. Core's payload parser adds `slots`, `regionWords` and `scratchWords` (`gpu_point_set::scratchWords(slots, segments)` = 2·chunks(slots) + 4·chunks(segments) + 4) and checks P and S against the capacity. A topology that only feeds Topology Points is a `topologyDraws` entry with `publishOnly: true`: the engine builds it and never draws it.

## 4. Engines carry out

Every engine keeps one World Field data copy per GPU system (it writes the consumer's matrix into the header), so the design is a snapshot per source and an install per reader:

1. **Snapshot** (each source, before any system of the scope steps this frame): `GpuPointSetParticles` (or `GpuPointSetTopology` over the built topology) runs Count → Scan → Write into the source's persistent snapshot buffer (`regionWords + scratchWords` words). Count and Write take a chunk of 64 slots per thread; Scan is one thread over the chunks, so the order is deterministic without atomics.
2. **Install** (each GPU system of the scope that has World Field data, after its upload, before it steps): `GpuPointSetInstall` copies the snapshot's region into that system's buffer at the set's region and writes header words 0, 1 and 10. It finds the block (word 26) and the header itself; a reader without the block or the set does nothing.
3. **Readback** (only when `…_gpu_point_set_read_back` says so): an async copy of the snapshot's region, ring of 3; the owner thread hands finished regions to `…_set_gpu_point_set` before the next advance.
4. **Stop** (#549: a GPU system set to Stop, in the first frame in which its quality tier is off): its sets are empty for as long as it is off. The snapshot is cleared and not made again, the CPU readers get an empty region at once, and a read-back that is on its way is dropped. The lines and events of the last step are forgotten too, so the first snapshot after it is on again holds nothing of what was before.

Per engine:

- **Unreal:** `FLiberaGpuPointSetPublish` (`LiberaGpuPointSetPublish.h/.cpp`): snapshots are recorded in one render command issued before the frame's first GPU tick (`IssueGpuFrame`); readers install inside their own graph right after `LiberaGpu.WorldFields` is created (uploaded up to word 27).
- **Godot:** `LiberaFxGodotGpuPointSets.h/.cpp`: snapshots and installs are recorded between the World Field uploads and the simulation compute list (`buffer_update` only up to word 27).
- **Unity:** `LiberaGpuPointSetPublish.cs`: in `LiberaFxRenderScope.Apply`, after every system's `SetWorldFieldData` (which uploads up to word 27), before any system steps.

## 5. Costs

- GPU: per source and frame, 3 small dispatches over `capacity / 64` threads; per reader, one copy of `regionWords` words.
- Memory: per source one snapshot (`(regionWords + scratchWords) × 4` bytes), per reader the reserved region inside its World Field buffer, plus three readback buffers when CPU readers exist.
- Readback: `regionWords × 4` bytes a frame while CPU readers exist; the editor note shows it.

## 6. Tests

- Native `liberafx_gpu_point_set_tests`: CPU capture ≡ reference GPU publish + decode (same particles, same order); the topology conversion ≡ the CPU strip conversion; region layout and limits; `packGpu` reservations and word 27; decode rejects bad regions.
- .NET `--gpu-point-set-sources`: the node accepts GPU systems and GPU topologies, package kinds 9/10 and flags, `pointSetPublishes` and publish-only topology draws, errors (Weight, Point Attributes, another scope, too many), the card note, and a native host: the block reservation, word 27, a hand-over region read by a CPU particle system.
- Engines: `gpu-point-set-source.lfxp` (a GPU system publishes 16 particles, a GPU reader copies point i, a CPU reader copies point i through the readback): Unreal `Libera.Runtime.GpuPointSetSource`, Godot `gpu_point_set_source_smoke.gd`, Unity `LiberaGpuPointSetSourceVerification`.
  - Readback latency (#228): Godot and Unity run real frames, where the asynchronous readback arrives later when the machine is busy (Unity: frame 3–4 alone, 9 seen while other engines built). Their checks therefore wait until Swarm Points has been handed over at least twice and report the first frame, with a 240-frame budget that only catches a readback that never comes. Unreal blocks until the GPU is idle after each test frame, so its 6-frame bound does not depend on load and stays.
  - A source that stops (#549): `particles-stop-sets.lfxp` (points, lines and events, read on the CPU and on the GPU) in Unreal `Libera.Runtime.FluidOffAndOn`, Godot `fluid_off_on_smoke.gd` and Unity `LiberaFluidOffAndOnVerification`.

## 7. Progress

- Core, compiler, shaders: done.
- Engines: Unreal, Godot and Unity done (`docs/ENGINE_PARITY_MATRIX.md`); each engine test compares the GPU snapshot region word for word with Core's reference over the same read-back buffers.
