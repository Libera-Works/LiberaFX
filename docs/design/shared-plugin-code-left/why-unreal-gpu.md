# Why does the plugin need this? `LiberaGpuRuntime` of Unreal

Read at commit `372b83e785` of `feat/f2-unreal-modules`: **12,392 lines in 88 files** (blank lines and comments included). It continues [why-unreal.md](why-unreal.md), with the same classes and rules.
Nothing was built or run. Every `.cpp` was read; of the headers the declarations. A script checked that the ranges do not overlap and add up to 12,392. **The class of a range is a judgement**: 2,526 lines are exact ranges,
360 are an estimated share of a file, 9,506 are files, or rests of files, with one main answer. "Away" is an estimate everywhere.

## 1. Where are the 1,900 lines of F2?

**They are not there. The honest number is about 1,000 lines away, not 1,900.**

| F2: values of a step and of the emitter | Lines | Away (estimate) |
| --- | ---: | ---: |
| `LiberaRuntimeForUnreal` | 796 | 600 |
| `LiberaGpuRuntime` | 659 | 380 |
| **Both** | **1,455** | **about 980** (850 to 1,100) |

In this module they are: `GpuEffectRuntime.cpp` 392 (functions that set one value each 511-768, `HoldStopped`, `WantsStep`, `Tick` 1127-1270), `GpuEffectRuntime.h` 154, `GpuState.h` 63 (the frame and the values again), `GpuEffectRuntimeOrigin.cpp` 28, `GpuParticleBlend.cpp` 22.

Why the plan has more: the 1,900 come from rows 1 and 2 of the first survey, which count 820 and 1,410 lines as the same in three engines. Those rows are files, not a step. The same files hold work of other steps:

- reading and copying the description (`ReadGpu`, `ReadDraws`, `ReadModelMaterials`): F1 here, 2,326 lines in both modules, where the plan expects 200;
- admission, order and batches of the dispatches: F4 here, 808 lines, where the plan expects 70.

So the lines exist, but two other steps take them. If F2 is measured against 1,900, it stops at rule 3 although it did its work. **Proposal: F2 1,000, F1 1,600, F4 360 for Unreal.**

Births, the clock of the spawns and the delta of the emitter are in Core already (`SpawnClock`, `LbGpuEmitterDelta`). What is left of F2 is carrying: the component side reads a value, a function checks it, a field keeps it, a render command copies it to the state,
the frame copies it again. One struct of Core, filled by Core and handed over once a step, takes the place of all five.

## 2. The answers

| Why the plugin has it | Lines | Share | Away (estimate) |
| --- | ---: | ---: | ---: |
| Only the engine can do it (RDG, RHI, shader classes, GPU scene writes, buffers) | 3,596 | 29 % | 0 |
| A feature that the small plugin does not have (fluids, fake lights, Render Targets, stereo views, procedural) | 2,532 | 20 % | 0 |
| Core could do it, a step has it | 5,286 | 43 % | 2,660 |
| Core could do it, no step has it | 117 | 1 % | 60 |
| Two ways for the same thing | 397 | 3 % | 290 |
| Only development needs it (G5) | 448 | 4 % | 380, moved |
| Can go without replacement | 16 | 0 % | 16 |
| **Sum** | **12,392** | | **about 3,030 away, 380 moved** |

**F1 to F7 for the whole Unreal runtime** (both modules, 42,676 lines):

| Step | Lines, first module | Lines, GPU module | Lines, both | Away, both (estimate) | The plan (section 2.5) |
| --- | ---: | ---: | ---: | ---: | ---: |
| F1 | 1,274 | 1,052 | 2,326 | 1,600 | 200 |
| F2 | 796 | 659 | 1,455 | 980 | 1,900 |
| F3 | 455 | 1,060 | 1,515 | 790 | 590 |
| F4 | 354 | 454 | 808 | 360 | 70 |
| F5 | 1,463 | 944 | 2,407 | 1,300 | 1,080 |
| F6 | 1,904 | 362 | 2,266 | 1,230 | not estimated |
| F7 | 0 | 505 | 505 | 250 | 150 |
| **F1 to F7** | **6,246** | **5,036** | **11,282** | **6,510** | **3,990 without F6** |
| G1, G2, G4 | 1,310 | 250 | 1,560 | 890 | in section 2.7 |

All planned steps together: 7,400 here, 7,210 in the plan (3,990 + 3,220). **The sum of the plan holds; its division into steps does not.**

## 3. What was found in the first module: is it here too?

