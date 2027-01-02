# Velocity of model particles (#573)

Status: written for Unreal, Unity and Godot, 2027-01-02. Not built and not run yet.

An engine's temporal anti-aliasing (TAA, TSR) and motion blur ask where a surface was in the frame before. Without an answer they take it
for a surface that stands still: a moving opaque or masked model leaves a trail. Until now no model of a particle gave that answer.

## The rule, for the three engines in Core

`LbDrawnPlaces.h` has it in words and as code for the CPU; `GpuModelPlaces.lsl` is the same rule on tables on the GPU.

- **By particle, never by its number in the draw.** Particles die and are sorted, so instance 5 is another particle in the next frame.
  A particle is its slot and a mark of its birth: `SpawnableHost::cpuParticlePlaces` for the CPU, the slot and the Seed for the GPU.
- **Only the frame directly before counts.** After a gap (out of view, a skipped card) a model starts where it is now.
- **A new particle starts where it is now.** So does one whose age went back, as after a restart.
- **An effect that jumps** gives the true place before, as the engine's own meshes do.
- **When the game says it openly, there is no velocity in that frame.** `FrameInputs::putElsewhere` is true in the frame of a reported
  discontinuity and of a movement longer than the teleport distance, also when a camera cut or a new parent comes in the same frame. A cut
  or a new parent alone does not count.

## The shared step on the GPU

`LbGpuWorkModelPlaces.cpp` schedules one compute step after the instances of a draw are written. It reads a pair of equal tables with an
entry of 64 bytes for each slot: three rows of the place, and the mark, the age and the number of the frame. It finds the entry of each
particle in the table of the frame before, writes the place before (12 numbers) for its instance, and the place of now in the other table.
An entry carries the number of its frame, so no table is ever cleared. The step exists for Unreal and Unity; Godot has no use for it.

## Who pays

Only models, and only when one of their materials is opaque or masked. Translucent materials write no velocity, and sprites are not in
this step: most are translucent, and a sprite that turns to the camera has no place before that is worth much.

The step, its tables and its places exist only while a picture asks. They go when nobody has asked for a few frames, and growing them costs
one frame of velocity. Nobody asks without TAA, TSR and motion blur, so then there is no work and no memory.

| | Asks |
| --- | --- |
| Unreal | a view that looked at one of our models within 3 frames and has temporal anti-aliasing, motion blur, Lumen or screen-space global illumination, or a view mode that shows the velocity. Other readers of the velocity (temporal filters of screen-space reflections, for one) do not count alone |
| Unity | a camera whose `depthTextureMode` has `MotionVectors` |

`Libera.Models.Velocity 0` and `LiberaModelVelocity.Enabled` turn it off; they are for measurements.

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
| the GPU, CPU particles | the shared step; the CPU sends slot and mark of each particle |
| the GPU, GPU particles | the shared step, by the particle's own slot and Seed |
| a batch of several effects | the shared step with one pair of tables, each effect's slots after the other |

- **Mirrored models** (#625) have a second primitive. Both read the same places.
- **Rest.** Instances that are not written again would keep the velocity of their last movement for ever: a paused game would show a trail on
  a still picture. `OnWorldPreSendAllEndOfFrameUpdates`, which also comes while the game is paused, lets them rest: the place before becomes
  the place of now. When the GPU writes them, that waits until the last write has run, so it comes up to two frames late.
- A primitive that is made again (it grew, its material changed) has no velocity for one frame.

## Unity

Neither pipeline can be given a place before for a procedural draw, and a material of the user's has no pass that could read one. So the
model is drawn once more, into the motion vectors only, with one small shader of our own (`LiberaModelVelocity.shader`): the original mesh
with the places of now and before. It works with any material.

- It draws where the model is the front of the picture: the pixel shader compares its depth with the camera's. So a masked hole gets
  nothing, and neither does a vertex that the user's shader moved away; such a pixel has the movement of the camera alone.
- `LiberaModelVelocity` holds the tables: one for each camera for GPU particles, whose order is the camera's, and one for the card for CPU
  particles. They go 30 frames after the last use.
- URP sets the flag of the camera and never takes it away. So the work goes on for a camera whose anti-aliasing was switched off, until it is
  made again. The first frame after the flag appears has no velocity of ours.
- Vertex Animation: the movement of the model is there, the one inside it is not. That way has no test yet.
- A draw into a Render Texture slot has none, and the statistics do not count the extra draws.

## Godot: never wrong

Read in 4.7.2 and 4.8. TAA is there in Forward+ alone. What Godot cannot do without a change of the engine: take a place before for each
particle. It compares the instances of a MultiMesh by number, and a material cannot write a position before. So the goal is smaller: no
velocity rather than a false one. Four things were wrong:

- **After a death, a birth or sorting** of models that the CPU writes, two particles were taken for one. Their rows now go directly into
  the buffer of the MultiMesh (`render_detail::setInstances`), as the GPU's do, so Godot never compares. The price: a set in which nothing
  dies and nothing is sorted loses a velocity that was right.
- **The card's own movement.** Its instance follows the sort anchor while the models stay where they are. `draw_order::moveInstance` tells
  Godot that it jumped.
- **A card that changes from the CPU to the GPU.** After `multimesh_set_buffer` with TAA on, Godot draws the two halves of a doubled buffer
  in turn, and a GPU write goes to the first. With direct writes there is no second half.
- **A small GPU effect**, below the 1,024 instances of the live draw, had its MultiMesh filled with zeros by `set_buffer`, so with TAA on
  Godot would draw from the second half, which the kernels never write. The allocation is zeroed already in 4.8, so nothing is set.

## Left over

- Animated vertices (Vertex Animation, #351), World Position Offset and vertices that a shader moves.
- Opaque and masked sprites.

## Tests

- Core: `liberafx_drawn_places_tests` (the rule), `liberafx_gpu_model_places_tests` (the step and its tables), `liberafx_render_graph_tests`
  (slots and marks stay with their particles), the frame inputs (what counts as put elsewhere).
- Unreal: `Libera.Runtime.Rendering.ModelVelocity` (what the primitive hands over, its mirrored part, rest) and `Libera.Render.ModelVelocity`;
  Unity: `LiberaModelVelocityVerification`. Both read the engine's own velocity texture. A cube of the engine rises beside the particles at
  their speed, and every pixel of theirs must have its velocity: on every way to draw, with births and deaths, with a moving camera, none at
  rest, none in the frame in which the game says that it put them elsewhere. The memory is there only while it is asked for.
- Godot: `model_velocity_smoke` reads the velocity texture too. The cube of Godot has a velocity, the models never have one, and a card that
  changes from the CPU to the GPU shows the same picture as one that was there from the start.
