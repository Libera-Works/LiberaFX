# Velocity of model particles (#573)

Status: written for Unreal, 2027-01-02, not built and not run yet. Unity and Godot: what they offer and the plan are below; nothing is
written there.

An engine's temporal anti-aliasing (TAA, TSR) and motion blur ask where a surface was in the frame before. Without an answer they take it
for a surface that stands still: a moving opaque or masked model leaves a trail. Until now no model of a particle gave that answer.

## The rule

`LbDrawnPlaces.h` has it in words and as code for the CPU; `LiberaGpuModelSceneWriter.usf` does the same on a table on the GPU.

- **By particle, never by its number in the draw.** Particles die and are sorted, so instance 5 is another particle in the next frame.
  A particle is its slot and a mark of its birth: `SpawnableHost::cpuParticlePlaces` for the CPU, the slot and the Seed for the GPU.
- **Only the frame directly before counts.** After a gap (out of view, a skipped card) a model starts where it is now.
- **A new particle starts where it is now.** So does one whose age went back, as after a restart.
- **An effect that jumps** gives the true place before, as the engine's own meshes do.
- **When the game says it openly** there is no velocity in that frame: the engine's own way to reset the velocity of an object that it
  teleports, or a restart of the effect. Planned for the three engines; today only the restart, by the age, is in the rule.

## Who pays

Only models, and only when one of their materials is opaque or masked. Translucent materials write no velocity, and sprites are not in
this step: most are translucent, and a sprite that turns to the camera has no place before that is worth much. Who pays gets 32 or 48 bytes
more for each instance in the engine's scene and, when the GPU writes the instances, a table of 64 bytes for each slot (two while it is
written). `Libera.Models.Velocity 0` turns it off for draws made afterwards; it is for measurements.

## Unreal

Read in 5.8 and 5.9, which are the same here:

- An instance has a place before only with the flag `bHasPerInstanceDynamicData`. Then the engine wants exactly as many of them as there are
  instances, or it stops (`GPUScene.cpp`). Without the flag only the movement of the whole primitive is seen, and ours stands still.
- The place before is relative to the primitive's frame of *now*. So the whole place of the world is turned into that frame again each time.
- The velocity pass draws a primitive when its proxy says `bAlwaysHasVelocity`. The engine sets that from the flag only when the CPU
  updates instances, so our proxy sets it in its constructor for the ones that the GPU writes.

| The instances are written by | The places before come from |
| --- | --- |
| the CPU (`Libera.CpuModels.Gpu 0`, or a graph without a GPU form) | `DrawnPlaces` of the draw, `FLiberaNativeInstancedMeshPrimitive::Before` |
| the GPU, CPU particles | the table of the primitive; the CPU sends slot and mark of each particle |
| the GPU, GPU particles | the table of the primitive, by the particle's own slot and Seed |
| a batch of several effects | one table, each effect's slots after the other; each effect remembers where its slots were |

- **Mirrored models** (#625) have a second primitive. Each has a whole table, so a model that begins to mirror keeps its place before.
- **Rest.** Instances that are not written again would keep the velocity of their last movement for ever: a paused game would show a trail on
  a still picture. `OnWorldPreSendAllEndOfFrameUpdates`, which also comes while the game is paused, lets them rest: the place before becomes
  the place of now. When the GPU writes them, that waits until the last write has run, so it comes up to two frames late.
- A primitive that is made again (it grew, its material changed) has no table: no velocity for one frame.

## What Unity and Godot offer

Read in the code of URP 6000.3 and in Godot 4.7.2 and 4.8. No picture taken.

| | Where the place before comes from | Costs when TAA and motion blur are off |
| --- | --- | --- |
| Unity, URP | a pass `MotionVectors` of the material's shader. URP runs it only when something asks for motion vectors, and only for opaque queues | nothing, if the table of places is written only for a camera that asks (`DepthTextureMode.MotionVectors`) |
| Unity, Built-in | the same flag of the camera and the same mode of a draw; its pass is inside the engine, not read | as URP; to be measured |
| Godot, Forward+ | a MultiMesh that the CPU fills: the engine keeps the buffer of the frame before and compares **by instance number**. One that the GPU fills: no place before | nothing, the second buffer is made only when a viewport asks |
| Godot, Mobile and Compatibility | not read yet | |

## Unity: the plan

None of our shaders has the pass today, and no draw names a `motionVectorMode`, so a trail is to be expected with TAA.

- **CPU models that C# draws:** `RenderMesh` takes the matrix before, and the instance data of `RenderMeshInstanced` may have
  `prevObjectToWorld`. Both work with any material that has the pass. `DrawnPlaces` gives the matrix, with the mode `Object`.
- **GPU models:** `Graphics.DrawMeshInstancedIndirect` cannot name the mode. `Graphics.RenderMeshIndirect` can; whether our shaders'
  procedural set-up works with it is to be tried first. Then our own shaders get the pass and read the table. A shader of the user's own with
  `LiberaGpuModel.hlsl` needs the pass too, so the include must offer the place before.
- **CPU models expanded on the GPU** are one mesh that stands still, drawn with any material. Only the engine can hand that material a
  position before for each vertex, and it does so for skinned meshes. So such a material cannot have a right velocity on this way.

## Godot: never wrong

What Godot cannot do without a change of the engine: take a place before for each particle. The older half of the buffer is the engine's own,
and a material cannot write a position before. So the goal is smaller: no velocity rather than a false one. Three are false today:

- **After a death, a birth or sorting** of CPU models: two particles are taken for one. Plan: where there is a RenderingDevice, the CPU's
  instances are written directly into the buffer (`multimesh_get_buffer_rd_rid`), as the GPU's are, so the engine never compares. Price: a
  set that never changes loses a velocity that was right.
- **The card's own movement.** The engine keeps the transform of the rendering instance of the frame before. Ours moves with its anchor,
  while the models stand still in the world. Plan: `RenderingServer.instance_teleport`, which makes both equal, at each such move.
- **A card that changes from the CPU to the GPU.** With TAA on, the drawn half of the buffer alternates, and our GPU write goes to the first
  half. `multimesh_allocate_data` with the same size returns at once and does not reset that. So old instances may be drawn. Direct writes
  alone remove this too, because the second half is then never made.

## What the engines share

- **The rule on the GPU** (same mark, not younger, drawn in the frame directly before) is written by hand in `LiberaGpuModelSceneWriter.usf`.
  Unity needs the same, so it becomes a function in `Core/Shared/Shaders/GpuShared`, generated for each engine.
- **The bookkeeping** (does the table follow the frame before; where an effect's slots begin in a batch) is the same too and goes to Core,
  beside `LbDrawnPlaces.h`.
- **Each engine's own:** how the place is handed over, and Unreal's rest pass, which only its kept instances need.

## Left over

- Animated vertices (Vertex Animation, #351) and World Position Offset: the model's own movement is given, the one inside the model is not.
- Opaque and masked sprites.

## Tests

- Core: `liberafx_drawn_places_tests` (the rule); `liberafx_render_graph_tests` (slots and marks stay with their particles).
- Unreal: `Libera.Runtime.Rendering.ModelVelocity` (what the primitive hands over, its mirrored part, rest) and `Libera.Render.ModelVelocity`:
  the engine's own velocity texture. A cube of the engine rises beside the particles at their speed, and every pixel of theirs must have its
  velocity: on every way to draw, with births and deaths, with a moving camera, and none at rest. With the variable at 0 they must not have it.
