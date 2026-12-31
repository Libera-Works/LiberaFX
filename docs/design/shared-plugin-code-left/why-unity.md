# Why does the plugin need this? The runtime of Unity

Read at commit `9e7e3a3e10` of `feat/f2-unity-godot-modules`: **35,978 lines in 216 files** (blank lines, comments and editor-only blocks included, generated files not). It continues [why-unreal.md](why-unreal.md) and why-unreal-gpu.md, with the same classes and rules.
Nothing was built or run. Every file was read, in a dense form that cuts lines at 95 characters and leaves out braces and blank lines; places that a number rests on were opened in full. A script checked that the ranges do not overlap and add up to 35,978.
**The class of a range is a judgement**: about 5,500 lines are exact ranges, 1,300 an estimated share of a file, 29,200 are files, or rests of files, with one main answer. "Away" is an estimate everywhere.

## 1. The answers

| Why the plugin has it | Lines | Share | Away (estimate) |
| --- | ---: | ---: | ---: |
| Only the engine can do it | 7,730 | 21 % | 300 |
| A feature that the small plugin does not have | 2,822 | 8 % | 0 |
| Public surface for games | 2,901 | 8 % | 0 |
| Core could do it, a step has it | 19,149 | 53 % | 10,770 |
| Core could do it, no step has it | 116 | 0 % | 70 |
| Wrappers | 561 | 2 % | 420 (tried and left: [section 2.9](../foundation-2.md)) |
| Two ways for the same thing | 701 | 2 % | 480 |
| Only development needs it (G5) | 1,947 | 5 % | 1,750, moved |
| Dead | 51 | 0 % | 51 |
| **Sum** | **35,978** | | **about 12,090 away, 1,750 moved** |

**Unity's main answer differs from Unreal's.** The layer between C# and Core is its largest piece, and only Unity has it. Unity has one component, so H3 is not needed.

## 2. The steps

| Step | Lines | Away (estimate) | The plan |
| --- | ---: | ---: | ---: |
| F1 | 2,136 | 1,500 (about 600 after a trial: [section 2.9](../foundation-2.md)) | 150 |
| F2 | 1,096 | **750** (650 to 850; about 320 after a trial: section 2.9) | 1,070 |
| F3 | 1,598 | 800 | 940 |
| F4 | 1,389 | 750 | 410 |
| F5 | 3,090 | 1,500 | 840 |
| F6 | 3,529 | 1,800 (about 540 after a trial: section 2.9) | not estimated |
| F7 | 428 | 220 (about 90 after a trial: section 2.9) | 310 |
| **F1 to F7** | **13,266** | **7,320** | **3,720 without F6** |
| G1 | 883 | 500 | in section 2.7 |
| G2 | 555 | 300 | |
| G3 | 3,644 | 2,300 | it became 818: [section 2.9](../foundation-2.md) |
| G4 | 801 | 350 (about 40 after a trial: section 2.9) | |
| **G1 to G4** | **5,883** | **3,450** | **4,580** |
| **All** | **19,149** | **10,770** | **8,300** |

