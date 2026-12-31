# Why does the plugin need this? The library of Godot

Read at commit `9e7e3a3e10` of `feat/f2-unity-godot-modules`: **47,008 lines in 251 files** of `Plugins/Godot/src` (blank lines and comments included, 128 generated files, two shader includes and GDScript not). It continues [why-unreal.md](why-unreal.md), why-unreal-gpu.md and why-unity.md, with the same classes and rules.
Nothing was built or run. Every file was read except the six test hook files (1,169 lines), which are counted by name and size. The reading copy cut long lines (at 48 characters, the first fluid files at 90); places that a number rests on were opened in full. A script checked that the ranges do not overlap and add up to 47,008.
**The class of a range is a judgement**: 8,837 lines are exact ranges, 80 an estimated share of a file, 38,091 are files, or rests of files, with one main answer. "Away" is an estimate everywhere.

## 1. The answers

| Why the plugin has it | Lines | Share | Away (estimate) |
| --- | ---: | ---: | ---: |
| Only the engine can do it | 16,623 | 35 % | 400 |
| A feature that the small plugin does not have | 3,388 | 7 % | 0 |
| Public surface for games | 4,954 | 11 % | 0 |
| Core could do it, a step has it | 16,807 | 36 % | 8,600 |
| Core could do it, no step has it | 430 | 1 % | 290 |
| Wrappers | 0 | 0 % | 0 |
| Two ways for the same thing | 326 | 1 % | 280 |
| Only development needs it (G5), with 1,169 lines of test hooks | 4,473 | 10 % | 3,000, moved, and the hooks |
| Dead | 7 | 0 % | 7 |
| **Sum** | **47,008** | | **about 9,580 away, 3,000 moved** |

**Godot is the largest because of the engine, not because of copies.** The engine part is twice Unity's (7,730). Godot draws no GPU data of ours by itself, so the library writes its own passes, its own copies into textures and its own shader cache (section 5).

## 2. The steps

| Step | Lines | Away (estimate) | The plan |
| --- | ---: | ---: | ---: |
| F1 | 1,656 | 1,200 | 340 |
| F2 | 692 | **450** (350 to 550) | 1,300 |
| F3 | 1,984 | 1,050 | 920 |
| F4 | 1,110 | 450 | 130 |
| F5 | 4,645 | 2,100 | 1,060 |
| F6 | 2,204 | 1,150 | not estimated |
| F7 | 1,338 | 620 | 700 |
| **F1 to F7** | **13,629** | **7,020** | **4,450 without F6** |
| G1 | 716 | 350 | in section 2.7 |
| G2 | 313 | 170 | |
| G3 | 233 | 160 | |
| G4 | 1,916 | 900 | |
| **G1 to G4** | **3,178** | **1,580** | **3,300** |
| **All** | **16,807** | **8,600** | **7,750** |

**F2 cannot take 1,300 lines away: all of F2 is 692 lines.** They are in `Gpu.cpp` 350, `GpuResources.cpp` 150, `GpuFrameInputs.cpp` 121 and `GpuInternal.h` 71. As in the other two engines the files are shared with F1 and F4.

## 3. What was found in Unreal: is it here too?

| Finding | Here? | Lines | Where |
| --- | --- | ---: | --- |
| Wrappers around the host | No layer of its own. The public methods carry one guard line each (`wrongThread`, 48 places) and call the host directly. H2 has almost nothing to do here | 0 | `Player*.cpp` |
| Two components | No. One node, `LiberaFxEffect`, and one shared world node. H3 is not needed | 0 | |
| Double ways to draw | In part. CPU sprites have a GPU way and a CPU loop in one function of 586 lines, but **the loop must stay**: the Compatibility renderer has no compute. What is really double: the split by camera, written once for metaballs and once for sprites, and the sending of a Render Target from CPU and GPU rows | 116 | `CpuParticles.cpp` 196-357, 360-945; `CpuRenderTargets.cpp` |
| The ribbon that waits for the GPU | Yes, the same: `submit`, `sync` and a read in the update | 210 | `TopologyCompute.cpp` 147-156, `.h` |
| Copied descriptions | Yes: Core's draw → `Draw` and `CpuParticleDraw`; the package → a payload → `EmitterConfig`. Topology settings are copied twice more on their way back into Core's input | 1,656 | `RenderConfig.cpp` 524, `GpuPayload.cpp` 392, `GpuCreate.cpp` 14-206, `Render.h`, `GpuTopology.*` |
| Read-backs written by hand | Yes: nine classes of callbacks of about 27 lines each, most with their own ring of three. About 240 lines say the same | 1,984 | `GpuPointSets`, `GpuParticleField`, `GpuFieldReadback`, `FluidFieldReadback`, `GpuRows`, `GpuEventSpawn`, `GpuCpuSprites` |
| The same fluid bridge twice | Yes, 2D and 3D: queue, error state, pool, prewarm, about 120 lines the same | in F7 | `Fluid2DBridge.cpp`, `Fluid3DBridge.cpp` |
| Dead code | Almost none: `lod_views::lastBand`, `RibbonRenderer::buildsMesh()` | 7 | `LodViews.cpp` 432-436, `.h` 101, `Ribbon.h` 40 |
| Development code | Yes, and more than elsewhere | 4,473 | `Live/` 2,096, of it `DebugPlayback.h` 891; test hooks 1,169; draw boxes 293; statistics in `Render.cpp` 175; test methods in the public node 109 |

Dead code was looked for by the names of functions in the headers that occur once or twice in all of `Plugins/Godot`. A name shared with a used function would not be found that way.

