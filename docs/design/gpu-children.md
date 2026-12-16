# GPU children of one template run together (#274)

Status: design, measuring (2026-12-17). Related: #264 (the CPU side), #265 (draw batching), #257 (emit without new
effects), #262 (Instance Matrix).

## 1. Problem

A Spawnable template that holds a GPU Particle gets one GPU system per instance. Hits that start many instances
(#257's launcher pattern) therefore cost one set of simulation passes per instance and frame:

| Engine | Per instance and simulation step today |
|---|---|
| Unreal | one render command, one render graph (`FRDGBuilder` + `Execute`), 4 buffer clears, 2 interpreter dispatches, 3 uploads (field rows ×2, World Fields) |
| Godot | one shared compute list, but 2 dispatches each followed by a full barrier (the GPU runs the children one after another), 2 buffer updates |
| Unity | 2 immediate `ComputeShader.Dispatch` calls and their uploads |

Measured (ms per frame, steady state, under the measure lock): see §6.

## 2. Rule: what forms a batch

A **batch** is every live instance of one (effect, template, GPU system node): the same program, capacity, renderer
bindings and textures. These never split a batch, they are per-instance data: delta time, time scale, the instance's
local time, the number of fixed steps this frame, the seed, the Emitter Matrix and its delta, Owner Discontinuity,
quality tier, field mappings (scene depth and other per-instance mappings), World Field data.

Scope: one placed effect (one player, one Spawnable host). On every engine a batch holds the children of one
template inside one player: Unreal opens the batch per Spawnable render state (`IssueGpuFrame`), Godot inside one
`PackageGpuRenderer::advance`, Unity inside one player's frame. Children of the same package played by different
players do not share a pool yet; joining them across players (one pool per package per world) is a later extension,
not an engine difference.

Fixed steps: the k-th step of every instance is dispatched together (round k); an instance with fewer steps this
frame is not in the later rounds' table. Unreal records each round when it ends (one batch scope per round in `IssueGpuFrame`):
#250 render interpolation copies a system's particles just before its last step, and that copy must see the step
before it, so the steps of one system are never deferred past the copy.

## 3. Pool and instance table (contract shared with #265)

Target shape (stage 2):

- **Pool.** One particle buffer (and custom-data, register buffers) per batch of `slots × capacity` particles. Slot s
  owns the contiguous slice `[s × capacity, (s + 1) × capacity)`. Every slice of a (renderer, template, system) pool
  has the same particle record (80 bytes, `LiberaParticle`) and the same custom-attribute stride, so a draw kernel
  reads any slice the same way.
- **Instance rows.** A per-instance row table indexed by slot holds the slice's base, capacity and alive-count
  offset (#265 reads these) next to the simulation rows of §4. A draw kernel maps instance → its slice through it.
- **Alive counts.** One count per slice, readable on the GPU (count / indirect args), so one draw dispatch can cover
  all slices.
- **Unbatched systems** keep their own buffers; their draws keep a `ParticleBase` constant of 0.

Stage 1 (now, Unreal first): the systems keep their own buffers. Each simulation round copies the members' particles
and custom data into a scratch pool of that shape, runs one pass per kernel and copies the slices back. Registers are
scratch within a pass, so the pool's registers are transient and not copied. Condition: no case may get slower than
one dispatch per system (§6); where it does, copy only the alive ranges or go straight to stage 2.

## 4. Shader

`GpuParticle.lsl` (shader SDK v6, all engines) has an Instances mode: `SpawnCount = 0xfffffffe` (Core
`gpu_batch::kLbBatchedSpawnCount`) and `SpawnStart` = the slot count. Thread i's slot is `i / Capacity`, its index in
its own ring `i % Capacity`; the per-step values come from the slot's 8 rows of the new `Instances` buffer:

| Row | Contents |
|---|---|
| 0 | SpawnStart, SpawnCount, SpawnTotal, EmitterSeed (uint bits) |
| 1 | DeltaTime, Time, QualityTier (uint bits), 0 |
| 2 | EmitterPosition |
| 3-6 | Emitter Matrix rows |
| 7 | x: the slot's first FieldMappings row (slot × 27, uint bits) |

Particle and custom-data indices are global (contiguous slices); the register stride is `slots × Capacity`. The
spawn range wraps the ring in one dispatch (`(local − start) mod Capacity`), so a step's Spawn Index and particle ids
run on across the wrap; the one-system path spawns the same way now (one pass instead of two at a wrap). With any
other SpawnCount the shader reads its constants as before; one system binds a stand-in for `Instances`.

The Spawn and Update passes of a round read two tables: the Spawn rows carry each slot's range, the Update rows
range 0 / count 0. One FieldMappings upload holds every slot's 27 rows.

## 5. Systems that still run alone (current limits, to be extended)

Some programs need passes or data of their own per instance that are not table-driven yet. Their instances run as
before, one system per instance. Core decides the reason once per program (`gpu_batch::programFallback`, C ABI
`LiberaGpuProgramInfo.batchFallback` and `libera_gpu_batch_fallback_name`), so every engine reports the same one in
statistics and MCP `libera_statistics`. These are current limits of the batch, not advice to avoid the nodes; the
list is meant to shrink.

| Reason id | What |
|---|---|
| `topology` | GPU topologies (Ribbon renderers, custom topology) |
| `constraints` | the constraint solver |
| `events` | GPU event spawn (#212) and Event Points (#175) |
| `pointSetPublish` | the system publishes a GPU Point Set (#140) |
| `particleFields` | Particle Fields and World Field readback of its particles |
| `instanceFluid` | a texture slot reads a fluid generated in the instance |
| `worldFields` | the packets read World Fields or Point Sets (per-scope data not in the table yet) |

Engine difference (not a Core reason): **Unity batches GPU children from stage 2.** Stage 1 copies each member's
particles into the pool and back; Unity copies only whole buffers (Graphics/CommandBuffer.CopyBuffer take no
offsets) and binds no buffer at an offset, so the copies would be compute dispatches, 4 per member per frame, more
than the 2 they replace. Unity therefore steps each instance on its own until the pool is the particle storage
(stage 2, #265 contract: slices, alive counts, a row table, a ParticleBase constant for the per-system passes).
Statistics and MCP name it per engine (`engines.unity.reason = engineStage1Unsupported`), never silently.

Godot (stage 1, same shape as Unreal): `PackageGpuRenderer::advance` groups the joining systems of one template in
the player (`LiberaFxGodotGpuBatch.cpp`), copies them into a pool with `buffer_copy` before the compute list, records
one Spawn and one Update dispatch per pool and copies back after the list. The Spawn and Update passes read the same
Instances rows (as Godot's single path pushes the same constants to both).
| `disabled` | batching turned off by the host (comparison tests) |
| `single` | only one live instance: nothing to batch (not a limit) |

At run time a member also runs alone on its first frame (its buffers do not exist yet) and when its textures differ
from the batch's (a scene-depth capture of its own).

## 6. Measurements

Unreal 5.9, stage 1, 2026-12-17, `Libera.Runtime.GpuChildren.Timings` under the measure lock: ms per frame in a
steady state (game thread + render thread + waiting for the GPU), the same build with batching off and on.
gpu-children: 4,096 particles a child (2 s life). Sparse: 16,384 slots a child, about 100 alive.

| Children | Unbatched | Batched | Render graphs / uploads per frame |
|---|---|---|---|
| 1 | 0.51 | 0.52 | 1 / 3 → 1 / 3 (one system takes the old path) |
| 4 | 0.79 | 0.60 | 4 / 12 → 1 / 4 |
| 16 | 1.81 | 0.69 | 16 / 48 → 1 / 4 |
| 64 | 5.44 | 1.27 | 64 / 192 → 1 / 4 |
| sparse 1 | 0.50 | 0.51 | |
| sparse 4 | 0.81 | 0.58 | |
| sparse 16 | 1.71 | 0.81 | |
| sparse 64 | 5.30 | 2.48 | GPU wait 2.73 → 1.61: the copies of mostly empty slots |

No case is slower (1 child runs the same path in both, the difference is noise). The large-capacity, low-alive case
gains least, as the copies move every slot: stage 2 (the pool as the storage) removes them.

Godot 4.8 (Forward+), stage 1, 2026-12-17, `gpu_children_smoke` under the measure lock (vsync off, wall-clock ms per
frame in a steady state, the same build with `_test_set_gpu_batching` off and on). Sparse stops at 60 children: 64 x
16,384 slots is over Godot's active GPU capacity (1,000,000 particles).

| Children | Unbatched | Batched | Simulation dispatches / uploads per frame |
|---|---|---|---|
| 1 | 0.56 | 0.63 | 1 / 1 → 1 / 1 (one system takes the old path in both) |
| 4 | 0.61 | 0.62 | 4 / 4 → 1 / 2 |
| 16 | 1.29 | 0.68 | 18 / 16 → 1.3 / 2 |
| 64 | 4.62 | 1.50 | 93 / 64 → 1.9 / 2 |
| sparse 1 | 0.51 | 0.62 | (same path in both) |
| sparse 4 | 0.68 | 0.69 | |
| sparse 16 | 1.85 | 1.28 | |
| sparse 60 | 6.40 | 5.75 | the copies of mostly empty slots |

1 child runs the same code in both columns (a group of one never forms a pool), so its difference is run-to-run
noise. 4 children are even (+0.01 ms): the copies cost about what the 3 saved dispatches did. From 16 up, batching
wins. Unity: per instance until stage 2 (§5).

## 8. Stage 2: the pool is the storage (#278) — design, to be decided

### 8.1 Shape

- Every batchable GPU system (Core `batchFallback` none) of a pool keeps no particle buffer of its own: its particles,
  custom data and alive count live in slot `s` of the pool (§3). The system holds `(pool, slot)`.
- **One addressing rule for every pass, all engines:** each kernel that reads or writes particles gets a
  `ParticleBase` constant (the slot's first particle; custom data at `ParticleBase × customStride`). Unbatched systems
  and fallback systems pass 0. It goes into the shader SDK modules that bind `Particles` (15 today: GpuParticle,
  RenderGraph, Sort, ModelInstances, SpriteInstances, Topology, TopologyCustom, Metaball, ParticleBlend, FieldGather,
  FieldReduce, PointSetParticles, PointSetInstall, Constraint, RecordedReceipt) and the engine materials that read
  the particle buffer. A constant instead of Unreal's SRV offset keeps one shader path for the three engines (no
  engine-only addressing).
- Simulation: unchanged from stage 1 minus the copies (the Instances rows already carry the slot).
- Draw, sort, readback, verification, quality stop, reset, live-asset transfer: per system as today, with its base
  (#265 then draws several slots in one call through the row table).
- Unity joins: no partial copies are needed any more.

### 8.2 The open choice: pool scope (user, 2026-12-17)

| | A: within one effect (today's scope) | B: across effects of one package |
|---|---|---|
| Pool key | (effect, template, system) | (world, package content, template, system) |
| Dispatches per step | one per template per effect | one per template in the world |
| Slot lifetime | instance in that effect | instance in any effect of the package |
| Free slots | the effect's own; freed with the effect | shared free list (all slots of a pool have one size: no fragmentation); grow by doubling with one copy; shrink by moving tail slots into holes after a quiet period |
| Memory budget | as now: per effect and template | slots charged to the effect that owns them; empty pool slots counted on a world line ("shared GPU pools") |
| Statistics | per effect | per pool: slots used / allocated, effects sharing it, bytes; per effect: its slots |
| Threading | inside one effect's render work | the pool is world-owned: effects must hand their steps to one place per frame (Unreal: one scope per world tick; Godot: a world-level registry; Unity: one scope per frame) |
| Risk | none new | one effect's step can no longer run alone; quality tier / time scale per effect stay data; a pool shared by effects on different views must still draw per view |

### 8.3 Measurement plan (before building stage 2)

Question: how much does B save over A when many effects of one package play? On the GPU one dispatch costs more than
one CPU world step did in #264, so the answer may differ.

- **Prototype B on stage 1** (Unreal and Godot; cheap): the pool key drops the effect, and one batch scope covers every
  effect of the world in the frame. The copies are the same in A and B (one per slot), so the difference is the
  dispatch / render-graph / list overhead that B removes. Unity: no stage 1, so it gives the unbatched baseline (its
  per-dispatch cost) and is measured again with stage 2.
- **Fixture:** gpu-children with a small capacity (256 particles a child) so 500 effects × 16 children fit the budget;
  the existing 4,096 fixture for effects 1 and 16.
- **Matrix** (measure lock, ms per frame steady state, plus dispatches, uploads, render graphs / lists per frame):
  effects 1 / 16 / 100 / 500 × children 1 / 4 / 16 × {unbatched, A, B} × {Unreal, Godot}; Unity unbatched.
- **Equality:** B's particles equal A's and unbatched for 16 effects × 4 children (bit for bit, as now).
- **Then** build stage 2 for the chosen scope (and Unity), and measure the same matrix again; no case may be slower
  than stage 1.

## 7. Tests

- Batched against unbatched (`disabled`): the same particles bit for bit for 1 / 4 / 16 instances, including
  instances started on different frames and, with fixed steps, different step counts (three engines).
- The fallback reasons per template in statistics.
- Timings: `Libera.Runtime.GpuChildren.Timings` (Unreal), `gpu_children_smoke` (Godot), Unity verification.