F2 has the same fault as in Unreal, but smaller: about 750 lines away instead of 1,070. All of F2 is 1,096 lines: `RenderScope.cs` 430, `GpuParticleRuntime.cs` 301, `GpuParticleResources.cs` 132, `EmitterDelta.cs` 130 (Core's rule in C# again), and 103 in two small files.
The copies of descriptions are F1 and are ten times what the plan expects. The plan did not estimate F6, which is the main reason why the sum here is higher.

## 3. What was found in Unreal: is it here too?

| Finding | Here? | Lines | Where |
| --- | --- | ---: | --- |
| Wrappers around the host | Yes, with one guard written about 25 times: no host, debugger on, right thread, report | 561 | `FxEffect.Control.cs`, `FxSharedSimulation*.cs`, `FxGameTags.cs`, `FxGlobals*.cs` |
| A second layer of wrappers | Yes, only here: C# to native, by hand, although `LiberaNative.generated.cs` exists. Most methods check an id, pin it and make one call; many exist twice, by id and by name | in G3 | `Interop/LiberaFxNative.cs` 1,267, `NativeDescriptions.cs` 601, about 700 in small files |
| Two components | No | 0 | |
| Two ways to start a GPU effect | A small one: `LiberaGpuParticleRuntime` is a public component that can play alone. Tests use it, and `GPU-USAGE.txt` describes it to users | 39 in T | `GpuParticleRuntime.cs` 356-376, 782-799 |
| Double ways to draw | Yes. CPU sprites have a loop on the CPU beside the GPU way, though sprites need compute shaders anyway. Models have three ways: instances, one draw for each particle, moving models | 231 | `FxCpuParticleRenderInstance.cs` 300-411, `FxCpuModelRenderer.cs` 182-228, `.Movement.cs` |
| Materials resolved twice or three times | Yes: ribbon, model, sprite and metaball each have the code | 262 | `FxRenderNodeResolution.cs` 37-135, `FxSpriteMaterial.cs` 121-202, `FxMetaballMaterial.cs` 211-291 |
| The ribbon that waits for the GPU | Yes, the same: `GetData` in the frame | 169 | `FxTopologyCompute.cs` 131, 138 |
| Copied descriptions | **Yes, and longer than in Unreal**: Core's struct → a `Payload` class → a `Prepared` class. Ids become text and then bytes again. Fluid settings are copied both ways | 2,136 | `FxRenderDescriptionRead.cs`, `FxGpuProgramResolution.cs`, `FxRenderPayload*.cs`, `GpuMetadata.cs`, `Fluid2DSettings.cs`, `Fluid3DSettings.cs` |
| Read-backs written by hand | Yes: ten files ask the GPU for data, each with its own pending state. Unreal has five rings | 1,598 | `GpuFieldReadback.cs`, `FluidFieldReadback.cs`, `GpuPointSetPublish.cs`, `GpuParticleFieldGather.cs`, `FxCpuSpriteGpu.cs` 386-480 and others |
| Dead code | Almost none: `LeavePool`, `SetFieldOrigin`, `GetFieldOrigin`, `FromAsset`, `LiberaFxGpuMetaballSettings` | 51 | `GpuParticleRuntime.Pool.cs` 52-67, `FxSharedSimulation.cs` 325-344, `Fluid3DVolumeSource.cs` 49-56, `FxMetaballMaterial.cs` 26-32 |
| Development code | Yes: live game, statistics, debugger and preview in the component, debug drawing | 1,947 | `Live/` 729, `FxEffect.cs` 265, `FxEffect.Statistics.cs` 226 |

"Used by nobody" was checked with a search for the name in all of `Plugins/Unity` at this commit. The world Field origin has a comment that calls it a feature (#144), so ask before it goes. Part of the statistics is public and must keep its names.

## 4. The ten largest pieces

| # | Piece | Lines | Away | What takes its place | Danger |
| --- | --- | ---: | ---: | --- | --- |
| 1 | The C# border | 3,644 | 2,300 | G3: generated from Core's headers. Generated lines are not counted as runtime | Low: mechanical, and the compiler finds most faults |
| 2 | Models, ribbons, metaballs, lights, decals | 3,529 | 1,800 | F6 | Middle |
| 3 | Sprites, order, visibility, values of materials | 3,090 | 1,500 | F5 | High: every picture |
| 4 | Copies of descriptions | 2,136 | 1,500 | F1: C# reads Core's struct where it lies | Low. The search for a binding of the project stays |
| 5 | Read-backs | 1,598 | 800 | F3 | Low |
| 6 | Work lists and pools | 1,389 | 750 | F4. `GpuWork.cs` has an array, a counter, an `Add` function, a pin and a field for each of 24 kinds of work, about 700 lines. One `Add(kind)` that writes into memory of Core takes their place | Middle |
| 7 | Values of a step | 1,096 | 750 | F2 | High: births and times |
| 8 | Start, limits, values kept until a start, bindings | 883 | 500 | G1 | Middle |
| 9 | Render Targets and life of procedural resources | 801 | 350 | G4 | Middle |
| 10 | Double ways | 701 | 480 | one way for each renderer, with F5 and F6 | Middle: machines without compute shaders |

## 5. What is only in Unity

| What | Lines | Must it stay? |
| --- | ---: | --- |
| The C# border | 3,644 | Generated, not written |
| An own list of draws, with its own sort, its own groups of instances and its own state: `FxRenderSubmission.cs`, `FxRenderOrdering.cs` | 869 | In part. F5 brings a sorted list, so the sort and the groups go |
| Models written out into one mesh, so that any material of a project can draw them: `FxCpuModelExpansion.cs` | 362 | Yes: Unity's own materials cannot read our rows |
| Two render pipelines: the passes of `Universal/` and the built-in one | about 500 | Yes, while both are supported |
| Decals: one material for each colour, and reflection because the pipeline package is optional | 490 | Yes |
| Groups of cameras for meshes that differ by camera | 165 | Yes |
| Threads made by the engine for Core | 94 | Yes |

## 6. The runtime after each stage

| | Lines (estimate) |
| --- | ---: |
| Today | **35,978** |
| After the planned steps | **25,200** (the plan: 26,200 from 34,507) |
| After H1, H2 and the larger steps (H3 is not needed) | **23,900** |
| Development code moved out | **22,150** |
| With more of the engine part in one executor (reachable) | **21,500** |

The count of the plan (34,507) leaves out 1,481 lines of development files. The larger steps here are the wrappers, the double ways, the C# rewrites of Core and Unity's own list of draws.

**Proposals:** set F2 to 750 and F1 to 1,500 for Unity. Do G3 early: it is the largest piece with the lowest danger, and it stands alone. Write no new wrapper by hand in F2.
