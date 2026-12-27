# Fluids as lists of GPU work (#574, step 4)

Status: 2026-12-28. Requests 1 to 6 are built: Core makes the lists of a Fluid 3D and of a Fluid 2D (`LbGpuWorkFluids.h`), Unreal and Unity (`GpuWork.h`, `LiberaGpuWorkFluid3D`, `LiberaGpuWorkFluid2D`) step both from them, Godot its Fluid 3D. This continues [shared-plugin-code.md](shared-plugin-code.md) §2.1 and §4; the list and its executors are those of the sort (`LbGpuWork.h`, `GpuWork.h`).

## 1. What each plugin writes today

The plan of a substep, the constants, the length and number of substeps, the draw constants and the bookkeeping of read-backs are Core's. The code of all three plugins was read, 2D and 3D. Still written in each plugin:

- the first start: clear 8 fields, fill the water, write the first picture;
- the loop over the substeps with the clock of the simulation;
- which field goes to which binding, and a stand-in for each binding that a kernel does not read;
- the order after the substeps: volume textures, spray, coarse grid for the CPU, its copy, coarse grid for the GPU, cells for a Field;
- what a stop does: the next step starts anew, spray is cleared, read-backs are dropped.

The order after the substeps differs. Unreal makes spray, cells, coarse grids, volume textures; Unity volume textures, spray, coarse grids, cells; Godot volume textures, coarse grids, cells, spray. No reader depends on it, except this: the copy for the CPU comes before the GPU's grid, because both are made in the Divergence field.

What 2D has besides:

