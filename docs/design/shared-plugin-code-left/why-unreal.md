# Why does the plugin need this? A reading of the Unreal runtime

Read at commit `372b83e785` of `feat/f2-unreal-modules`: the module `LiberaRuntimeForUnreal`, **30,284 lines in 196 files** (blank lines and comments included).
Not read: `LiberaGpuRuntime` (12,392 lines), the live preview, the uncooked and the editor modules. Nothing was built or run.

How it was judged: every `.cpp` was read. The large headers were read whole; of about 45 small headers only the declarations. Each file, or each range of lines in it, got one answer. A script checked that the ranges do not overlap
and that all of them add up to 30,284. **The answer for a range is a judgement.** 7,841 lines were judged as exact ranges; 2,768 are a share of a file that I estimated; the remaining 19,675 lines are files, or rests of files, with one main answer.
"Lines away" are estimates throughout.

## 1. The answers

| Why the plugin has it | Lines | Share | Away (estimate) |
| --- | ---: | ---: | ---: |
| Only the engine can do it (scene proxies, uploads, materials, meshes, sockets, assets, ticks) | 8,246 | 27 % | 0 to 800 |
| A feature that the small plugin does not have | 4,347 | 14 % | 0 |
| Public Blueprint or C++ surface | 3,465 | 11 % | 0 to 300 |
| Wrappers, forwarding and copies between our own classes | 2,824 | 9 % | 1,850 |
| Core could do it, a step has it | 7,556 | 25 % | 4,740 |
| Core could do it, **no step has it** | 669 | 2 % | 400 |
| Two ways for the same thing | 1,154 | 4 % | 800 |
| Only development needs it (goes to another module, G5) | 1,739 | 6 % | 1,500, moved |
| Can go without replacement | 284 | 1 % | 284 |
| **Sum** | **30,284** | | **about 8,070 away, 1,500 moved** |

"Core could do it, a step has it", by step:

| Step | F1 | F2 | F3 | F4 | F5 | F6 | F7 | G1 | G2 | G4 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Lines here | 1,274 | 796 | 455 | 354 | 1,463 | 1,904 | 0 | 736 | 202 | 372 |
| Away (estimate) | 900 | 600 | 270 | 210 | 900 | 1,100 | 0 | 450 | 120 | 190 |

Two of these differ from the plan:

- **F2 expects 1,900 lines, and I find 796 in this module.** The rest must lie in `LiberaGpuRuntime` or in what I counted as wrappers. Rule 3 stops a step that stays under half of what it expects, so F2 needs its number checked first.
- **F1 expects 200 lines, and I find 1,274** that copy a description into fields of our own.

## 2. Why the other plugin is so much smaller

Its engine connection has about 7,400 lines. It does the same job in this way:

- One component plays all effects through handles. Every call is a command in a queue, and one switch on the render thread carries it out. We have two components for one effect.
- Its Core makes finished vertices. The engine part has two draw functions, one for sprites and one for models. Each kind of renderer of ours has its own reading, material, evaluation and primitive.
- It has no GPU particles in the engine connection, no bounds for each draw, no visibility for each view, and a fixed set of materials.

**We cannot reach 7,400 lines without giving up features.** Features that it lacks and our public surface are 7,812 lines together: Globals, Point Sets, Fields, clips, notifies, Sequencer, game tags, quality, views, Render Targets,
post process, vertex animation, fluids, statistics. That is more than its whole connection. What is really too large is the way we connect: wrappers, double ways, copies and a render path for each kind.

## 3. The ten largest pieces

"Lines" are the lines judged to belong to the piece. All numbers in "Away" are estimates.

