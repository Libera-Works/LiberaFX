# Many small GPU systems: one wait for all of them, not one each (#336)

Status: built in Unreal and Unity 2026-12-20 (scene and Render Texture slots); Godot stays as it is. §5 has the measured result. The
numbers of §2 are rough and come from the trial before it (a busy PC).

## 1. What one small system costs a frame today

One GPU sprite without a Sort Mode, one camera, its simulation in a shared pool (`gpu-children.md` §8), per system. "Shared" says what
several systems could have in common.

| | Unity | Unreal | Godot | Shared? |
|---|---|---|---|---|
| Passes | 2 dispatches, 1 indirect draw | 4 graph passes (clear, Render Graph, rows, scene write), 1 GPU Scene primitive | 2 compute lists, 1 MultiMesh | passes of one kind can stand side by side |
| Dispatches | Render Graph, instances | clear, Render Graph, instances, scene write | Render Graph, instances, channel texture | one a program, as Update (#278) |
| Waits (barriers) | Render Graph → instances: **1 a system** | clear → Render Graph → rows → scene write; the scene writes wait for each other (same 3 buffers); reused transient memory | 1 barrier inside the second list, 1 between the lists; Godot's own command graph orders lists by what they depend on | **yes: one a stage for all systems** |
| Uploads | 2 constant blocks | up to 5 buffers: the program (about 1-2 KiB), and stand-ins for custom data, timeline, order and drawn slots (always the same zeros) | 2 uniform buffers | program and stand-ins: yes |
| Bindings | 12 buffers, two shader objects of the system's own | 18 views, all new each frame | 2 uniform sets, kept | pool buffers: yes |
| CPU calls | about 25 sets, 2 dispatches, 1 property block | 1 render command, 1 scene update, 6 graph buffers, 4 passes | 2 uploads, 3 dispatches, 2 lists | |
| With a Sort Mode | +1 + log2(n)(log2(n)+1)/2 dispatches, **each waits for the one before** (256 slots: 37) | the same | the same | one wait a sort pass for all systems |
| More cameras | all of it again for each camera | all of it again for each Render View (and per LOD Fade group) | again for each camera of a camera-dependent draw | |

## 2. Where the time goes (rough, 60 systems of 164 slots, 100 alive)

Two figures per step, because an idle GPU lowers its clock: *idle* is the plain frame; in *busy* other GPU work keeps the clock up, and the
figure then shows mostly waits (other work can hide the rest). ms per frame over a frame without these steps, rows ready to draw.

| | idle, today | idle, in stages | busy, today | busy, in stages |
|---|---|---|---|---|
| Unity | +5.0 | not measured cleanly | +2.5 | **+0.05** |
| Unreal | +4.7 | **+1.2** | +2.3 to +2.9 | about 0 (± 1) |
| Godot | +1.2 | - | not measured | - |

- The clock explains about half of the idle figure, not all: 2.5 ms (about 40 µs a system) stay at a high clock.
- Unity: nearly all of that is the alternation Render Graph → instances → next system. Each change waits until the GPU is empty.
- Unreal: the order alone helps little (+4.7 → +4.1), and so do dropping the clear, sharing the uploads or not reusing transient
  memory. **One graph pass per stage** for all systems removes it. Probable reason (not proven): each graph pass brings its own barriers
  between the dispatches; one pass has them once, in front.
- One system with all 9,840 slots costs +0.1 to +0.3 ms: the slots are not the cost, the number of systems is.

## 3. The order

Per camera event (Unity) or GPU Scene update (Unreal), for all GPU sprites and models that draw:

1. every Render Graph, 2. the sorts (Unreal: pass k of every sorted system, for k = 1, 2, …;
Unity: system after system, see below), 3. every instance and material parameter dispatch,
4. the scene writes (Unreal) or draws (Unity), in today's order.

- **Unity:** the first system that a camera calls runs stages 1-3 for every system that draws for that camera. Each system still draws in
  its own callback, so the order of all draws (also against CPU draws) is untouched. A new simulation step or another camera voids it.
  The sorts do not take turns pass by pass: in rough timings that was not faster for 60 systems of 256 slots and slower for 16 of 4,096
  (+0.3 ms); Unity issues every pass as calls of its own.
- **Unreal:** the first scene write of an update runs stages 1-3 for all pending ones, one graph pass a stage; each write then only copies
  its rows. A system that was not in the stages (removed, added late, another scene) builds its own, as today. Pending writes stay weak (#274).
- **Memory (Unreal):** the buffers of one group live together, while today one system reuses the memory of the one before. A group closes
  at 65,536 instances (slots x sprite parts; `kLbStageGroupInstances`), so it never needs more than **one** system of 65,536 slots with the
  same graph needs today: about 41 MiB for the default sprite graph (432 bytes of registers, 60 of outputs and 132 of instances a slot), of
  which 8 MiB stay until the last scene write. The limit of 512 register words a slot and 36 parameter blocks gives about 300 MiB in theory.
  The next group is only built when its first scene write runs, so it can reuse the memory of the group before if the scene runs the writes
  in order. A system above the limit is a group of its own, with exactly today's passes; so is a system that plays alone.
- **Godot:** no change. Its command graph should already put independent lists side by side (not checked); the cost is the smallest.
- **One dispatch per program over several systems** (as #278 does for Update) is possible: pool slots are contiguous, so the batch Render Graph's
  segments fit (segment = index / capacity). It would save CPU calls, hardly any waits. Not now: decide after the stages are
  measured. It only serves systems of one program and needs its own rules for sorting and parameters; the stages serve every graph.

## 4. What it means for

- **Results:** the same dispatches with the same inputs; bit-identical is the test, not a hope.
- **Sort order:** no change. Engines order draws by priority and distance; Unity's draw calls keep their order for equal distances.
  Sorting inside a system keeps its passes; in Unreal they take turns with those of others.
- **Several cameras:** Unity's instance buffers are rewritten for each camera, so all stages end inside that camera's callbacks. A camera
  rendered from inside a callback makes the outer camera's remaining systems build again. In Unreal each Render View has its own primitive; all views share the stages.
- **LOD Fade:** a material constant per view, no change; a further fade group in Unreal is one more write in the same stages.
- **Render Textures:** the GPU systems of one slot share their stages in the slot's own step, per camera: sprites and models in Unity, sprites
  in Unreal (a model there is written to the scene and has its stages with the rest). Two slots are two groups. CPU sprites in a slot keep their
  own passes.
- **Metaballs, decals, topologies:** stay as they are in the first version; each has a chain of its own.

## 5. Result

Quiet PC, 4 runs of both builds in turn, one 512 x 512 view, all slots alive: ms per frame of the whole frame, before → after
(Unreal 5.9, Unity 6000.3, 2026-12-20).

| Systems x slots | Unreal | Unity |
|---|---|---|
| 60 x 256 | 5.94 → **3.09** (-49 %) | 4.69 → **2.05** (-3.1 ± 2.1 ms; before, runs lay between 4.0 and 7.2) |
| 10 x 256 | 2.59 → **2.16** (-17 %) | 1.10 → 1.12 (+0.025 ± 0.014 ms) |
| 60 x 256, sorted | 10.61 → **4.31** (-59 %) | 5.76 → **3.89** (-33 %) |
| 16 x 4,096, sorted | 5.71 → **2.94** (-49 %) | 2.52 → **2.19** (-13 %) |
| 1 x 256 | 1.89 → 1.90 (no difference) | 0.757 → 0.758 (no difference) |
| 1 x 16,384 | 1.96 → 2.00 (no difference) | 0.877 → 0.883 (no difference) |

- "No difference": the 95 % interval contains zero.
- Unity with 10 systems: no gain against the build before. Inside the new build the stages were 0.04 ± 0.03 ms faster than one system after the
  other, so the two comparisons do not agree on so small a figure.
- The simulation alone (no view) costs the same as before in both engines.

## 6. How it is tested

- `Libera.Runtime.GpuStages.Scene` (Unreal) and `LiberaGpuStagesVerification` (Unity): 60 small systems, sorted ones, models and a LOD Fade, half of
  them in one place, in two cameras; some stop and start again. The pictures with the stages and one system after the other are the same, bit for bit.
- `Libera.Runtime.GpuStages.Slot` and the second half of the Unity check: the texture of a slot with eight systems, the same way.
- One system alone, and a camera that sees nothing, use no stages (Unity checks the count).
- Time: `Tools/Benchmarks/measure-gpu-live.py --drawn --modes apart,spawn`, with `--base` against a build without the stages.
