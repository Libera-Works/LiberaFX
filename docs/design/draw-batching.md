# Draw batching across effects (#265)

Status: design, batch 8 (2026-12-16). Phase 1 = CPU sprites drawn through the GPU sprite path (#151 fix 2b), the
default CPU sprite path in every engine and the one the scaling benchmark measures. Later phases (below) bring the same
rule to every other renderer, so no renderer is a "fast" one (no hidden fast paths).

## 1. Why

With N effects every engine does the CPU sprite chain N times per frame:

| Engine | Per effect, per frame, today |
|---|---|
| Unreal | one `FLiberaNativeInstancedMeshPrimitive` (GPU Scene primitive), one `UpdatePrimitiveInstancesFromCompute` with ~6 RDG passes (clear, particle upload, Render Graph, sort, sprite instances, scene write, bounds download), one translucent draw. |
| Godot | one MultiMesh + RenderingDevice compute chain per player (`updateCpuSpriteOnGpu`, readRender / readMaterial). |
| Unity | one compute chain + one indirect draw per component (`LiberaFxCpuSpriteGpu`). |

At N = 500 that is ~3,000 tiny passes and 500 primitives: the render thread and the GPU pay per effect, not per
particle. Measured in #256 (Unreal, local results only): 500 one-particle effects cost several times the render thread
and GPU of one effect that draws 500 places.

## 2. The rule

**Every CPU sprite draw in a shared effect world joins a batch.** A batch is keyed only by what makes the pixels
of one draw call different:

- the draw's compiled GPU sprite program (package content hash + Render Graph node id: same template, same draw node),
- the material choice and its parameter values (engine material + inputs, procedural material id, soft-particle
  settings, blend),
- the view group (#249/#258: one batch per LOD Fade view group; group 0 = every view),
- the draw-order key (#130: sort order value and sort group); a draw into a render target slot (#112) is in no batch (§5a),
- the effect coordinate basis.

Not in the key (each effect keeps its own value as **segment data**, read per particle inside the batch): the Draw
Matrix / effect-to-host transform, the instance origin, Draw scale, quality tier, budget visibility,
delta time and time scale (time dilation never splits a batch — the simulation already ran per effect; the render
reads no delta), fixed-step count.

An effect that does not run in the shared world (explicit `advance`, custom engine without a world) is a batch of
one: the same code path, not a different one.

### Members and anchors (#262)

A batch **member** is one CPU sprite draw of one Spawnable instance (or of the root) of one effect — the unit that is a
primitive today. Each member keeps everything that is per instance after #262: its anchor (effect-to-world × the
instance matrix's translation; the root keeps the owner), its LOD scope (which view group it joins), its draw-order sort point and its bounds. The batch reads them from the same placement / LOD API the
separate primitive reads (`LiberaSpawnableRenderPlacement`, `LiberaLodViews`); it never computes one anchor for the
batch. So the batch code does not change those files: it only consumes them.

## 3. Segments

The batch owns one particle buffer that is the concatenation of every member's packed particles
(the rows the program reads, `particle-layout.md` §3.6: the members run one program, so all have the same rows), one **segment table** (10 `float4` per member) and a
per-particle member index (`SegmentOf`, written with the pack, so the kernel needs no search):

| `float4` | Member value |
|---|---|
| 0-3 | view rows (render uniforms 13-16), in the member's effect space |
| 4-7 | draw rows (render uniforms 17-20) |
| 8 | xyz: the member's origin minus the batch origin, in effect space; w: Draw scale (uniform 21) |
| 9 | x: quality tier + 1 as float bits (uniform 22) |

`Core/Shared/Shaders/GpuRenderGraph/GpuRenderGraphEval.lsl` holds the Render Graph interpreter as one function
that takes these values; `GpuRenderGraph` passes its constants (single draws, unchanged results) and the new module
`GpuRenderGraphBatch` passes each particle's segment, then moves the particle's position output by the member's origin
offset. Every position is then relative to the batch origin, and the sort and sprite-instance kernels run once for the
batch, unchanged: the coordinate basis is part of the key, so the batch's instance rows are every member's. The view
rows, projection and time stay batch constants where the shader reads them after the Render Graph (sort camera: the
first member's view, the batch's own space).

Precision: the batch origin is the first member's instance origin; offsets are computed in double and stored as float.
A batch holds members within 1 km of its first member's origin (the precision rule of #144); a member farther away
starts another batch of the same key. Distance, not a fixed world grid: a grid would split effects either side of a
cell line (the first version used 1 km cells and split effects either side of the world origin). Precision never
depends on how many effects batch.

## 4. Draw order and sorting (#130, #168)

Apart, each effect is its own translucent primitive: the engine sorts primitives by their sort point, and each draw
sorts its own particles by its sort mode. A batch keeps that as far as one draw call can:

1. **Between batches and other primitives:** the draw-order key (#130: sorted flag, order, Sort Group, Global Order) is
   part of the batch key, so a batch never mixes orders. The batch primitive's sort point is the centre of its
   members' anchors. Cards in a draw stack do not batch yet (see "What batches today"): a batch per card would draw
   every effect's first card before any effect's second card, so overlapping effects' stacks would interleave.
2. **Members inside a batch (Sort Mode None):** blocks in member order, far → near from the camera by each member's
   own anchor (per instance after #262), as the engine would order the separate primitives.
3. **Particles with a Sort Mode:** sorted together, in the batch's space (by distance, depth or age). Where members
   overlap on screen, their particles interleave by depth instead of whole effect after whole effect — the order a
   single effect gives its own particles. A sort box (#226 Cells / Buckets) is one member's, so a batch of several
   sorts exactly.
4. **Split screen:** one batch is one instance list, ordered from the first member's camera; the engine still sorts
   the batch against other primitives per view.
   A draw that depends on the camera (#285) has one member per camera that draws it. On Godot (#303) and Unity (#307) the
   camera is part of the key: one batch per camera, shown to that camera only, so N effects seen by two cameras are two
   batches.

## 5. Bounds, culling and visibility

- **Bounds:** each member resolves its own true box as its separate primitive would (measured position box + the
  sprites' measured reach, then its placement: Auto padding, Fixed box at its own owner). The batch primitive's
  bounds are the union (the scene-wide box while any member's box is unknown).
- **Culling:** the engine culls the batch primitive by the union, then each instance by its own bounds on the GPU
  (Unreal's GPU Scene instance culling), so an effect outside the view costs no pixels.
- **Budget (#233), #236 off cards, owner hidden:** such a member is not drawn, so it leaves the batch (its particles are
  not uploaded); the batch is rebuilt at the end of that frame.
- **#135 skip:** a batched member counts as seen when its batch was drawn **and** its own box was in a view of the last
  rendered frame (the views' frustums are noted at `SetupView`). Only "the batch was drawn" is not enough: a batch is drawn
  when any member is seen, and the first version kept every off-screen effect building (more game-thread time with
  many particles, found by the scaling benchmark).

### 5a. The choice is Core's (#574)

`liberafx/engine/Renderer/LbDrawBatches.h` and, for C, `liberafx/renderer/DrawBatches.h` answer once for every engine which draws are
one batch and in which order. The engine describes its draws in one array a frame and gets batches with a number that stays: its
primitive, mesh and material belong to that number.

| Rule | |
|---|---|
| What has to be equal | `chain`, `material`, `view`, order, group, priority, `variant`, the basis (3x3) and all four values of the projection |
| 1 km | from the origin of the first draw of the batch, in the order of the serials |
| Order | far to near by each draw's anchor, from the camera of the draw with the lowest serial; equally far: by serial |
| A material value that changes in every frame | the batch goes over to a group with a draw of the same `shape`, so nothing is made again |
| A batch that nobody uses | is hidden and waits for 120 calls, while its owner draws |
| Values that are no numbers | the origin: alone. The anchor or the camera: drawn last. The box: none |

**Equal numbers mean equal things.** Two materials with one number would be drawn as one. So a number is interned, or a hash whose
collision the engine accepts:

| | Unreal | Unity | Godot |
|---|---|---|---|
| Objects (mesh, shader, texture, camera, scenario) | address | number of the object | number of the object |
| Name of a Render View | the engine's name hash, 32 bits | interned | 32 bits |
| Values of a material | 64 bits over the values | the engine's CRC, 32 bits | 32 bits for each value, mixed to 64 |
| Chain (Render Graph, sort, sprite values) | 64 bits | 64 bits | 64 bits |

32 bits mix up one pair in 4 x 10^9, and only draws that agree in everything else.

All three engines ask Core since 2026-12-28.

**Who may join** is `draw::mayShareBatch` (`LbDrawDescription.h`; for C `libera_render_description_draw_may_share_batch`). It is
answered once, when the package is read. A CPU sprite or model may join when it

- draws into the framebuffer, not into a render target slot;
- has no quality or LOD entry;
- has a Render Graph with a Position output, because that is what moves each effect to its place;
- has Order 0, and its scope has no ribbon, no GPU particles and no other particle renderer in the same Sort Group. A Light Renderer
  does not count: it draws nothing.

Before, each plugin had conditions of its own. The strictest one is the rule now, with two exceptions: the stack belongs to the scope, and
a Light Renderer is no part of it.

| Difference before | Unreal | Unity | Godot |
|---|---|---|---|
| Order other than 0 | alone | alone | joined, now alone |
| Render Graph without Position | joined, now alone | alone | alone |
| GPU particles or a fluid elsewhere in the effect | joined | joined | alone, now joined |
| A fluid in the same scope | joined | joined | alone, now joined |
| A Light Renderer in the same Sort Group | joined | alone, now joined | alone, now joined |
| Render target slot | alone | alone | not asked, now alone |

A render target slot is alone because that was the strictest, not because it must be: later, slots may batch per slot in all three
engines, with the slot in the key (#394). Until 2026-12-28 Godot batched the draws into one slot. Effects that draw into a slot cost one
draw each there since then; the order of the picture does not ask for it.

The engine adds only what it knows by itself: whether a frame is being collected, whether several cameras share one copy of a LOD Fade
value, and what it cannot draw in a batch (Unity: more than 16 values of a material; Unreal and Unity: a
blended model that is sorted by depth; Godot: models).

**Not decided yet:** Unity and Godot let a draw without a partner draw itself (a batch of one costs them more than a plain draw), Unreal
makes a batch of one. It is decided with the one speed comparison before `main`; then one is the rule and the option goes. To switch it:
the option of `group` (`Options::loneDrawsItself`, for C `LIBERA_DRAW_BATCHES_LONE_DRAWS_ITSELF`), given in `LiberaCpuSpriteBatches.cpp`
(Unreal, off), `LiberaFxCpuSpriteBatches.cs` (Unity, `NativeDrawBatches.LoneDrawsItself`) and `LiberaFxGodotCpuSpriteBatches.cpp` (Godot).

**A draw that begins (#652).** What counts is draws, not effects: an instance of a Spawnable Group is a partner as good as another effect.
Where a lone draw draws itself, a new one asks Core (`joinsAtOnce`, for C `libera_draw_batches_joins_at_once`): it goes into the batch with
its first picture when another draw of its chain is there or has begun in the same frame. So a hundred instances that one Signal starts
are one draw, and the chain of buffers that a draw of its own needs is made once and not a hundred times. Until 2027-01-02 Unity and Godot
collected draws only while two or more *effects* played, and every new draw drew itself first. A card with a quality or LOD entry stays
alone, as an instance too (who may join, above).

## 6. Per engine

| Engine | Batch owner | What changes |
|---|---|---|
| Unreal | `LiberaCpuSpriteBatches` (one registry per `UWorld`, `Private/Render/LiberaCpuSpriteBatches.*`) | While the shared effect world completes its components (`FCollect`), each CPU sprite on the GPU path registers as a member (`FLiberaCpuSpriteBatchMember`, held by the draw's `FBatch`, released with it) instead of writing its own primitive. After the last completion, `Flush` asks Core which members are one (§5a) and builds one frame per batch (`BuildFrame`: segments and the members' frames as `Parts`, no particle copied on the game thread) and one `UpdatePrimitiveInstancesFromCompute`; the graph fills the batch's buffers straight from the parts when it uploads (`QueueBufferUpload` with a fill callback: one copy, as a separate draw's upload). A Procedural Material batch's particle values go the same way: each member's values (prepared on the game's threads, shared, and written again only when nobody reads them any more: `TLiberaKeptData`, #388) are copied by the render thread into the batch's locked values texture, which keeps headroom rows so a changing particle count does not re-create it. A batch whose members did not change is not rewritten. A material value that changes every frame gives a new key every frame: the batch with the old key is then taken over by the members it was made for (`Shape`: the same owner, mesh, master and placement, alone or shared), and only its values change. Effects whose values meet for a moment merge and split: a batch nobody draws with waits hidden (Core's rule, §5a). Making batches again every frame left a material instance and a texture per effect and frame to the garbage collector, tens of GB with 200 effects (#300). The primitive belongs to a member's component (re-made when that member leaves). `libera.Render.BatchDraws 0` turns batching off. |
| Godot | `LiberaSharedEffectWorld` (`Render/LiberaFxGodotCpuSpriteBatches.*`) | While the world completes its players (`Collect`), each CPU sprite on the GPU chain registers as a `Member` (its own MultiMesh draws 0 instances). After the last completion, `flush` asks Core which members are one (§5a; the material is a hash without the per-draw parameters) and builds one MultiMesh + compute chain per batch at the members' centroid: each member's origin offset from the first member's goes into its segment (effect space through the shared basis). A Procedural Material batch reads one values texture (part-major): nothing is packed on the main thread; each member's frame carries its own values array (shared, not copied), the render thread uploads each at its offset into one storage buffer and a small compute pass writes the buffer into the texture (`CpuSpriteGpu::reserveValues`, `recordValues`). The batch's material is a copy of the first member's with the per-draw parameters set by the batch. Compatibility (no RenderingDevice) batches nothing. A key with one member builds no batch: that member draws itself from the next frame (`Member::alone`; a batch of one costs more than the plain draw), and the first draw of a chain in a world draws itself for its first frame, only enrolled (`Member::drew`). A new draw that Core lets join at once (`begins`, §5a) never makes buffers, uniform sets or a material in Godot for itself (#617). If it shares nothing after all, a batch of one draws it for that frame. Keys are worked out by the flush and only while two or more members draw. A world with one player does not collect at all (`Collect(world, false)`): the player draws exactly as with batching off and pays nothing; the flush runs only to drop a batch whose members left. Project setting `libera_fx/render/batch_draws`. |
| Unity | `LiberaFxSharedSimulation` (`Runtime/Renderer/Sprite/LiberaFxCpuSpriteBatches.cs`) | Between `Begin` and `End` of the shared simulation's completions, each CPU sprite on the GPU chain registers as a `Member`. `End` asks Core which members are one (§5a) and draws each batch with one chain (`LiberaFxCpuSpriteGpu.DrawBatch`) and one `LiberaFxRenderSubmission` (indirect draw); each member's origin offset (in the first member's effect space) goes into its segment. A Procedural Material batch writes its members' values into one buffer. As on Godot, a key with one member builds no batch (`Member.alone`, `Member.drew`), and keys are worked out in `Flush` only while two or more members draw; the flush allocates nothing (pooled lists, one comparer). A simulation completing one effect does not collect (`Begin(false)`): the effect draws as with batching off, and `End` flushes only to drop a batch whose members left. A card built once per camera (#285) joins with each camera's copy, and the camera is in the key: effects seen by two cameras are two batches (#307; before, a second camera turned batching off). `LIBERAFX_BATCH_DRAWS=0` turns batching off. |

Engine Material sprites with per-component material instances key on the instance's parent and parameter values, so
two components with the same values batch; different values are different batches — never a silent visual change.

An Engine Material that cannot draw a batch's instances draws itself. Core cannot know this; each engine asks it in one place:

- **Unity** (`LiberaFxSpriteMaterialInstance.ReadsInstances`): the shader must read our rows (`LiberaSprite.hlsl`) and say so with the property
  `_LiberaReadsSpriteInstances`. Unity itself cannot tell: `Material.HasBuffer` is false for every shader, and its own particle shaders are instanced
  by a procedure too, with other rows. With a shader that does not say it, CPU and Direct Draw sprites get their places on the CPU and are drawn as
  Unity's own instances (`SetPlacedInstances`): each is where it belongs, in the material's own look, without the particle's colour and flipbook. The log
  says it once for each shader, with the line to add. The sprites of GPU particles have their places on the GPU only, so it writes a copy of the quad for
  each into one mesh, which any shader draws (`LiberaGpuParticleRuntime.Copies.cs`). The same holds for the models of GPU particles when the shader has no
  procedure for instances (`LiberaGpuModel.hlsl`; no property is needed there). What cannot be copied is not drawn, and the log says why: a Procedural
  Model, a mesh that scripts cannot read, or more than 4 million vertices for all particles of the card. Unity's own particle shaders on a model of GPU
  particles still draw nothing: they have a procedure, which reads other rows.
- **Godot** (`PackageRenderRenderer::batchesCpuSprite`): the material must be a `ShaderMaterial`, because a batch draws with a copy of it.
- **Unreal**: every material can, the instances carry their places.

The shared question is `Tests/Engines/shared_engine_material.py`.

### What batches today (Unreal)

| Draw | Batches |
|---|---|
| CPU sprite on the GPU sprite path, Engine or default material, Framebuffer target | yes |
| … with a Procedural Material whose resources are constant (no connected inputs) | yes, at any ages and time scales. Constant procedural resources are shared by content (Core's static identity; inputs of width 1-3 count as constant since #265), so effects of one template bind the same program and textures. The batch builds one particle values texture for its members; channel 20 indexes the batch's rows. |
| … with a Procedural Material that reads the local time | yes (#300): the time is in each particle's values (the colour texel, which the Render Graph's colour replaces for sprites), and the material's `PixelTime` says -1. `libera.Render.TimePerParticle 0` puts it back into the material, to compare. |
| … with a Procedural Material that has connected inputs, or reads a Procedural Texture that changes with time | not yet (gap): each effect's program or texture really differs. Needs a texture array (one layer per member). |
| … in a draw stack (#130: other cards of its scope in its Sort Group, or a ribbon / GPU draw in the scope) | not yet (gap): one batch per card would draw every effect's first card before any effect's second card, so overlapping effects' stacks would interleave. Needs the batch unit to be the stack (one batch primitive per card, drawn per member in card order) or per-member sort keys across batches. |
| … with a quality / LOD entry or LOD Fade (views hide it per effect, #146/#249) | not yet: own primitive |
| … under a Render Texture target (#112) | not yet: slot draw |
| Model of CPU particles on the GPU path, a mesh with one LOD (2026-12-27, #394) | yes, in Unreal and Unity (#332): the key also holds the mesh and the material of each slot |
| … a mesh with several LODs | not yet: one primitive has one LOD choice for all its instances. Needs the cells of #571. |
| … a Procedural Model | not yet: each effect has its own mesh |
| … translucent and sorted by depth | not yet: the particles of two overlapping effects would need one common order |
| … in Unity, with a Procedural Material that reads the local time | only effects of one age: the time is a value of the draw, not of each particle as for sprites |
| Model of CPU particles in Godot | not yet (open, a new feature): Core answers for them already; the engine needs a batch that draws a mesh |
| CPU sprite on the CPU path, GPU models, GPU sprites, ribbons, decals | phases 2-3 |

The goal is that every row says yes; until then the docs list them, so nobody learns "avoid renderer X".

### Models of CPU particles (Unreal, #394)

Each effect with a cube fountain had its own compute graph (about 0.04 ms on the render thread and 0.06 ms on the
graphics card) and one draw per mesh pass. The drawing itself was cheap. In one batch there is one graph and one draw.
Editor program, 20 cubes per effect, 2026-12-27, three runs each, on and off in turn. The PC was not quiet: the game
thread shows no clear difference; the render thread and the GPU do. Range of the medians in ms:

| Effects | Batching | Game thread | Render thread | GPU | Draws |
|---|---|---|---|---|---|
| 500 | off | 15.1-21.9 | 55-67 | 30.6-30.8 | 528 |
| 500 | on | 10.8-19.5 | 3.7-5.7 | 2.2 | 28 |
| 50 | off | 3.1-4.3 | 8.8-10.8 | 4.9 | 78 |
| 50 | on | 1.9-3.9 | 2.7-4.5 | 2.1 | 28 |

A translucent object between two translucent models of one batch is ordered against the batch's one anchor, as it is
for sprites (section 4). Effects at exactly the same distance may be laid over each other in another order than with separate
draws; the engine defines none for them. Models of particles cast no shadow, in a batch or not.

**In Unity (#332)** a batch holds one Mesh with the copies of all its effects (`LiberaFxCpuModelCopies`, the class that a lone
renderer uses too) and one draw for each material slot. The particles go through the same segment table as the sprites'.
Not measured yet.

### Measured so far (Unreal, local)

The scaling benchmark's fountain (`engine-fountain-sim-*`) uses a Procedural Material with constant inputs; those
are shared by content, so its effects batch. Measured 2026-12-17 under the `measure` lock (N = 100 / 500, 1 and
1,000 live particles per effect): with batching on, frame time, render thread and GPU are lower in every case. At
1 live particle, render thread and GPU stay near the one-effect cost up to N = 500.

What it took at 1,000 live particles (each one applies to every draw, batched or not):

- **No gathered copy.** The batch's particle, custom and segment buffers are filled straight from the members'
  arrays into the graph's mapped upload memory (`QueueBufferUpload` with a fill callback). There is one copy per
  member, the same as a separate draw's upload.
- **One instance-capacity rule.** A compute-written sprite primitive holds needed + 1/8 instances in steps of 64,
  for a draw's own primitive and a batch's alike (`LiberaCpuSpriteBatches::Capacity`). The engine updates every
  allocated instance each frame, so a power of two made a 100,000-instance batch carry 31% empty instances.
- **Bounds reach in pieces.** The sprites' reach past the position box (Auto bounds) is read from the instance
  download in pieces of 8,192 instances on the game's workers, and the largest piece's value is used (the same
  bits as one pass). One big download had cost the render thread about three times the separate draws' total.

The game thread's own time (`stat unit` Game) can read higher with batching while the frame is faster. The render
thread finishes earlier, so the game thread waits less at frame sync, and the CPU sprite preparation then runs
alongside the render thread's parallel work. With `r.OneFrameThreadLag 0` (no overlap) the game thread is faster
with batching too (N = 100 and 500 at 1,000 live).

Batching off → on, ms per frame (mean of 600 frames; game / render thread / GPU / frame; one machine, 30 workers,
`-RenderOffscreen`, no background throttle):

| Effects × live particles | Off | On |
|---|---|---|
| 100 × 1 | 2.98 / 7.31 / 5.99 / 7.31 | 2.42 / 5.69 / 4.82 / 5.69 |
| 500 × 1 | 11.93 / 35.48 / 21.83 / 36.21 | 11.23 / 4.74 / 5.00 / 11.26 |
| 100 × 1,000 | 5.57 / 15.08 / 8.95 / 15.08 | 7.01 / 9.54 / 6.69 / 10.06 |
| 500 × 1,000 | 31.65 / 85.02 / 26.95 / 86.37 | 30.35 / 34.13 / 26.58 / 34.45 |

With `r.OneFrameThreadLag 0` (the game thread waits for the render thread each frame, so they do not overlap):

| Effects × live particles | Off | On |
|---|---|---|
| 100 × 1,000 | 5.97 / 16.55 / 12.13 / 23.35 | 4.86 / 10.63 / 6.62 / 16.44 |
| 500 × 1,000 | 33.29 / 95.16 / 48.05 / 127.36 | 22.04 / 41.90 / 32.58 / 64.19 |

The 100 × 1,000 "off" row varies between runs (frame 10.1–15.1 ms). Comparisons with other engines stay in
`docs/private`.

## 7. Tests

- **Parity (native + each engine):** k effects of one template with different Draw Matrices, origins, scales, quality
  tiers and time scales: the batch's instances (read back) equal each effect drawn alone, bit for
  bit (the #151 `ReadInstances` pattern, per segment).
- **Pixels (each engine):** a scene of mixed alpha and additive members, some culled, one budget-hidden, two view
  groups: the frame equals the frame with batching off (`libera.Render.BatchDraws 0` / project setting / Godot
  setting), within the existing pixel tolerance. The Godot and Unity scenes (`draw_batching_smoke`,
  `LiberaDrawBatchingVerification`) use `engine-fountain-particle-color-1k`, whose Procedural Material colour is a
  per-particle value (Custom 0-2 linked to a material Parameter), so a batch that loses its members' material values
  fails the comparison.
- **Models (Unreal, `Libera.Runtime.ModelBatching`):** eight fountains of turned, stretched cubes, with turned and scaled
  owners, over a floor in the sun, one of them hidden, from four camera places, against the picture with batching off.
  With an Engine Material (one, two, a translucent one) no bit differs. With a textured Procedural Material (opaque and
  alpha, unsorted and sorted) at most 1.5 % of the drawn pixels differ, by one step of 255: a batch keeps its particles
  around one origin, so a position is rounded once more. On a face that is seen almost from its edge the texture jumps with the last bit
  of a corner. There a pixel may be farther away, but no farther than separate draws change when the camera moves by 0.00012 cm: the test
  takes that picture and compares (measured: 66 pixels by the batch, 788 by the camera, and the same 1.49 steps in the worst one). With all effects in one place no bit differs there either.
- **Models (Unity, `LiberaModelBatchingVerification`):** the same eight fountains and materials; at most 0.5 % of the drawn pixels may differ by
  more than one step of 255. It counts the draws too, and the batches of two cameras.
- **Order:** overlapping alpha members at known depths: far drawn first.
- **Timing (quiet machine, #269 measure lock; results local only):** Unreal scaling N = 100 / 500 with 1 and 1,000
  live, render thread + GPU, batching off vs on; the same with time scales mixed 0.25–2×; Godot 1,000
  CpuFountain-100 players. The Godot and Unity timing tests (`draw_batching_timing_smoke`,
  `LiberaDrawBatchingVerification.Timing`) print each round's change (on vs off, %) beside the means, so noise shows
  as rounds that straddle zero.

## 8. Phases

1. CPU sprites on the GPU sprite path (this issue's first part, every engine).
2. GPU particle sprites (the GPU particle runtime's sprite draws: same segment table, members' particle buffers bound
   as a list or copied).
3. CPU / GPU models (instanced meshes: the same key with the mesh; the models of CPU particles are done in Unreal and Unity), ribbons (strip batches), decals.
Until a renderer is batched, the docs list which renderers batch — so nobody learns "avoid renderer X"; the goal is
that all of them do.
