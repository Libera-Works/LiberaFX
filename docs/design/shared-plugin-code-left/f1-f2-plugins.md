# Steps F1 and F2 in the plugins, file by file

Core's part is made: [foundation-2.md](../foundation-2.md) section 2.2. The two steps change the same files. **F2 comes first**, with the one part of F1 that it needs: each GPU system keeps the package's `ScopePayload` (C#: the payload handle) and
the index of its program. The rest of F1 is a clean-up that can come later or not at all.

**What was counted.** Both steps were tried in Unity and in Godot (branches `try/f1-f6-unity`, `try/f2-f7-g4-unity`, `try/f1-godot`, `try/f2-godot`). The trials compile, or their syntax was checked; none was run. The estimates were about two to five times too high:

| | F1 estimated | F1 tried | F2 estimated | F2 tried |
| --- | ---: | ---: | ---: | ---: |
| Unreal | 1,600 | not tried | 1,000 | not tried |
| Unity | 1,500 | about 600, from one file of 232 lines that became 179 | 750 | 318, all places |
| Godot | 1,200 | 249, all of the GPU part; the CPU draws would add little | 450 | 338, all places |

Most lines that looked like copies find and check the assets of a project and word the errors. The tables of files below still show the old estimates: they say where to look, not how much goes.

**The rule is no longer a number of lines.** A step is worth it when a rule exists once afterwards that existed in each engine, when there are fewer calls into Core and fewer places for a fault. The lines stand beside it, and a plugin must not get larger.

| Godot | F1 | F2 |
| --- | --- | --- |
| Rules that exist once | none: the engines copied numbers, they decided nothing | the window of births, the counter of bursts, the order of rate, burst and Emitter Delta, the checks of matrices and rows, clearing a stopped system, waiting in a pause, World Fields as a system sees them, the matrix of a ribbon, the camera in effect space |
| Calls into Core for a system and step | the same | from up to about 25 to none; one call for a host and frame |
| A new setting or value | one place less in each engine | no place in an engine when it travels in the rows of the step |
| Copies | none of the program when an instance is made; the packets are no longer copied when an effect loads | a frame that is like the last allocates nothing |

Before it: E1 and E2 (files move), H1, F3's plugin part, and H2. After H2 the render state holds the Core host and a handle of its scope, so nothing here gets a wrapper: the calls below are made on that host directly.

## The same in all three

1. Load: keep the plan's `ScopePayload` (C#: the payload handle). Look up assets by the texts of the package; keep only what was found (textures, materials, meshes) beside the index of the program.
2. Spawn: `libera_gpu_system_create` before any buffer, with the payload of `libera_spawnable_host_gpu_payload` and the name of the effect. A refusal is reported with its text. `INVALID_HANDLE`: the instance is over already, nothing is made.
3. After each advance: begin, add, end. Then `libera_spawnable_host_publish_gpu_sources`.
4. Where the engine records its work: take, for each step upload the World Fields (once for steps with the same number), write the rows of the scene depth, give the values with the buffers to the work list, give the frame back with its number.
5. `CLEAR` frees or clears the particles once, `COPY` keeps the ones before the last step, `SNAPSHOT` publishes the Point Sets before the step.
6. Drawing reads `draw`, `topologies` and `views` of the frame.

## Unreal

| File | F1 away | F2 away | What goes, what stays |
| --- | ---: | ---: | --- |
| `LiberaGpuEffectAsset.h`, `.cpp`, `LiberaGpuEffectAssetValidation.cpp` | 560 | 0 | The ten structs beside the package and the functions that fill them. The own GPU asset stays until H3. Today it saves the structs, not the bundle they came from; it must save the bundle, and Core reads that (`readGpuProgram`) |
| `LiberaSpawnableRenderGpu.cpp` | 330 | 150 | F1: `ReadGpu`, `ReadGpuRenderer`, `ReadGpuTopologyMaterial` keep the search for assets. F2: `ReadGpuDrawTransform`, `ReadGpuEffectValues`, `ValidatePendingGpuDispatches`, half of `IssueGpuFrame` |
| `LiberaSpawnableRenderDraws.cpp`, `LiberaSpawnableRenderStateImpl.h` | 330 | 90 | F1: `ReadDraws`, `ReadModelMaterials` and their structs. F2: the pending values of an instance |
| `LiberaSpawnableRenderUpdate.cpp` | 0 | 230 | In `StageUpdate`: matrices, bursts, rate, World Fields, discontinuity. The CPU draws in it stay for F5 |
| `LiberaSpawnableRenderFixedStep.cpp` | 0 | 85 | The whole file |
| `LiberaSpawnableRenderSpawn.cpp` | 80 | 45 | F1: copies into the runtime. F2: the memory limit; procedural resources leave the sum until G4. The limit of 4,096 renderers stays (F5) |
| `LiberaGpuEffectRuntime.cpp`, `.h` | 180 | 330 | F1: `ResetEffect` copies the program. F2: the functions that set one value each, `QueueBurst`, `HoldStopped`, `WantsStep`, `Tick`, with their render commands. Settings of fluids stay (F7) |
| `LiberaGpuState.h`, `.cpp`, `LiberaGpuParticleDispatch.cpp` | 40 | 50 | `FLiberaGpuFrame` becomes a step of Core's frame; `RenderView` calls `gpu::frameView` |
| `LiberaGpuTopology.cpp`, `LiberaGpuConstraints.cpp`, `LiberaGpuCpuSprites.cpp`, `LiberaGpuEffectRuntimeOrigin.cpp`, `LiberaGpuParticleBlend.cpp` | 80 | 20 | Inputs copied number by number |
| **Sum** | **1,600** | **1,000** | |

**Threads:** the game thread fills, the render thread takes. One `GpuFrames` for each render state, captured by the render command as a shared pointer, so it outlives the component. One command a frame takes the place of one command a value. The
frame is given back when the graph has copied its uploads, not when it was recorded.

### What F2 in Unreal settled

- **The code:** `LiberaGpuFrames.cpp` takes the frame to the render thread, runs its steps round by round and gives it back. It is the only place where the two threads meet for a step. The runtime is 966 lines shorter. `LiberaSpawnableRenderFixedStep.cpp`,
  `LiberaGpuFrameBoundary.h`, the emission window, the counter of bursts, the rate, the Emitter Delta and the matrices of ribbons are gone.
- **Systems of several effects in one dispatch** (#274, #278): steps of systems that share a pool wait on the render thread until the frames of the world are there, and their frames are given back after them. When eight frames are out, as in a test that
  never draws, the game thread lets the render thread run what waits and goes on.
- **Fluids** are systems of the frame with their steps, time and World Fields. Their settings, and the matrix that they are drawn with, stay in the plugin until F7.
- **Ribbons on Surface Edges** still read the edges from the host, as in Godot.
- **Memory:** the sum of a scope is Core's (`gpu::scopeBytes`), and the limit of 256 MiB for one scope is gone. The plugin asks before it makes an instance, because its own sum holds procedural resources too.

## Unity

| File | F1 away | F2 away | What goes, what stays |
| --- | ---: | ---: | --- |
| `LiberaFxGpuProgramResolution.cs` | 230 | 0 | `TopologyDraw`, the lists of materials, textures and inputs. The search for a binding of the project and its checks stay |
| `LiberaFxRenderDescriptionRead.cs`, `LiberaFxRenderPayload.cs` | 400 | 0 | The `Payload` classes between Core's struct and the `Prepared` classes |
| `LiberaFxRenderPayloadModels.cs` | 170 | 0 | What only repeats a struct of Core. What was found in the project stays |
| `LiberaGpuMetadata.cs`, `LiberaGpuTopology.cs`, `LiberaGpuConstraints.cs`, `LiberaGpuPointSetPublish.cs`, `LiberaGpuParticleFieldGather.cs` | 330 | 0 | Copies of kernels, resources, constraints and topologies; ids as text |
| `LiberaFluid2DSettings.cs`, `LiberaFluid3DSettings.cs`, `LiberaFluid3DSurfaceEvents.cs` | 230 | 0 | Copied both ways. The public classes keep their names and hold Core's struct |
| `LiberaFxNativeDescriptions.cs` | 140 | 0 | Accessors that nobody calls any more. The rest is G3's |
| `LiberaFxRenderScope.cs` | 0 | 330 | `HoldStopped`, half of `Apply`, `ReadStepFields`, `RefreshGpuEmissionWindow`, `RunSteps`, `ReadBurst`, `ClearBursts`, `SpreadBirths`, `ReadDrawTransform`, `SetWorldFieldConsumerMatrix` |
| `LiberaGpuParticleRuntime.cs` | 0 | 190 | `StepSpawnable` takes a step of the frame; `RenderView` and `RenderProjection` go, `HostProjection` stays |
| `LiberaGpuParticleRuntime.EmitterDelta.cs`, `.Discontinuity.cs`, `.Fields.cs`, `.EventSpawn.cs` | 0 | 200 | Core's rules in C# again |
| `LiberaGpuParticleResources.cs`, `LiberaFxNativeFrameInputs.cs` | 0 | 30 | |
| **Sum** | **1,500** | **750** | |

`LiberaGpuParticleRuntime` can also play alone (`StepCircular`, public). It has no host, so it keeps its own small step until its way is decided (two ways, section 2.8). It is not part of these numbers. C# reads the frame as `LiberaGpuFrame*`; no list is made of it.

### What F2 in Unity settled

- **One frame for one effect** (`LiberaGpuFrames`): made after the advance, read in place, given back when all its scopes have recorded their steps. The scope and the runtime ask Core nothing about a step any more. A new instance takes its first steps from the frame, too, so
  there is one way for a first step, a step and a fixed step where there were three.
- **Water that throws points** (`surfaceEvents`) is registered as a system, because the particles that are born of them ask Core how many snapshots there were. Its steps in the frame are not read before F7. All other fluids are not registered and do not count in the 512 MiB yet.
- **Stays:** `RenderView` and `RenderProjection`. `libera_gpu_frame_view` takes the basis and the origin; the six places that draw, those of the CPU particles among them, have the finished matrix. It is no value of a step; F5 or F6 would take it.
- **A runtime that plays alone** (`Step`, `StepCircular`, `StepSpawnable`) keeps its clock of births and has no Emitter Delta: its emitter stands still for the shader.
- **The spawn rate of a binding** (`LiberaFxUnityGpuProgramBinding.spawnRate`) is gone, as in Godot: no effect package has a program without a rate. An asset that was saved with it loads; Unity passes over the number.

## Godot

| File | F1 away | F2 away | What goes, what stays |
| --- | ---: | ---: | --- |
| `LiberaFxGodotGpuPayload.cpp` | 330 | 0 | Package to `EmitterConfig`. What a texture or a shader needs stays |
| `LiberaFxGodotGpuCreate.cpp` | 110 | 20 | F1: the second copy. F2: the memory limit and the million particles |
| `LiberaFxGodotRenderConfig.cpp`, `LiberaFxGodotRender.h` | 430 | 0 | `Draw` and `CpuParticleDraw` keep the pointer to `draw::Draw` and the assets that were found |
| `LiberaFxGodotGpuTopology.cpp`, `.h` | 200 | 0 | Settings copied there and back |
| `LiberaFxGodotGpuInternal.h` | 130 | 30 | `EmitterConfig` becomes the program and what was found |
| `LiberaFxGodotGpu.cpp` | 0 | 200 | In `advance`: births, bursts, steps and their order |
| `LiberaFxGodotGpuResources.cpp` | 0 | 90 | `updateFieldMappings`, `publishParticles` (matrices), `prepareParticleStep`, `stepInput` |
| `LiberaFxGodotGpuFrameInputs.cpp` | 0 | 110 | All but the groups of cameras |
| **Sum** | **1,200** | **450** | |

Godot knows its cameras before the frame and gives them in the input. It records on the render thread: that takes the frame, as in Unreal.

What F2 in Godot settled, for the other two as well:

- **A program without a rate** does not come out of the export of an effect, so the players' own setting (`gpu_spawn_per_second`, `GpuSpawnPerSecond`) did nothing there. It is gone in Godot, which plays only effects.
  The export of a single GPU program, which could still make one, is gone (foundation-2.md, section 2.10).
- **The systems of the effect itself:** Godot makes its host before the renderer now, so Core admits a system before it has a buffer.
- **The sources of the read-backs** are made known to the host before the frame, because the frame places those of the particle systems. They are published after it, as before.
- **The scene depth:** the engine gives the view and the projection of its picture, and `libera_gpu_frame_depth` makes the four rows, also those of a view without perspective (#627).
- **Fluids** still ask the host for their steps (`gpuStep`), until F7. A Fluid 3D whose water throws points is a system of the frame already: Core counts its steps and tells the particles that are born of them when to take the points (#399).
- **Ribbons on Surface Edges** still read the edges from the host.

## Danger, and what shows it

- **Births and times** (high): the same effects at 30, 60 and 144 frames a second in each engine, counts of births against `liberafx_gpu_frame_tests`; pause, seek, quality off and on, Finish.
- **A changed picture where the engines differed before.** Expected and allowed: last bits of the time in Unreal and Unity; Emitter Delta in frames without a step in Godot; Point Sets with several steps a frame in Unity and Godot. Anything else is a fault.
- **An effect that was admitted and is not any more:** only in Unity and Godot, and only when its GPU particles (with their registers, ribbons and Point Sets) and its fluids together need more than 512 MiB at once. Until now the
  fluids alone were counted. The largest package of the tests needs 144 MiB with one instance of each scope, so none of them is refused; many instances of a large group can be. With 64 bytes and 100 registers a particle, 512 MiB are 1.1 million particles.
  Unreal refuses nothing new, and it admits a scope of more than 256 MiB.
- **A wrong call is heard.** Every refusal of `libera_spawnable_host_add_gpu_system` and `libera_spawnable_host_add_gpu_frame` with an effect that is there gives a text; the engine writes it and ends the effect,
  so it stands in the log once. The size of an element is no value of a step any more: the particle and event buffers have elements of 16 bytes in every engine, and Core knows it. A plugin that gave the bytes of a
  whole particle got an empty list without a word, and 21 pictures in Godot were empty (rows in `GpuFrameTests.cpp`).
- **A payload of the wrong scope** is refused (`INVALID_ARGUMENT`). Unity reads its payloads from bytes today (`libera_gpu_payload_read`); those name no scope and are refused, too.

## For later steps

- **F7, Godot's Fluid 3D** takes two steps that no frame has. It starts a new fluid with a step at delta 0, which fills its grids so that it can be shown before time moves. And after a step with spray it takes one more at delta 0 when time stands still, which
  clears the records of the spray; without it the same points would be published again in each frame of the pause. A frame has a step of a fluid only when time moves. So F7 either puts both into the frame (a step with delta 0,
  which `LiberaGpuWorkFluid3D` already takes), or Godot keeps the two. The first is better: Core's list does the right thing with a delta of 0,
  and the fluid code of Unity and Unreal has the same case (it looks at `started` and `sprayed`), so all three need it.
- **The converter** can warn before an engine refuses. The number to compare is the sum of `scopeBytes` (`libera_gpu_payload_bytes`) over the root and each group times the instances that it may have at once, against
  `kLbEffectMemoryBytes` (512 MiB). The converter does not know how many live at the same time, so only a scope that is over the limit alone is certain to be refused; more is a hint. `GpuProgramBudget` compares another number: 256 MiB for one program, particles, registers and packets only.
  The entries `gpu-work-budget` and `effect-gpu-memory` of `Limits.json` still describe the engines as they are; they change with the plugins.
