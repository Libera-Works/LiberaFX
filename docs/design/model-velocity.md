# Velocity of model particles (#573)

Status: written for Unreal, 2027-01-02, not built and not run yet. Unity and Godot: what their code does is below; nothing is built there.

An engine's temporal anti-aliasing (TAA, TSR) and motion blur ask where a surface was in the frame before. Without an answer they take it
for a surface that stands still: a moving opaque or masked model leaves a trail. Until now no model of a particle gave that answer.

## The rule

`LbDrawnPlaces.h` has it in words and as code for the CPU; `LiberaGpuModelSceneWriter.usf` does the same on a table on the GPU.

- **By particle, never by its number in the draw.** Particles die and are sorted, so instance 5 is another particle in the next frame.
  A particle is its slot and a mark of its birth: `SpawnableHost::cpuParticlePlaces` for the CPU, the slot and the Seed for the GPU.
- **Only the frame directly before counts.** After a gap (out of view, a skipped card) a model starts where it is now.
- **A new particle starts where it is now.** So does one whose age went back, as after a restart.
- **An effect that jumps** gives the true place before, as the engine's own meshes do.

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

## Unity

Read, no picture taken: none of our shaders has a `MotionVectors` pass, and no `RenderParams` names a `motionVectorMode`. GPU models go
through `Graphics.DrawMeshInstancedIndirect`, which has no argument for it. CPU models go through `Graphics.RenderMeshInstanced`; its
instance data may have `prevObjectToWorld` (the documentation of Unity 6000.3), and we give plain matrices. So the trail is to be expected
in URP and HDRP with TAA. The same rule would fit: `DrawnPlaces` for the matrices, a table for the shaders of our own, and a pass for them.

## Godot

Read in the engine's source (`mesh_storage.cpp`, 4.7.2 and 4.8), no picture taken:

- **CPU models** (`multimesh_set_buffer`): the engine keeps the buffer of the frame before and compares **by instance number**. That is right
  while no particle dies and nothing is sorted. Otherwise two particles are taken for one, and the velocity is wrong for that frame.
- **Models written on the GPU**: the second half of the buffer is made only by calls that set instances from the CPU. Ours write to the
  buffer directly, so there is no place before: a trail is to be expected with TAA or FSR 2.
- **To look at:** after such a call with TAA on, the drawn half alternates, and a direct write goes to the first half. A card that the CPU wrote
  and that changes to the GPU without a new `multimesh_allocate_data` may then show old instances.

## Left over

- Animated vertices (Vertex Animation, #351) and World Position Offset: the model's own movement is given, the one inside the model is not.
- Opaque and masked sprites.

## Tests

- Core: `liberafx_drawn_places_tests` (the rule); `liberafx_render_graph_tests` (slots and marks stay with their particles).
- Unreal: `Libera.Runtime.Rendering.ModelVelocity` (what the primitive hands over, its mirrored part, rest) and `Libera.Render.ModelVelocity`:
  the engine's own velocity texture. A cube of the engine rises beside the particles at their speed, and every pixel of theirs must have its
  velocity: on every way to draw, with births and deaths, with a moving camera, and none at rest. With the variable at 0 they must not have it.