- three output textures instead of volume textures, written by the plan's own passes (color, raw fields, straight color): which one is bound depends on the pass;
- the Flow Map: a source texture with a sampler, and a plan that runs only while a reader is not served yet (`fluid2DStandsStill`, `updateFluidServed`: Core's; Unity has a copy of these lines). In Unreal and Unity a picture that is still
  loading does not count as served;
- the first picture: Unity renders it for every model, Unreal and Godot only for water, the others get cleared textures;
- Unity turns the rows of the Flow Map around with one constant (`Reaction`), because its textures begin at the bottom.

Not part of a step, and it stays outside: the light grid of lit smoke. It depends on the sun, so it is also made without a step. Its plan is Core's already.

## 2. What Core gives

One state for each fluid, and one call a frame:

- `Fluid3DWork`: started, clock, frames with a step, dropped time. The plugin keeps it and does not look inside.
- `addFluid3DStep(builder, work, input)`: adds everything of the frame. Input: settings, delta, the matrices of the box, the indexes of the external resources, and what is wanted (volume textures, spray sets, CPU grid with
  its read-back slot, GPU grid, cells).
- `addFluid3DStop(builder, work, ...)`: what a stop has to clear.
- `Fluid2DWork`, `addFluid2DStep`: the same for 2D. A stop is `work = {}`, as a 2D fluid has no spray. `fluid2DNeedsStep` says before a frame whether a Flow Map stands still, so the plugin takes no read-back slot for it.
- The plugin gets back the number of substeps and whether anything was recorded. A delta of 0 gives an empty list for a fluid that has started, but clears the spray of the last frame.

Fields, volume textures, nodes, World Field words and read-back buffers live longer than a list, so the plugin makes them and passes them in. The pool of the grids stays as it is (step 5 decides about pools).

- **Where it is called:** Unreal and Godot keep the clock and the read-back slots on the render thread and make the list there, in the same task that records it. Unity makes it on the main thread.
- **Before the list,** the plugin uploads the World Field words, keeps the GPU grid of the frame before (`FluidGridShare`) and copies the grids of other fluids behind the words. After it, it announces the new GPU grid. These copies stay in the plugin.
- **Spray:** the list holds the kernel that makes the points. The Point Set publish after it (Count, Scan, Write) is the one of all Point Sets and gets a list with them. In Unity it is in the list of the fluid: through the C interface
  the fluids come first, and a point set of the same call reads their records.

## 3. What the list and its executors learn

| New | Form | Why |
| --- | --- | --- |
| Clear | `clear` of a resource, also of an external one: 0 before the first dispatch. The word is in the list already, for the buffers that a list makes | first start, cells of a Field, spray of a stopped fluid. An external one gives its size with it, as Godot cannot ask a buffer for it. Each is written only after that, so it needs no item in the order |
| Repeat | an array at the end of the list: first dispatch, number, rounds, bytes between the constants of two rounds; not nested | a frame has up to 64 substeps of up to 144 passes: 9,216 items become 144. The constants differ only in the clock |
| Read-back | an array at the end of the list: how many dispatches come before it, resource, bytes, tag; never inside a Repeat | the CPU's grid is copied before the GPU's is written over it |
| Texture | `kind` of an external resource: 0 a buffer, 1 a texture | volume textures; 2D: output, source map |
| Several modules in one list | exists already: each dispatch names its module | fluid, volume texture, spray |

- **Unbound bindings:** `kLbUnbound` as for the sort: what the code of the kernel does not name. ApplyForces names the words of the Fields, so without a pushing Field the list has a word of its own for it. Unity needs no stand-in either, and the five of every fluid are gone. Godot binds one, for each size of element, shared by all lists.
- **Each dispatch has a step of its own.** Every pass reads what the one before wrote, and an executor sets a barrier only where the step changes.
- **What the executors do not have yet** (read on 2026-12-27, before they landed):
  - Godot keeps one binding set for each shader. A fluid runs the same kernel with several bindings in one list, so the key has to be the shader and its buffers. It comes with the instances of sprites.
  - Godot passes constants as a push constant, 128 bytes at most. The fluids have 288 (3D) and 608 bytes (2D). The uniform buffer comes with the instances of sprites too. It cannot be written inside a compute list, so a Repeat is one
    compute list for each round, as before. Since request 4 the buffers go by the different constants of a list, not by its dispatches: the passes of a substep share one. A read-back is a copy between two compute lists.
  - Unity had no Repeat and no read-back, and cleared only a few words of its own. Since request 3 it has them: a Repeat is a loop, a read-back is asked for between two dispatches and goes to whoever asked for the work (by the tag), and
    the clear of an external buffer is an upload of zeros, which only a start and the small table of cells need.
  - Unreal had buffers and textures to read. Since request 2 it has Repeat (a graph pass for each round), read-backs (`FRHIGPUBufferReadback`, by the tag) and textures to write (the caller gives the view).
- **Refuse, do not ignore.** From the moment a field exists, an executor that does not support it refuses the list with a message. Unreal also refuses Repeat and Read-back in a list whose dispatches are recorded later with those of other systems.
- **Numbers:** the modules of the fluids begin at 32. Their dispatches have the stage None. Smaller numbers belong to the lists of particles and renderers.
- **Shared stages:** fluids do not share passes with other systems today, and they do not begin to with this step. The number of graph passes stays the same.
- **Matrices:** as the module's constants lie in memory, columns first. Core turns the matrix of the engine once, on the way in.
- **Capability:** a plugin says which kinds of item it knows. Without textures it gets no volume copy; the fluid then is not started, with one message.

## 4. Requests

| Nr | What | Proof |
| ---: | --- | --- |
| 1 | Core: `addFluid3DStep`, `addFluid3DStop`, Clear, Repeat, Read-back. A test writes the list out as an executor runs it and compares every pass, buffer, group and constant with Core's plan. It does not run the kernels: the pictures of requests 2 to 4 show those | native tests |
| 2 | Unreal: 3D through the list, texture and read-back items; the old code goes | see below |
| 3 | Unity, 3D | the same |
| 4 | Godot, 3D | the same |
| 5 | Core and Unreal, 2D | the same |
| 6 | Unity, 2D | the same |
| 7 | Godot, 2D | the same |

Proof for each engine: the same picture as before, with the tests of the fluids (smoke, fire, water, a push from a Field, spray, both grids, off and on), and no new allocation in a frame. **No timing for each step** (user,
2026-12-27, request 1450): the code moves to Core even when it costs speed at first. This replaces the stop rule on GPU and CPU time that stood here.

What changes on purpose: a frame without a step (delta 0) of a fluid that has started records nothing but the clearing of the last spray. Unreal wrote the grids, the cells and the volume textures again before, from the same fields. The same holds for 2D.

The first picture of a 2D fluid is rendered for every model, as Unity did. Unreal and Godot cleared the textures of smoke, fire and Flow Maps instead. The kernels write exactly zeros from fields of zeros, so both give the same texels.

## 5. Open

- Each fluid makes a list of its own in Unity. The executor dispatches at once and has no command buffer, so this costs one more call of Core for each fluid. One list for all fluids of a scope is possible later: a fluid that another one
  pushes needs its grid first.
- Order of request 1 and `GpuWork.h`: its resource record has no size of its own, so `clear` and `kind` go into it before it lands, with the sort in Unity. The list has one: Repeat and Read-back go to its end with request 1. An executor refuses
  what it does not know.