| # | Piece | Where | Lines | Away | What takes its place | Danger |
| --- | --- | --- | ---: | ---: | --- | --- |
| 1 | A render path for each kind of renderer | `SpawnableRenderCpuSprites.cpp`, `CpuModels*`, `CpuMetaballs`, `CpuDecals`, `GpuWrite.cpp` 118-342, `CpuSpriteBatches.cpp` 136-673, `RibbonRenderer.cpp`, `CpuMetaballSurface.cpp` | 3,367 | 2,000 | F5 and F6: Core gives finished rows and draws, one executor | High: every picture |
| 2 | The wrapper layer: `SpawnableComponentControl.cpp`, `Inspection.cpp`, their 480 declarations, forwarders in the shared world and the render state | join, thread check, debugger check, scope and result conversion written again in each function, about 20 times | 1,957 | 1,150 | The render state holds the Core host and a scope handle; one guard | Middle: threads and the debugger |
| 3 | Copies of descriptions | `StateImpl.h` 244-505, `SpawnableRenderGpu.cpp` 170-530, `Draws.cpp` 38-305, `ReadCpu*` | 1,274 | 900 | F1: read in place | Low: same picture |
| 4 | Two components for one effect | `EffectPackagePlayback.cpp`, `EffectComponentGameIo.cpp` 195-373, `EffectComponent.cpp` 98-296, copied properties | 867 | 700 | One component | High: saved levels, Blueprints, delegates |
| 5 | Values of each step and emitter | `SpawnableRenderUpdate.cpp` (one function of about 600 lines), `FixedStep.cpp`, `Control.cpp` 382-590 | 796 | 600 | F2 | High: births and times |
| 6 | Playback rules | `EffectGameValues.cpp`, `QualityContext.cpp` 65-162, `BoneSlots.cpp` 133-200, `ClipSubsystem.cpp` 225-350, Signal bindings (written twice) | 736 | 450 | G1 | Middle |
| 7 | A second way to draw CPU sprites and models | `CpuSprites.cpp` 266-405, `CpuModels.cpp` 335-421, `CpuSpriteInstances`, `NativeRenderPrimitives.cpp` 31-101, 249-281, 426-518 | 511 | 400 | One primitive; a row comes from the card or from Core | High: it is also the fallback, see below |
| 8 | Read-backs, cells and field sources | `Inspection.cpp` 69-234, `ParticleFields`, `PointSets`, `FluidFields` | 455 | 270 | F3 | Middle |
| 9 | Bookkeeping of GPU scopes | `SpawnableRenderGpu.cpp` 20-155 and 584-611, `GpuScopeRetirement.h`, `ScopedGpuKey.h` | 354 | 210 | F4 | High: lifetime on the card |
| 10 | The same small helper several times | materials made in 4 to 5 places, three primitive wrappers, value textures in about 5, owner transform in 4 | about 530 | 330 | One material maker, one upload, one primitive | Low |

Moved, not removed: 1,739 lines of development code (section 5).

Piece 7 must not simply be deleted. The second way also runs when there is no compute shader, when a Render Graph has no form for the card, and for sorted procedural sprites under a Render Target.
The aim is one primitive and one buffer layout with two sources of rows.

## 4. Core could do it, and no step has it

| Lines | What | Where |
| ---: | --- | --- |
| 229 | Bookkeeping of a frame (which world advances, what is joined), falloff of physics impulses | `SharedEffectWorld.cpp` (200 of them estimated) |
| 85 | Counting of differences, warn once, texts of the statistics | `SpawnableComponentStatistics.cpp` 56-140 |
| 75 | Store and checks of custom nodes | `NativeNodes.cpp` 22-96 |
| 61 | Shapes and velocity of a field source | `FieldComponents.cpp` 40-100 |
| 57 | Byte budget of the GPU programs | `SpawnableRenderGpu.cpp` 387-415, 442-469 |
| 52 | Attributes and life of a point publisher | `PointSourceComponent.cpp` 49-100 |
| 48 | "Send a spline only when it changed", layout of a point | `SpawnableComponentPointSetCurves.cpp` 75-122 |
| 48 | Sizes of the fluid grids to make ready | `FluidPool.cpp` 11-58 |
| 14 | Vertex of a Point Set | `PointSetVertex.h` |

The two larger findings that no step has are not in this table, because they do not move to Core: **the two components and the wrapper layer (2,824 lines)** and **the double ways (1,154 lines)**.

## 5. What can go, and what only development needs

**Can go without replacement (284 lines).** Searched by name in `Plugins/Unreal`, `Examples`, `Tests`, `Tools` and `docs`:

| What | Proof |
| --- | --- |
| `SharedSpriteHostAllowed`, `ReadSharedSpriteCamera`, `SharedSpriteCameraCurrent` and the `PrivateSharedSprite*` fields | Only their definition, their declaration and each other |
| `ReadCpuParticleTiming`, `ReadCpuFieldBatch` | Only definition and declaration; the second is also named in `world-layers.md` |
| `PrepareMixedGpu`, `StageGpuFrame`, public `IssueGpuFrame`, `bMixedGpuOnly` | The one caller is `LiberaMixedGpuSceneTests.cpp`, which goes with them |
| Branch `transformChanged` in `SpawnableRenderState.cpp` 343-392 | The transform it compares is set to identity in every place that writes it |

These functions are in a public class. A game could call one from C++, which a search in this repository cannot see.

**Only development needs it (1,739 lines):** live game session and its endpoint, asset override, editor connection component, debug drawing, draw boxes, the debugger inside the component, times of the hand-off, the CPU profiler, functions that only tests call.
The editor connection and the endpoint are public components. If they change module, a saved Blueprint that has one needs a redirect.

**Needs a decision, not a proof:** a GPU effect that plays without a package (`EffectGpuPlayback.cpp` and branches, 111 lines here) is a second way to play. It is documented and the importer uses it, so it is not dead.

## 6. The same in Unity and Godot?

Samples: **16 files, 9 in Unity and 7 in Godot.** I read larger parts of 5 of them and searched the other 11 for the pattern. No line counts follow from this.

| Finding | Unity | Godot |
| --- | --- | --- |
| Two components for one effect | No: one partial class | No: one node. A separate `LiberaFxDebugPlayer` (`DebugPlayback.h`, 923 lines) is in the plugin and in `USAGE.txt`; I did not read it |
| Checks written again in each control function | Yes: 79 lines with such a check in the component files | Much less: 19 lines in the two player files searched |
| Same evaluation block in sprite, model, metaball, decal | Yes, four times | Yes, three times: sprites and models share one function |
| Two ways for CPU sprites and models | Yes | Yes |
| Copies of descriptions | Yes: `LiberaFxPrepared*` classes and 398 lines that read them | Seen for CPU draws, not followed further |
| Live game session and asset override in the runtime | Yes: 399 and 260 lines; part of the override is behind a development guard | Yes. The release library leaves out only the preview connection |
| The unused "mixed" path | No | No |

So F5 and F6 pay in all three engines. The merge of components is for Unreal alone. The wrapper layer is for Unreal and Unity.

## 7. What size can be reached

| Unreal, this module | Lines (estimate) |
| --- | ---: |
| Today | 30,284 |
| After the steps of the plan that touch it (4,740 away) | 25,500 |
| And with the added steps below (3,330 away) | 22,200 |
| And with development code in another module (1,500 moved) | 20,700 |
| And if one executor also replaces engine code of each renderer (up to 800) | 19,900 |

With `LiberaGpuRuntime` as it is today (12,392), the runtime would come to about **32,000 to 33,000** lines. The plan's first goal is 35,300. What the plan takes out of the GPU module comes off as well; I have not read that module and give no number for it.
Do not subtract these numbers from the 35,300: part of what the plan counted is the same code.

## 8. Proposed steps

| Order | Step | Content | Away here (estimate) |
| --- | --- | --- | ---: |
| 1 | **H1 Dead code** | Section 5, first table. Beside E1/E2, before F2 and F4 change the same files | 284 |
| 2 | G5, made larger | All development code of section 5 leaves the runtime, in three engines | 1,500 moved |
| 3 | **H2 One way to the host** | The render state holds the Core host and a scope handle; one guard. Before F2, so that F2 does not write new wrappers | 1,150 |
| 4 | F1, F2, F3, F4 | As planned; check the number of F2 first | 1,980 |
| 5 | **H3 One component** | Unreal only. With G1, which moves the start values and bindings that both components hold today | 700 |
| 6 | F5, made larger | One primitive with two sources of rows, one material maker, one value upload. The CPU way of today goes in this step | 900 + about 730 |
| 7 | F6, G4 | As planned | 1,290 |
| 8 | G1 and G2, made larger | Also section 4: custom nodes, texts of the statistics, byte budget, publishers, field shapes | 570 + 400 |

The table leaves out about 70 lines of the double ways: the GPU effect without a package, which waits for the decision in section 5.

**Decisions for the user**

1. H3 changes what a saved level holds. Is a one-time upgrade of levels and Blueprints accepted?
2. Does a GPU effect without a package stay?
3. Do the editor connection and the live game endpoint leave the runtime, although they are public components?