| Finding | Here? | Lines | Where |
| --- | --- | ---: | --- |
| Wrappers | Not a layer of its own. But `GpuEffectRuntime.cpp` has 23 of the 56 render commands of the module, most of them to carry one value | in F2 and F7 | 335-768 |
| Double ways to draw | Yes, for ribbons: an own raster pass (`GpuTopology.cpp` 208-268) and a mesh with a material | 61 | the first is for effects without a material |
| Double ways to compute | `GpuTopologyCompute`: ribbons of CPU particles, built on the GPU and read back. It waits for the GPU in the frame (`FlushRenderingCommands`) | 165 | `GpuTopologyCompute.cpp`, `.h` |
| Two ways to start a GPU effect | An own asset with an importer, played by `ULiberaEffectComponent::SetGpuEffect` (`EffectGpuPlayback.cpp`), beside the program that comes with the package | 171 | `GpuEffectAsset.cpp` 214-266, `.h` 411-508, `GpuEffectRuntime.cpp` 815-833 |
| Copied descriptions | **Yes, the largest piece**: the program of the package is copied field by field into 10 structs, and from there into the inputs of Core's work lists | 1,052 | `GpuEffectAsset.*`, `GpuTopology.cpp` 8-61, `GpuConstraints.cpp` 33-69, `GpuCpuSprites.cpp` 56-111 |
| Dead code | Almost none: `GetPreviewBounds`, used by one test | 16 | `GpuEffectRuntime.cpp` 1035-1050 |
| Development code | Measured boxes, counters, switches and read-backs for tests | 448 | `GpuDrawBoxes.*`, `GpuCpuSprites.cpp` 318-391, `GpuParticleDispatch.cpp` 33-95 |

How "used by nobody" was found: all names of functions in the public headers were searched in all C++ and C# files of the commit.
`SetGpuBatching`, `SetGpuLiveOnly`, `ReadGpuPoolAllocations` and the functions that count dispatches are called by tests only. They are counted as development.

## 4. The ten largest pieces

| # | Piece | Where | Lines | Away | What takes its place | Danger |
| --- | --- | --- | ---: | ---: | --- | --- |
| 1 | Copies of the GPU program | `GpuEffectAsset.h` 1-410, `.cpp`, `ResetEffect`, inputs of topologies and constraints | 1,052 | 700 | F1: the state holds the program of Core; the work lists take it | Low, but saved assets of the own GPU asset |
| 2 | Read-backs, five rings of three written by hand and one of Core | `FieldReadback`, `ParticleFieldReadback`, `PointSetPublish`, `DecalRows`, `SceneDepthReadback` | 1,060 | 520 | F3: one ring with a tag, Core decodes | Low |
| 3 | CPU sprites on the GPU, inputs of sort, instances and parameters | `GpuCpuSprites.*`, `GpuModelRenderer.cpp` 84-145, 404-456, 553-595, `GpuRenderPasses.cpp` | 944 | 400 | F5: one chain, made by Core | High: every picture |
| 4 | Values of a step and of the emitter | see section 1 | 659 | 380 | F2 | High: births and times |
| 5 | Settings and steps of fluids | `GpuEffectRuntime.cpp` 335-481, `FluidField.cpp`, `GpuFluid3D.cpp` 50-146, `GpuState.cpp` 78-170 | 505 | 250 | F7 | Middle |
| 6 | One frame, one dispatch | `GpuParticleDispatch.cpp`, `GpuParticleBlend.cpp`, `GpuBatchDispatch.cpp` | 454 | 150 | F4 | Middle |
| 7 | Development code | section 3 | 448 | 380, moved | G5 | Low |
| 8 | Ribbons and metaballs | `GpuTopology.cpp` 62-205, `GpuTopologySurface.cpp` 100-161, `GpuMetaballRenderer.cpp` 139-212 | 362 | 130 | F6 | Middle |
| 9 | The own GPU asset | section 3 | 171 | 150 | goes with H3: the same package plays through one component | Middle: saved assets |
| 10 | The ribbon that waits for the GPU | `GpuTopologyCompute.*` | 165 | 140 | ribbons of CPU particles stay on the CPU, or go the way of GPU ribbons without a read-back | Middle: effects that ask for "compute only" |

The checks of a program (`GpuEffectAssetValidation.cpp`, 137 lines) run when an effect is set **and** at each reset. With F1 and G2 they are Core's and run once, when the package is loaded.

## 5. What stays

The executor of Core's work lists is small and right: `GpuWork.*`, `GpuStages.*` and `GpuPool.*` are 626 lines and carry 30 modules of shaders. The write into the GPU scene (`GpuModelRenderer.cpp`, about 400 lines) exists because the engine writes instances late and Core wants to join many systems into few passes.
The features need their passes: fake lights 523, Render Targets 692, fluids about 900.

## 6. The whole Unreal runtime

| | First module | GPU module | Both |
| --- | ---: | ---: | ---: |
| Today | 30,284 | 12,392 | **42,676** |
| After the planned steps | 25,500 | 9,700 | **35,300** |
| After H1 to H3 and the larger steps | 22,200 | 9,400 | **31,600** |
| Development code moved out | 20,700 | 9,000 | **29,700** |
| With more of the engine part in one executor (reachable) | 19,900 | 9,000 | **28,900** |

The first report said 32,000 to 33,000 with this module unchanged. The number of today is counted with editor-only blocks; the count of the plan (42,469) leaves them out.
