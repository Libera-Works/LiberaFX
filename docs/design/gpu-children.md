# GPU children of one template run together (#274)

Status: built (stage 1 batch 8, stage 2 #278 batch 9; measured on stage 2 2026-12-18, §8.4). Related: #264 (the CPU side), #265 (draw batching), #257 (emit without new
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
  has a particle record of the same rows (its layout word, `LiberaParticle`) and the same custom-attribute stride, so a draw kernel
  reads any slice the same way.
- **Instance rows.** A per-instance row table indexed by slot holds the slice's base, capacity and alive-count
  offset (#265 reads these) next to the simulation rows of §4. A draw kernel maps instance → its slice through it.
- **Alive counts.** One count per slice, readable on the GPU (count / indirect args), so one draw dispatch can cover
  all slices.
- **Unbatched systems** keep their own buffers; their draws keep a `ParticleBase` constant of 0.

Stage 1 (now, Unreal first): the systems keep their own buffers. Each simulation round copies the members' particles
into a scratch pool of that shape, runs one pass per kernel and copies the slices back. Registers are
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
| 7 | x: the slot's first FieldMappings row (slot × 40, uint bits); y: its first thread of a Spawn over the spawn ranges only (#309, `gpu-live-particles.md` §6) |

Particle and custom-data indices are global (contiguous slices); the register stride is `slots × Capacity`. The
spawn range wraps the ring in one dispatch (`(local − start) mod Capacity`), so a step's Spawn Index and particle ids
run on across the wrap; the one-system path spawns the same way now (one pass instead of two at a wrap). With any
other SpawnCount the shader reads its constants as before; one system binds a stand-in for `Instances`.

The Spawn and Update passes of a round read two tables: the Spawn rows carry each slot's range, the Update rows
range 0 / count 0. One FieldMappings upload holds every slot's 40 rows.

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

Every engine batches since stage 2 (§8): the pool is the particle storage, so Unity, which copies only whole
buffers, joins without copies. Statistics and MCP report Core's reason per engine (`engines`), the same on all three.

Godot (stage 1, same shape as Unreal): `PackageGpuRenderer::advance` groups the joining systems of one template in
the player (`LiberaFxGodotGpuBatch.cpp`), copies them into a pool with `buffer_copy` before the compute list, records
one Spawn and one Update dispatch per pool and copies back after the list. The Spawn and Update passes read the same
Instances rows (as Godot's single path pushes the same constants to both).
| `disabled` | batching turned off by the host (comparison tests) |
| `single` | only one live instance: nothing to batch (not a limit) |

At run time, systems that show other textures (a scene-depth capture of their own) are another batch (§8.2).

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
wins. Unity: batches from stage 2 (§8).

## 8. Stage 2: the pool is the storage (#278) — built

Scope (user, 2026-12-17): **B, one pool across effects and packages, keyed by program content**, on all three
engines; a `ParticleBase` constant everywhere, no copies; one free list; memory as each effect's own slots plus a
"shared GPU pools" line in statistics and MCP. Rule: no case may be slower than stage 1.

### 8.1 Shape

- Every batchable GPU system (Core `batchFallback` none) keeps no particle buffer of its own: its particles
  live in slot `s` of the pool of its program (§3). Two programs are the same when their packets are, byte for byte,
  and capacity and register count too. Any effect or package that runs the same program shares the pool.
- **One addressing rule for every pass, all engines:** each kernel and material that reads particles gets a
  `ParticleBase` constant (the slot's first particle; named attributes are in its rows); systems of their
  own pass 0. Shader SDK: GpuParticle 7, RenderGraph 6, Sort 2, Model/Sprite instances 3, Metaball 2, ParticleBlend 2
  (12-byte push constant). Engine materials: Unity `_LiberaParticleBase` (LiberaSpritePass.hlsl,
  LiberaRenderTargetSprite.shader, LiberaGpuParticleCustom.hlsl); Godot's publish shader `particleBase`.
- Readbacks, verification and live-asset copies read the slot's range (Unreal `LiberaGpuOwnParticles`, Godot
  `readOwnParticles`, Unity `GetData(…, base, capacity)` and the copy shader's `SourceFirst`).
- #250 fixed-step blend: the drawn particles are the system's own copy at base 0, named attributes included.
- Simulation: the Instances rows (§4) carry each slot; a row whose `w` (in this round) is 0 leaves its slot alone, so a
  dispatch covers a whole range of slots and only the systems that step this round change.

### 8.2 Scope: one world scope a frame

When the steps, what is made from the particles and the drawing come in a frame of Unreal: [playback-object.md](playback-object.md) §4 a2, the only place for it.

The shared effect world opens one batch scope around its completions (Unreal `LiberaSharedEffectWorld`, Godot
`LiberaFxGodot::_process` / `advance_now`, Unity `LiberaFxSharedSimulation` and the preview world). Inside it every
pooled system queues its step; the scope's end steps each chunk of a pool once per kernel. Out of a scope a step dispatches alone at its slot's base.

**Who steps together** is Core's answer (`gpu_batch::StepOrder`, `LbGpuStepOrder.h`, #574). The engine reports in order what its systems do: steps, and what else touches their particles between steps (the #250 copy before
a step and the mix after it). Core answers with runs, each one entry or one batch:

- Only what can be put off is reported. A system whose step is needed at once, as with topologies or constraints, is stepped by the engine whenever it likes.
- A step can join when its program has no fallback (§5) and the system has a slot. Nothing else is asked.
- What one system does stays in its order. Systems do not wait for each other: the first steps of all systems are a round, each after what its system reported before it, then the second ones. So systems with fixed steps share them, also with systems that only step.
- In a round, the steps in one chunk with the same textures are one batch, in the order of their slots. A batch has two systems or more; one alone takes the plain dispatch, which needs fewer uploads.
- An engine that has to touch particles at once, or that gives a slot back, asks `waits` and runs first what was reported.

All three engines use it. Unity gives Core what waits and gets one list for all of it (`LiberaGpuWorkPooled`, foundation 2, F4); Godot and Unreal ask for the order and make a list for each run. A new system takes its slot before its first step, so it shares that one too. In Unity a system with GPU decals is not reported and steps at once. In Godot a player
outside the world scope runs what it put off at the end of its own advance.

### 8.3 Pool storage

Core decides (`LbGpuPool.h`, C ABI `liberafx/GpuPool.h`, #574): the pool of a program, its chunks, the slot, growth, hold time and release. The engines make, clear and free the buffers of a chunk, in an array by
Core's chunk number. All three use it.

- **Chunks never move and never grow**, so nothing is copied and bindings stay valid. A full pool gets a chunk as large as all before it. Until #574 Unreal had one buffer that doubled with a copy and was halved.
- **First chunk:** as many slots as fit into 1 MiB, at most 32 and at least one. Every chunk takes dispatches of its own. If each pool began at one slot, 16 systems would lie in 5 chunks; small systems therefore begin
  at 32 slots, which costs little. A system over 512 KiB begins at one slot, so a single large one pays for no empty place.
- **Bound of a chunk:** one dispatch (65,535 × 64 threads), and 256 MiB each of particles and of the scratch registers. So a chunk is always one batch. A system over the threads of a dispatch has its own buffers.
- **Slot:** the lowest free one of the first chunk that has one.
- **Release:** a chunk that has been empty for 2 s goes, and a pool with its last chunk. One system that lives on keeps its whole chunk.
- **Same program:** capacity, registers and the bytes of both kernels. Unity adds the table of the project's interpreter and the compute shader.
- One set of pools for the process: on the render thread in Unreal and Godot, on the main thread in Unity.

The 2 s hold keeps a pool alive for a game that spawns and destroys the same effect every few frames (hits,
footsteps): no allocation after the first frames. Unity's retired systems give their slot back a couple of frames
later (their draws are still queued), so Unity settles on a few slots more.

Statistics: `Shared GPU pools: <system> (<template>) <bytes> a running system` per batched system (the bytes one slot
takes); MCP `gpuBatch[].storage` (`sharedGpuPool` or `own`) and `slotBytes`. The engines' tests read the live totals
(pools, chunks, slots allocated / used, bytes, chunk allocations).

### 8.4 Measurements

The matrix: effects 1 / 16 / 100 / 500 × children 1 / 4 / 16 on gpu-children-small (256 particles a child), the 4,096
fixture and sparse, stage 1 (batch/8) against stage 2, 3 alternating repetitions under the measure lock.

Stage 2, before #574 (Unreal still with one buffer a pool), one effect, 1 / 4 / 16 / 64 children (2026-12-18, batch 10, measure lock; ms per frame in a steady state after
the 2 s particle life; unbatched → batched). Unreal 5.9 `Libera.Runtime.GpuChildren.Timings` (game + render thread + GPU
wait, no drawing); Godot 4.8 Forward+ `gpu_children_smoke` (wall clock with drawing, vsync off); Unity 6.3
`LiberaGpuPoolVerification` with `LIBERAFX_POOL_SCOPE_TIMINGS=1 LIBERAFX_POOL_SCOPE_EFFECTS=1
LIBERAFX_POOL_SCOPE_CHILDREN=1,4,16,64` (advance in one pool scope, then a wait on a 1-value fence buffer).

| Children | Unreal (graphs / passes / uploads) | Godot (simulation dispatches) | Unity (simulation dispatches) |
|---|---|---|---|
| 1 | 0.53 → 0.55 (1 / 6 / 3 in both) | 0.65 → 0.49 (1.1 in both) | 0.40 → 0.35 (2 in both) |
| 4 | 0.83 → 0.57 (4 / 24 / 12 → 1 / 6 / 4) | 0.68 → 0.59 (4.3 → 1.1) | 0.49 → 0.40 (8 → 2) |
| 16 | 1.96 → 0.62 (16 / 96 / 48 → 1 / 6 / 4) | 1.35 → 0.70 (18 → 1.2) | 0.81 → 0.53 (32 → 2) |
| 64 | 6.05 → 0.93 (64 / 384 / 192 → 1 / 6 / 4) | 4.93 → 1.31 (95 → 4.1) | 1.99 → 1.34 (128 → 6) |
| sparse 16 | 2.08 → 0.69 | 1.91 → 1.24 | 0.82 → 0.75 |
| sparse 64 (Godot 60) | 6.36 → 1.07 | 6.70 → 4.53 | 2.20 → 1.58 |

No case is slower (1 child takes the same path in both columns; its difference is noise). Unreal runs one pass per
kernel for every count; Godot and Unity one per pool chunk (chunks double, so 64 children take 2 or 3). What remains at
64 children is the CPU work per child (Unreal game thread 0.31 ms, Unity advancing 0.46 ms: each child's Effect Graph
and pump, #276) and, on Godot, drawing: a GPU system draws its whole capacity as MultiMesh instances, so the sparse
children (16,384 slots, about 100 alive) cost in the draw, not in the simulation. §9 draws only the live ones. The Unity timing used to wait for the
GPU by reading a system's particles back, which copied its slot range out of the pool chunk every frame and made the
sparse pooled cases look slower than unbatched (1 child 2.61 against 1.36 ms); it now waits on a buffer of its own.

### 8.5 Births of a step

`gpu_spawn::SpawnClock` (`LbGpuSpawnClock.h`, #574) is the one rule for how many particles a GPU system gets in a step, and in which slots. All three engines use it (C ABI `libera_gpu_spawn_clock_*`).

- **Rate:** rate x seconds. The fraction stays for the next step, whether the rate is fixed or changes. CPU particles do the same.
- **Over the capacity:** a step has at most as many births as the system has slots, those of the rate before those of a burst. The rest is lost, the fraction is not. Until #574 a fixed rate in Unreal and Godot lost the fraction too.
- **In a pause:** a step runs when time has moved, and the first one of a system always, also at time 0. Several bursts of one pause add up and are born together when time moves, up to the capacity. CPU
  particles do the same; until #574 the GPU ones were born at once. Event Points and their snapshot wait too: a snapshot is only taken by a system that steps in the frame. Drawing goes on.
- **Stopped by its quality tier:** slots, fraction, burst and the count that the Constraints read begin anew. The frame number and the births so far go on, so new particles get other random values than those before.

## 9. Godot: only the live instances are drawn (#295) — built

A Godot GPU sprite or model draw is a MultiMesh of one instance per particle slot (× a composition's parts); dead slots
were all-zero rows. They put no pixels on the screen, but the instance kernels wrote every row, the sprite channel copy
every texel and the GPU ran every vertex.

### 9.1 The draw

1. The MultiMesh is allocated with Godot's indirect commands (`RenderingServer.multimesh_allocate_data(…,
   use_indirect = true)`, Godot 4.4 and later; the minimum is 4.8). `LiberaFxGodotGpuLive.*`.
2. Each present, after the Render Graph and the sort, the Shader SDK module `gpu-live-instances` (Godot only; the passes are
   Core's, `gpu_work::addLiveInstances`) reads
   which particles are alive this frame:
   - **Mark**: one bit per slot, 32 slots a word. **Blocks**: the live count of every 128 words (only over 4,096 slots).
   - **Finish**: the live count, the instance count (× parts) and the group counts of the next two dispatches.
   - **Compact**: the draw order, live slots first in ascending order, dead slots from the end of the table.
3. The instance kernels are unchanged: they read that order as a Sort Mode's table (`SpriteInfo.w` / `MoreSlots.z`), so
   materials that read the particle by slot use `libera_slots` as for a sorted draw. They and the channel copy are
   dispatched indirectly over the live rows, and over the last build's rows when those were more, so **every row past
   the live ones is zero**.
4. `RenderingDevice.buffer_copy` puts the instance count into word 1 of each surface's command in the MultiMesh's own
   command buffer (`multimesh_get_command_buffer_rd_rid`).

Everything happens on the GPU in the frame that draws it: no readback, no late count, so a new particle is never missing.
The live slots keep their ascending order, so blending gives the same pixels. With a Sort Mode the sorted table already
has the live slots first; only the counts are made. `visible_instance_count` still reports the slots.

The copy of every particle and Render Graph output into textures (`publishParticleTexture`) ran for every draw, over
every slot. Only a Procedural sprite material reads it, so it now runs for those (and for an Engine Material whose
shader declares `particle_state`); the copy at setup stays.

Each group of cameras (#249 / #285) has its own MultiMesh and so its own command buffer. All groups draw the same
particles, so the order and the counts are made once and copied into each group's commands.

### 9.2 What still draws one instance per slot

- **A mesh with LODs.** Godot picks a LOD's index buffer per draw, but the indirect command holds the full mesh's index
  count (`mesh_storage.cpp` / `render_forward_*.cpp` of 4.8), so the draw would read past the LOD's indices. Checked
  when the draw is attached. Models imported with Godot's default settings have LODs. The draw is counted
  (`lod_models_drawing_capacity` of `get_statistics()`, overlay) and warned about once per mesh from a million vertices
  per draw, slots × mesh vertices (`kLbLodWarningVertices`, #386).
- **Fewer than 1,024 instances** (`kLbLiveMinimumInstances`): 64 children of 256 slots took 0.78 ms with the counting
  passes against 0.76 without.
- **Sprites under a Render Texture target:** the slot pass reads the instance rows itself, with a CPU count.

Godot makes the commands when the mesh is set, not when the mesh changes in place (a `PrimitiveMesh` property, a
reimport), so a drawn mesh's `changed` signal makes them anew.

### 9.3 Not chosen

- **A live count read back asynchronously**, plus everything spawned since, as an upper bound of `visible_instance_count`:
  it needs the same compaction, is 2-3 frames late, and spawns decided on the GPU (Event Points, #212) have no CPU bound.
- **The highest live slot** as the count, without compaction: the spawn ring wraps, so after one lap live slots sit at
  both ends and the bound is the capacity again.
- **Drawing the ring's live arc** (one or two ranges): particles die in any order (random lifetimes, kills), and the draw
  order would change at the wrap.
- **An append buffer / atomic counter in the instance kernel:** the order would differ from frame to frame, so
  overlapping transparent particles would flicker.
- **An own draw call** (a `CompositorEffect` or `draw_list_draw_indirect`): it would lose Godot's materials, lights,
  shadows and transparency order.

### 9.4 Measurements

Godot 4.8 Forward+, `--fixed-fps 60` without vsync, ms per frame with drawing in a steady state, measure lock,
2026-12-19, against the code just before (with #285). Each run is the median of 3 × 200 frames; the builds take turns, 3
runs each, 24 for the rows marked *. "Copy skipped" = without the unread `particle_state` copy only.

| Children (alive / slots each) | Before | Copy skipped | Live draw |
|---|---|---|---|
| sparse 60 (100 / 16,384) | 4.38 | 2.79 | **1.88** |
| sparse 16 | 1.28 | 1.03 | 0.80 |
| 64 (200 / 4,096) | 1.45 | 1.19 | 0.97 |
| 16 | 0.62 | 0.60 | 0.56 |
| 1 * | 0.463 | 0.467 | 0.458 |
| small 64 (about 150 / 256; not live) * | 0.786 | 0.788 | 0.789 |
| dense 64 (4,000 / 4,096) | 2.63 | 2.38 | 2.37 |
| dense 16 | 0.94 | 0.90 | 0.86 |
| dense 1 * | 0.482 | 0.470 | 0.468 |

The mean difference of the paired runs (± 2 standard errors): one child −0.018 ± 0.024, small 64 0.000 ± 0.005, dense 1
−0.019 ± 0.010, so no case is slower.

Where the 4.4 ms of sparse 60 went: the vertices of
the dead instances were only 0.15 ms (the viewport's GPU time 0.37 → 0.05 ms); the unread copy of 983,040 slots 1.6 ms;
the instance rows and sprite channels of dead slots most of the remaining 0.9 ms. What is left is the simulation and the
Render Graph, which still run over every slot (#309, plan: `gpu-live-particles.md`).

## 10. Unreal: GPU-written instances have no CPU copy (#335) — built

Unreal draws GPU sprites and models, and CPU sprites and models on the GPU path, as one instanced scene primitive whose GPU
Scene instances a compute shader writes (`FLiberaNativeInstancedMeshPrimitive::CreateForCompute`). The primitive used to hold
the same instances on the CPU too, as empty placeholders. Every GPU write marks the primitive's instance data as changed, so the
engine uploaded all placeholders again, every frame, and the write then replaced them.

Now the primitive is created with GPU-only instance data (`FInstanceSceneDataBuffers(true)`, `NumInstancesGPUOnly`), as the
engine's own procedural instances are. The rules that follow from it:

- **Nothing shows before the first write.** The engine marks the GPU Scene instances of a new primitive as hidden
  (`FGPUScene::AddClearInstancesPass`), also in slots another primitive just left. Nothing is uploaded at creation.
- **A write that has nothing to draw must hide the instances** (`AddLiberaGpuInstanceSceneHide`): the effect stopped, or its
  particles are gone. The upload did that by accident; without it the last picture would stay.
- **A frame without a write keeps the instances** (a paused effect, a draw no view sees, #135).
- **Out of what reads transforms on the CPU.** The distance field scene and Lumen's surface cache assert on GPU-only instances.
  These primitives do not enter them. They never contributed there: the placeholders had scale 0. Hardware ray tracing reads
  GPU Scene and is as before.
- Bounds come from LIBERA FX (the scene-wide box, the measured box, a Fixed box), never from the instances. There is no LOD
  choice per instance.

5.8 and 5.9 have the same interface; there is no version check.

Godot and Unity never had the upload: their instance buffers are filled once, when they are made.

## 7. Tests

- Batched against unbatched (`disabled`): the same particles bit for bit for 1 / 4 / 16 instances, including
  instances started on different frames and, with fixed steps, different step counts (three engines).
- The fallback reasons per template in statistics.
- Timings: `Libera.Runtime.GpuChildren.Timings` (Unreal), `gpu_children_smoke` (Godot), Unity verification.
- #278 pools: `Libera.Runtime.GpuPoolScope.Equal` / `ReleaseOnDestroy` / `HoldEmptyPool` (Unreal), `gpu_pool_scope_smoke`
  (Godot), `LiberaGpuPoolVerification` (Unity): 16 effects × 4 children hold the same bytes pooled and unbatched with
  fewer dispatches and shared pools; one effect made and destroyed every frame for 2 s allocates nothing once settled,
  and the emptied pool is freed after the hold.
- #335: `Libera.Runtime.GpuOnlyInstances` (Unreal, pixels): nothing before the first write, also in reused GPU Scene slots; the
  instances after it; nothing once the particles are gone; seen by a Lumen view with distance fields. `Libera.Runtime.Rendering.NativePrimitiveContracts`: no CPU copy, and
  outside the distance field scene and Lumen's surface cache.
- #295: `gpu_live_instances_smoke` (Godot): the same pixels as one instance per slot, the indirect count equal to the
  live particles of the same frame and every row past it zero, a mesh changed in place, a mesh with LODs.
  Two cameras on opposite sides of a View Depth sorted draw (`gpu-children-sorted.lfxp`, #285): each camera's copy draws
  the same live count, far to near for that camera.