## 4. The ten largest pieces

| # | Piece | Lines | Away | What takes its place | Danger |
| --- | --- | ---: | ---: | --- | --- |
| 1 | Sprites, order, visibility, upload | 4,645 | 2,100 | F5, with the CPU loop as the second source of rows | High: every picture, on two renderers |
| 2 | Models, ribbons, metaballs, lights, decals, cameras | 2,204 | 1,150 | F6. The variant for each camera is written four times | Middle |
| 3 | Read-backs | 1,984 | 1,050 | F3: one callback class with a tag, one ring | Low |
| 4 | Render Targets, Render Views, procedural plan and life | 1,916 | 900 | G4 | Middle |
| 5 | Copies of descriptions | 1,656 | 1,200 | F1 | Low |
| 6 | Fluids | 1,338 | 620 | F7: one bridge for both | Middle |
| 7 | Work lists, batches, pools | 1,110 | 450 | F4. A batched way and a single way stand side by side | Middle |
| 8 | Start, limits, kept values | 716 | 350 | G1 | Middle |
| 9 | Values of a step | 692 | 450 | F2. `advance` in `Gpu.cpp` is one function of 410 lines | High: births and times |
| 10 | Small things that Core could do and no step has | 430 | 290 | UUID to text and back is written six times, the scope of a container and an instance five times, set and clear of a binding three times each | Low |

## 5. What is only in Godot

| What | Lines | Must it stay? |
| --- | ---: | --- |
| GPU results are copied into textures, because a spatial shader cannot read a storage buffer: particles, sprites, parameters, metaballs, ribbons | spread over `Gpu/` | Yes, but one copy pass could serve all |
| Material values in one global texture with its own allocator | about 650 | Yes |
| Render Targets: own raster passes, and layers with own viewport, camera and a copy of every light | about 1,540 | Yes. The slots and their order are G4 |
| Screen effects, in two public ways: a compositor effect and a rectangle on the canvas | about 1,460 | Yes: public |
| An effect placed in a 2D scene: `ViewPlace*` | about 810 | Yes: public |
| Fake lights: own raster pass | about 815 | Yes |
| Compiled shaders kept in memory and on disk | about 560 | Yes: else each start compiles again |
| Volumes of 3D fluids: own raster pass | about 560 | Yes |
| A layer bit for each camera, for models that differ by camera | about 540 | In part: F6 |
| Scene depth for collision | about 420 | Yes |

**The engine part repeats itself, and no step has that.** Compiling a raster shader and reporting its errors is written in five files, making a pipeline in five, a sampler in 12 places, a texture in 26. One small helper file saves about 400 lines, without danger for the picture.

## 6. The runtime after each stage

The test hooks are compiled only with an option, and the numbers of the other engines leave tests out. So Godot starts here with 47,008 − 1,169 = 45,839.

| | Lines (estimate) |
| --- | ---: |
| Today, without test hooks | **45,839** |
| After the planned steps | **37,200** (the plan: 36,400 from 44,119) |
| After the larger steps (H2 and H3 have nothing to do here) | **36,300** |
| Development code moved out | **33,300** |
| With more of the engine part in one executor (reachable) | **32,400** |

The larger steps here are the double ways 280, the small things for Core 290, the helpers 400 and the dead lines.

**Proposals:** set F2 to 450, F1 to 1,200 and F4 to 450 for Godot. Add the helper file for passes to F4. Move `Live/` early: it is the largest piece that needs no new design.

## 7. The three engines

| Lines of the runtime (estimates but for the first row) | Unreal | Unity | Godot | Sum |
| --- | ---: | ---: | ---: | ---: |
| Today, without tests | 42,676 | 35,978 | 45,839 | 124,493 |
| After the planned steps | 35,300 | 25,200 | 37,200 | 97,700 |
| After H1 to H3 and the larger steps | 31,600 | 23,900 | 36,300 | 91,800 |
| Development code moved out | 29,700 | 22,150 | 33,300 | 85,150 |
| Reachable | 28,900 | 21,500 | 32,400 | 82,800 |

| Lines away by step (estimate / plan) | Unreal | Unity | Godot |
| --- | ---: | ---: | ---: |
| F1 | 1,600 / 200 | 1,500 / 150 | 1,200 / 340 |
| F2 | 980 / 1,900 | 750 / 1,070 | 450 / 1,300 |
| F3 | 790 / 590 | 800 / 940 | 1,050 / 920 |
| F4 | 360 / 70 | 750 / 410 | 450 / 130 |
| F5 | 1,300 / 1,080 | 1,500 / 840 | 2,100 / 1,060 |
| F6 | 1,230 / – | 1,800 / – | 1,150 / – |
| F7 | 250 / 150 | 220 / 310 | 620 / 700 |
| G1 to G4 | 890 / 3,220 | 3,450 / 4,580 | 1,580 / 3,300 |
| **All** | **7,400 / 7,210** | **10,770 / 8,300** | **8,600 / 7,750** |

- **The sum of the plan holds roughly, its division into steps does not.** Without F6, which the plan did not estimate, the sums are 6,170 / 8,970 / 7,450 here and 7,210 / 8,300 / 7,750 there. F2 is too large in the plan by a factor of 1.4 to 2.9, F1 too small by 3.5 to 10.
- The starts here contain development code, which the plan counts apart (2,245 / 1,481 / 1,653). So compare the goals of the plan with care.
- The numbers are not equally sure: the reading copy of Godot was cut shorter (48 characters) than that of Unity (95).
