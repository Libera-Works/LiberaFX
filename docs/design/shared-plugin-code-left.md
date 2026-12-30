# Shared Plugin Code Still Left in Unreal, Unity, and Godot

**Status:** Audit of remaining duplicated code after the 2026-12-28 plan (`docs/design/shared-plugin-code.md`).  
**Scope read:** Largest hand-written GPU, Renderer, and Fields implementation files across `Plugins/Unreal/LiberaRuntimeForUnreal/Source/{LiberaGpuRuntime,LiberaRuntimeForUnreal}`, `Plugins/Unity/Runtime/{Gpu,Renderer,Fields}`, and `Plugins/Godot/src/{Gpu,Renderer,Fields}` (plus `Core/examples/`, `Samples/OwnEngine.CSharp/Program.cs`, `docs/site/custom-engine.md`, and `Core/include/liberafx/` headers to verify Core coverage).

Hand-written lines of the plugins, counted by one script at both commits (`.cpp`, `.h`, `.cs`, `.gd`; blank lines and comments included; no tests, samples or generated files).
The first is the commit of the older inventory, whose own numbers (56,200 / 45,600 / 55,300) were counted in another way.

| Engine | `a40d53eb26`, 2026-12-26 | `0275d44cce`, 2026-12-31 | Difference | Read in this audit |
|---|---:|---:|---:|---:|
| Unreal | 53,556 | 52,782 | -774 | 14,051 (GPU + Render `.cpp`/key `.h`) |
| Unity | 43,021 | 40,962 | -2,059 | 10,353 (Gpu + Fields + major Renderer `.cs`) |
| Godot | 54,560 | 50,153 | -4,407 | 14,975 (Gpu + Fields + major Renderer `.cpp`) |

**How sure the numbers are.** The sizes of the files and all sums were checked by a script. The split of a file into SAME, ENGINE and CHECK is a judgement made while reading, not a count, and so are the lines that go away.

---

## 1. Inventory of the GPU Part and the Renderers

Every file listed in Rows 1–13 was read in full (`read`), line numbers taken directly from the file viewer (blank lines and comments included; tests and generated files excluded). Counts per row satisfy `SAME + ENGINE + CHECK = Lines`. Remaining unread headers and smaller helper files are listed honestly in Row 14 as `not looked at`.

**Classification rules:**
- **SAME**: Decisions, calculations, tables, hashing, budgets, ring state machines, projection/transform math, or struct packing written in all three engines that need no engine API.
- **ENGINE**: Calls to the engine's own graphics, scene, asset, thread, or UI/component APIs and types (`FRDGBuilder`, `RenderingDevice`, `RenderingServer`, `ComputeBuffer`, `CommandBuffer`, `MaterialPropertyBlock`, etc.).
- **CHECK**: Test hooks, parity harnesses, statistics counters, debug captures, and development diagnostics (`#if !UE_BUILD_SHIPPING`, `#ifdef LIBERAFX_GODOT_TEST_HOOKS`, diagnostic readback methods).

### 1.1 Per-Responsibility Breakdown Table

| # | Responsibility | Unreal files & lines (`LiberaGpuRuntime`, `LiberaRuntimeForUnreal/Render`) | Unreal `SAME / ENGINE / CHECK` | Unity files & lines (`Runtime/Gpu`, `Runtime/Renderer`, `Runtime/Fields`) | Unity `SAME / ENGINE / CHECK` | Godot files & lines (`src/Gpu`, `src/Renderer`, `src/Fields`) | Godot `SAME / ENGINE / CHECK` | Total `SAME` |
|---:|---|---|---:|---|---:|---|---:|---:|
| 1 | **GPU particle runtime, emissions, RenderView/Projection & state** | `LiberaGpuEffectRuntime.cpp` (1,339), `LiberaGpuParticleDispatch.cpp` (395), `LiberaGpuState.h` (417), `LiberaGpuState.cpp` (188) = **2,339** | **820 / 1,330 / 189** *(read)* | `LiberaGpuParticleRuntime.cs` (814), `LiberaGpuParticleResources.cs` (188), `LiberaGpuParticleRuntime.Fields.cs` (40), `LiberaGpuParticleRuntime.Stages.cs` (40) = **1,082** | **445 / 559 / 78** *(read)* | `LiberaFxGodotGpu.cpp` (967), `LiberaFxGodotGpuResources.cpp` (802), `LiberaFxGodotGpuFrameInputs.cpp` (208) = **1,977** | **795 / 997 / 185** *(read)* | **2,060** |
| 2 | **Render scope lifecycle, spawnable orchestration & CPU/GPU frame sync** | `LiberaSpawnableRenderState.cpp` (599), `LiberaSpawnableRenderUpdate.cpp` (619), `LiberaSpawnableRenderSpawn.cpp` (353), `LiberaSpawnableRenderGpu.cpp` (870), `LiberaSpawnableRenderDraws.cpp` (304) = **2,745** | **1,410 / 1,190 / 145** *(read)* | `LiberaFxRenderScope.cs` (913), `LiberaFxRenderSubmission.cs` (802) = **1,715** | **790 / 810 / 115** *(read)* | `LiberaFxGodotRender.cpp` (682), `LiberaFxGodotRenderConfig.cpp` (523), `LiberaFxGodotRenderScopes.cpp` (172), `LiberaFxGodotRenderSubmission.cpp` (203) = **1,580** | **740 / 735 / 105** *(read)* | **2,940** |
| 3 | **CPU particles (Sprites/Models), Sprite-on-GPU chain & GPU instances** | `LiberaSpawnableRenderCpuSprites.cpp` (831), `LiberaSpawnableRenderCpuModels.cpp` (391), `LiberaSpawnableRenderCpuModelsGpu.cpp` (255), `LiberaGpuCpuSprites.cpp` (420), `LiberaGpuCpuSpriteBounds.cpp` (58), `LiberaGpuModelRenderer.cpp` (585) = **2,540** | **985 / 1,430 / 125** *(read)* | `LiberaFxCpuParticleRenderInstance.cs` (560), `LiberaFxCpuSpriteGpu.cs` (546), `LiberaGpuParticleRuntime.Sprite.cs` (251), `LiberaGpuParticleRuntime.Model.cs` (317) = **1,674** | **745 / 814 / 115** *(read)* | `LiberaFxGodotCpuParticles.cpp` (1,043), `LiberaFxGodotCpuSpritesGpu.cpp` (477), `LiberaFxGodotGpuCpuSprites.cpp` (461), `LiberaFxGodotGpuInstances.cpp` (70), `LiberaFxGodotGpuLive.cpp` (232) = **2,283** | **945 / 1,163 / 175** *(read)* | **2,675** |
| 4 | **Fluid 2D & Fluid 3D instances, bridges, grid pools & readback** | `LiberaGpuFluid3D.cpp` (291), `LiberaGpuFluidPool.cpp` (141), `LiberaGpuFluidFieldReadback.cpp` (116) = **548** | **198 / 325 / 25** *(read)* | `LiberaFluid2DInstance.cs` (352), `LiberaFluid3DInstance.cs` (339), `LiberaFluidGridPool.cs` (193) = **884** | **369 / 490 / 25** *(read)* | `LiberaFxGodotFluid2D.cpp` (880), `LiberaFxGodotFluid2DBridge.cpp` (475), `LiberaFxGodotFluid3D.cpp` (514), `LiberaFxGodotFluid3DBridge.cpp` (393) = **2,262** | **842 / 1,225 / 195** *(read)* | **1,409** |
| 5 | **GPU Constraints, Particle Blend, Sort, Point Sets & Field readbacks** | `LiberaGpuConstraints.cpp` (117), `LiberaGpuParticleBlend.cpp` (139), `LiberaGpuParticleSort.cpp` (41), `LiberaGpuPointSetPublish.cpp` (151), `LiberaGpuFieldReadback.cpp` (97), `LiberaGpuParticleFieldReadback.cpp` (90) = **635** | **295 / 274 / 66** *(read)* | `LiberaGpuParticleRuntime.Constraints.cs` (53), `LiberaGpuParticleRuntime.Blend.cs` (140), `LiberaGpuParticleRuntime.Sort.cs` (35), `LiberaGpuParticleRuntime.PointSets.cs` (127), `LiberaGpuPointSetPublish.cs` (176), `LiberaGpuFieldReadback.cs` (171) = **702** | **368 / 270 / 64** *(read)* | `LiberaFxGodotGpuConstraints.cpp` (188), `LiberaFxGodotGpuBlend.cpp` (42), `LiberaFxGodotGpuSort.cpp` (193), `LiberaFxGodotGpuPointSets.cpp` (339), `LiberaFxGodotGpuParticleField.cpp` (223) = **985** | **452 / 430 / 103** *(read)* | **1,115** |
| 6 | **GPU Topologies & CPU Ribbons** | `LiberaGpuTopology.cpp` (267), `LiberaRibbonRenderer.cpp` (386) = **653** | **248 / 393 / 12** *(read)* | `LiberaGpuTopology.cs` (468), `LiberaFxRibbon.cs` (502) = **970** | **418 / 500 / 52** *(read)* | `LiberaFxGodotGpuTopology.cpp` (508), `LiberaFxGodotRibbon.cpp` (500) = **1,008** | **410 / 580 / 18** *(read)* | **1,076** |
| 7 | **Scene lighting (Fake/Engine Lights), Decals & Metaballs** | `LiberaFakeLights.cpp` (435), `LiberaGpuMetaballRenderer.cpp` (214) = **649** | **218 / 395 / 36** *(read)* | `LiberaFxFakeLights.cs` (328), `LiberaGpuParticleRuntime.Decal.cs` (99), `LiberaGpuParticleRuntime.Light.cs` (165), `LiberaGpuParticleRuntime.Metaball.cs` (75), `LiberaGpuMetaballSurface.cs` (203) = **870** | **362 / 430 / 78** *(read)* | `LiberaFxGodotFakeLights.cpp` (253), `LiberaFxGodotGpuDecals.cpp` (127), `LiberaFxGodotGpuLights.cpp` (123), `LiberaFxGodotGpuRows.cpp` (91) = **594** | **270 / 310 / 14** *(read)* | **850** |
| 8 | **CPU sprite draw batching** | `LiberaCpuSpriteBatches.cpp` (669) = **669** | **295 / 329 / 45** *(read)* | `LiberaFxCpuSpriteBatches.cs` (470) = **470** | **232 / 210 / 28** *(read)* | `LiberaFxGodotCpuSpriteBatches.cpp` (673) = **673** | **308 / 300 / 65** *(read)* | **835** |
| 9 | **GPU payload reading & asset/program translation** | `LiberaGpuEffectAsset.cpp` (399) = **399** | **245 / 154 / 0** *(read)* | `LiberaGpuMetadata.cs` (230) = **230** | **182 / 40 / 8** *(read)* | `LiberaFxGodotGpuPayload.cpp` (378), `LiberaFxGodotGpuCreate.cpp` (288) = **666** | **394 / 240 / 32** *(read)* | **821** |
| 10 | **`GpuWork` executors & world-batch pooling** | `LiberaGpuWork.cpp` (235), `LiberaGpuPool.cpp` (131), `LiberaGpuBatchDispatch.cpp` (123), `LiberaGpuStages.cpp` (24) = **513** | **95 / 386 / 32** *(read)* | `LiberaGpuWork.cs` (940), `LiberaGpuPool.cs` (424), `LiberaGpuParticleRuntime.Pool.cs` (83) = **1,447** | **485 / 890 / 72** *(read)* | `LiberaFxGodotGpuWork.cpp` (449), `LiberaFxGodotGpuPool.cpp` (193), `LiberaFxGodotGpuWorldBatch.cpp` (210), `LiberaFxGodotGpuBatch.cpp` (89) = **941** | **165 / 730 / 46** *(read)* | **745** |
| 11 | **Per-camera view groups, LOD fade bands & visibility skip** | `LiberaLodViews.cpp` (231) = **231** | **95 / 136 / 0** *(read)* | `LiberaFxLodViews.cs` (144), `LiberaFxLodViews.Cameras.cs` (165) = **309** | **147 / 150 / 12** *(read)* | `LiberaFxGodotLodViews.cpp` (438), `LiberaFxGodotGpuVisibility.cpp` (95), `LiberaFxGodotGpuViews.cpp` (331) = **864** | **372 / 460 / 32** *(read)* | **614** |
| 12 | **Post-process & Render Target slot passes** | `LiberaPostProcess.cpp` (128), `LiberaPostProcessViewExtension.cpp` (72), `LiberaNativeRenderTargets.cpp` (117), `LiberaGpuRenderTargets.cpp` (279), `LiberaGpuRenderTargetMeshes.cpp` (259) = **855** | **248 / 585 / 22** *(read)* | Unity PostProcess / RenderTarget files | `not looked at` | `LiberaFxGodotPostProcess.cpp` (67), `LiberaFxGodotRenderTargetPass.cpp` (478) = **545** | **165 / 380 / 0** *(read)* | *n/a* |
| 13 | **Native primitives, preview draw-box & test/verification hooks (read subset)** | `LiberaNativeRenderPrimitives.cpp` (591), `LiberaGpuEffectRuntimeVerification.cpp` (684) = **1,275** | **45 / 526 / 704** *(read)* | Unity verification / model / decal helpers | `not looked at` | `LiberaFxGodotGpuDrawBox.cpp` (216), `LiberaFxGodotGpuTestHooks.cpp` (325), `LiberaFxGodotGpuStatistics.cpp` (56) = **597** | **65 / 115 / 417** *(read)* | *n/a* |
| **Subtotal (read)** | | **14,051** | **5,197 / 7,453 / 1,401** | **10,353** | **4,543 / 5,163 / 647** | **14,975** | **5,923 / 7,665 / 1,387** | **15,140** (Rows 1–11) / **15,663** (all read) |
| 14 | **Remaining GPU / Renderer / Fields files not inspected** | Remaining `.h` headers (beyond `LiberaGpuState.h`), small render helpers (render views/tokens, bounds, camera projection, scene colour, procedural helpers, CPU decals/lights/metaballs, Fluid2D helpers) | `not looked at` | Remaining `Runtime/Renderer/` (models, decals, post-process, render targets, bounds, draw order, shared materials, procedural), `Runtime/Gpu/` helpers (fluid readbacks, shader modules, constraints helper) | `not looked at` | Remaining `Plugins/Godot/CMakeLists.txt` files in `src/Gpu/` (`Programs`, `ModelInputs`, `SceneDepth`, `PostProcessViews/Controller`, `Screen*`, `RenderTargetLayerPass`, `GpuRenderTargets`, `ShaderCache`, `ComputeFiles`, `ProjectShader`, `EventSpawn`, `GpuDrawOrder`, `GpuSprites`, `GpuCpuSpritesApi`, `Words`, `TopologyViews`, `TopologySurface`, `Metaball`), `src/Renderer/` (`Renderables`, `CpuDecals/Lights/Metaball`, `Sprites`, `RenderViews`, `Viewports`, `RenderTarget*`, `Bounds`, `DrawOrder`, `SharedMaterials`, `MaterialParameters*`, `DrawVisibility`, `DecalBox`, `RibbonViews`, `TopologyCompute`, `LodFadeMaterial`, `RibbonMaterial`), `src/Fields/LiberaFxGodotFieldNodes.cpp` | `not looked at` | *not summed* |

> **What Row 1–13 Totals Say:** Across the **39,379 lines read** in the largest GPU, Renderer, and Fields files, **15,663 lines (39.8%) are `SAME`** — logic that needs nothing of Unreal, Unity, or Godot (`37.0%` of read Unreal lines, `43.9%` of read Unity lines, `39.6%` of read Godot lines). Note that outside `Gpu`, `Renderer`, and `Fields`, additional hand-written duplication exists (e.g., Unity's `Plugins/Unity/Runtime/Interop/LiberaFxNative.cs` is 1,269 lines even after generating `LiberaNative.generated.cs`, alongside Player/Live/PointSet folders not audited here).

---

## 2. Top Ten Rows by `SAME` Lines

Ordered strictly by `Total SAME` descending across Rows 1–11 (all read in all three engines).

### Rank 1 (Row 2): Render scope lifecycle, spawnable orchestration & CPU/GPU frame sync (`2,940` `SAME` lines)
- **The same decision:**
  - Watching fixed-step nodes, stepping burst trigger counters (`floor(val) - last`), advancing `EmitterDelta`, reading GPU `Owner Discontinuity` (6 rows of 4) and `birthSpread` rows, reading `Draw Matrix` rows, checking the 4,096 active renderer cap and `fitsEffectMemory` budget, walking `stepOrder` across Fluid 2D/3D runtimes, resolving `AncestorProducers` generated textures, checking `gpuParticles` vs `mayShareBatch`, and matching model material pin uniforms & unread parameter notes.
  - **Unreal:** `LiberaSpawnableRenderState.cpp` (`Prepare`, `PrepareMixedGpu`), `LiberaSpawnableRenderUpdate.cpp` (`StageUpdate`), `LiberaSpawnableRenderSpawn.cpp` (`Spawn`, `FindAncestorProducer`, `SpawnCpuBatch`), `LiberaSpawnableRenderGpu.cpp` (`ReadGpu`, `ReadGpuEffectValues`, `ReadGpuDrawTransform`, `IssueGpuFrame`), `LiberaSpawnableRenderDraws.cpp` (`ReadDraws`, `ReadModelMaterials`).
  - **Unity:** `LiberaFxRenderScope.cs` (`CreatePending`, `Initialize`, `HoldStopped`, `Update`, `Apply`, `RefreshGpuEmissionWindow`, `StepFixed`, `ReadBurst`, `SpreadBirths`, `ReadDrawTransform`), `LiberaFxRenderSubmission.cs` (`BuildPostponed`, `DrawForCamera`, `CreateParameters`).
  - **Godot:** `LiberaFxGodotRender.cpp` (`attach`, `updateValues`), `LiberaFxGodotRenderConfig.cpp` (`readDraws`, `readCpuSprite`, `readCpuModel`, `readModelMaterials`, `readRibbon`), `LiberaFxGodotRenderScopes.cpp` (`makeScope`, `updateScope`), `LiberaFxGodotRenderSubmission.cpp` (`synchronizeCpuScope`).
- **What Core would have to say instead:** Extend `Player`/`Stage` and `LbFrameInputs` so Core owns GPU scope admission (`fitsEffectMemory`), emitter `stepOrder` + fixed-step/burst/discontinuity/delta packing directly into a single `FieldMappings` block per GPU system per step, and resolves ancestor Fluid producers & material-parameter read checks at load time rather than in three copies of `readDraws` / `Spawn` (`LiberaSpawnableRenderUpdate.cpp`, `LiberaSpawnableRenderGpu.cpp`, `LiberaFxRenderScope.cs`, `LiberaFxGodotGpuFrameInputs.cpp`).
- **Lines away (Unreal / Unity / Godot):** ~1,200 / ~680 / ~620 (residual ~200 / ~110 / ~120 for C ABI translation and error string conversion).
- **Lines Core gains:** ~600–850 C++ lines in `Player` / `LbFrameInputs` / `LbDrawDescription`.
- **Danger:** Medium–high. Fixed-step value watching, discontinuity ordering, and Fluid `stepOrder` interleaving are tightly coupled to each engine's game-thread vs render-thread frame split.
- **Runs each frame (speed):** Yes (`StageUpdate` / `Update` / `advance` on every tick); moving burst, delta, and `FieldMappings` math to one C++ pass per scope avoids repeated virtual/PInvoke round-trips (`rootValue`/`childValue`/`fixedStepValue` called per matrix row per card).

### Rank 2 (Row 3): CPU particles, Sprite-on-GPU chain & GPU Sprite/Model instance building (`2,675` `SAME` lines)
- **The same decision:**
  - Packing `LiberaFxCpuSpriteSegment` (`10 float4` per batch member: view rows, draw rows, effect offset, sizeScale, qualityTier, finish, time), FNV-1a `ChainKey`/`HashChain` computation, 256-particle chunked read/eval loops, `RenderView`/`RenderProjection` scaling, `LiberaGpuInstanceRows` + sprite channel math (`uv`, `nextUv`, `blend`, `phase`, normalized age, `random01`), `ReachMargin` (`1.25 * max(latest, previous)`), 512 MiB `renderRegisters` cap check, and CPU/GPU model mirror determinant splitting (`axisX . (axisY x axisZ) < 0`).
  - **Unreal:** `LiberaSpawnableRenderCpuSprites.cpp` (`ReadRenderGraphView`, `PackCpuSprite`, `UpdateCpuSprite`, `UpdateCpuSpriteOnGpu`), `LiberaSpawnableRenderCpuModels.cpp` (`UpdateCpuModel`), `LiberaSpawnableRenderCpuModelsGpu.cpp` (`MakeCpuGpuFrame`, `UpdateCpuModelOnGpu`), `LiberaGpuCpuSprites.cpp` (`HashChain`, `LiberaGpuCpuSpriteSegment`, `ReachMargin`), `LiberaGpuCpuSpriteBounds.cpp` (`Update`), `LiberaGpuModelRenderer.cpp` (`WriteModelInstances`).
  - **Unity:** `LiberaFxCpuParticleRenderInstance.cs`, `LiberaFxCpuSpriteGpu.cs` (`ChainKey`, `Reserve`, `Draw`, `DrawBatch`, `WriteInstances`, `ReachMargin`), `LiberaGpuParticleRuntime.Sprite.cs` (`ConfigureSprite`, `AddSprites`), `LiberaGpuParticleRuntime.Model.cs` (`AddModel`, `RefreshProceduralModel`).
  - **Godot:** `LiberaFxGodotCpuParticles.cpp` (`updateCpuParticleDraw`, `writeMaterialParameters`), `LiberaFxGodotCpuSpritesGpu.cpp` (`updateCpuSpriteOnGpu`), `LiberaFxGodotGpuCpuSprites.cpp` (`State::record`, `State::recordModel`, `State::recordReach`), `LiberaFxGodotGpuInstances.cpp` (`spriteInstanceRows`, `reserveGraph`), `LiberaFxGodotGpuLive.cpp` (`decideLive`, `recordLiveOrder`).
- **What Core would have to say instead:** Move `ChainKey` hashing, `10-float4` segment serialization, `ReachMargin` tracker (`1.25x` rolling max over 2 samples, plus `ReachInput` builder), part-major channel fill (`libera_cpu_sprite_channels`), and `GpuWork` chain composition (`RenderGraph + Sort + Instances + Parameters` as one combined builder helper in `LbGpuWork.h`) into Core (`LbCpuSpriteGpu.h`).
- **Lines away (Unreal / Unity / Godot):** ~850 / ~650 / ~820.
- **Lines Core gains:** ~400–550 lines in `LbCpuSpriteGpu` / `LbGpuWork`.
- **Danger:** Low–medium. Math is self-contained; only `ChainKey` differs slightly where engines fold in material shader/blend identity.
- **Runs each frame (speed):** Yes, hottest draw-side path for CPU particles. Replacing N per-particle calls and redundant segment packing in C#/C++ with one Core buffer fill saves CPU time and removes divergence between engines' parity tests.

### Rank 3 (Row 1): GPU particle runtime lifecycle, emissions, RenderView/Projection & state (`2,060` `SAME` lines)
- **The same decision:**
  - Computing emission windows, ring-cursor spawn ranges (`StepBirths`), `HoldStopped` / `ResetEffect` buffer-clear rules, camera-to-effect `RenderView` (16 floats, Right/Up/Forward/Position with `-z` engine flip) and `RenderProjection` (`scaledProjection`, ortho height normalization, default projection), memory cap checks (256/512 MiB `renderRegisters`, `1,000,000` capacity), `FieldMappings` slot offset math (`DiscontinuityRow`, `EmitterDeltaRow`, `BirthRow`), and `WorldField` header/tail offsets.
  - **Unreal:** `LiberaGpuEffectRuntime.cpp` (`SetDrawTransform`, `ResetEffect`, `HoldStopped`, `Tick`), `LiberaGpuParticleDispatch.cpp` (`LiberaGpuParticleStep`, `PrepareSimulationInputs`), `LiberaGpuState.cpp` (`RenderView`).
  - **Unity:** `LiberaGpuParticleRuntime.cs` (`Configure`, `StepBirths`, `StepInternal`, `RenderView`, `RenderProjection`, `AddRenderGraph`, `HoldStopped`), `LiberaGpuParticleRuntime.Fields.cs` (`UploadFieldMappings`).
  - **Godot:** `LiberaFxGodotGpu.cpp` (`attachEmitter`, `advance`, `advanceFrame`), `LiberaFxGodotGpuResources.cpp` (`setupEmitter`, `updateFieldMappings`, `prepareParticleStep`, `stepInput`), `LiberaFxGodotGpuFrameInputs.cpp` (`readFrameInputs`, `writeEffectValues`, `cameraView`, `updateRenderView`).
- **What Core would have to say instead:** Give Core a pure GPU emitter state struct (`LbGpuEmitterState`) that computes `StepBirths`, `EmitterDelta`, `FieldMappings` bytes, `RenderView`/`RenderProjection` matrices, and step-action flags (`clear`, `spawn`, `update`, `hold`) in one call, handing the plugin ready-to-upload `ParticleStepInput` + `fieldMappings` bytes.
- **Lines away (Unreal / Unity / Godot):** ~700 / ~390 / ~680.
- **Lines Core gains:** ~450–600 lines.
- **Danger:** Medium. Render-thread vs game-thread ownership differs (Unreal copies state to `FLiberaGpuState` on render thread; Unity runs on main thread; Godot runs state on main thread and records via task queue). `LbGpuEmitterState` must remain caller-owned or double-buffered.
- **Runs each frame (speed):** Yes (every simulation step and every frame per emitter). Fast pure math; centralizing avoids `Host` -> plugin -> `Host` ping-ponging.

### Rank 4 (Row 4): Fluid 2D & Fluid 3D instances, bridges, grid pools & readback (`1,409` `SAME` lines)
- **The same decision:**
  - `FluidGridKey` sizing/refusal (`144 B/cell` 2D, `9*16*cells + lightBytes` 3D), `EffectMemory` reservation & `fluidMemoryMiB` drop warning once, domain-to-effect singularity guard (`abs(det) < 1e-12`), shallow-water `128x128` grid mesh generation (`vertices`, `uv`, `indices`), `stepOrder` scheduling, `fluid2DNeedsStep`, `updateFluid3DLight`, `Copies.begin`/`arrived`/`fluidGridMade`/`world_field_pack::place`, and initial zero-delta `stepOnRenderThread` warm-up.
  - **Unreal:** `LiberaGpuFluid3D.cpp` (`FLiberaGpuFluid3D::Dispatch`, `Stop`, `AddPasses`), `LiberaGpuFluidPool.cpp` (`AcquireLiberaFluidGrid`, `LiberaPrewarmFluidGrids`), `LiberaGpuFluidFieldReadback.cpp` (`BeginGrid`, `GridMade`, `AddLiberaGpuWorldFieldWords`).
  - **Unity:** `LiberaFluid2DInstance.cs` (`Step`, `Run`, `PlaceDomain`, `BuildShallowSurface`, `SourceMapIsWhole`), `LiberaFluid3DInstance.cs` (`Run`, `SetWorldFieldData`), `LiberaFluidGridPool.cs` (`Acquire`, `Release`, `Prewarm`).
  - **Godot:** `LiberaFxGodotFluid2D.cpp` (`createState`, `advance`, `attachState` shallow mesh loop), `LiberaFxGodotFluid2DBridge.cpp` (`allocateOnRenderThread`, `stepOnRenderThread`), `LiberaFxGodotFluid3D.cpp` (`createState`, `updateLight`, `placement`, `advance`), `LiberaFxGodotFluid3DBridge.cpp` (`stepOnRenderThread`, `stopOnRenderThread`).
- **What Core would have to say instead:** Move the Fluid 2D/3D step-plan & shallow-mesh index/vertex generator, `EffectMemory` refusal + warning deduplication, and domain-to-effect placement/light state machine into `Core/include/liberafx/engine/Fields/` alongside `LbFluidGridPool.h` so plugins only implement `allocateGrid`, `stepGpuWork`, and raster volume/quad draws. (Do **not** move the volume raymarch or shallow surface shaders out — `§3.5`).
- **Lines away (Unreal / Unity / Godot):** ~150 / ~310 / ~700.
- **Lines Core gains:** ~350–450 lines.
- **Danger:** Medium. Fluid 2D in Unreal currently shares `LiberaGpuState.cpp` / `LiberaGpuEffectRuntime.cpp`, whereas Unity and Godot separate Fluid 2D/3D bridges; unifying the Core controller benefits Unity and Godot immediately and cleans up Unreal's `LiberaGpuState`.
- **Runs each frame (speed):** Yes (once per active fluid domain per step).

### Rank 5 (Row 5): GPU Constraints, Particle Blend, Sort, Point Sets & Field readbacks (`1,115` `SAME` lines)
- **The same decision:**
  - Packing `ConstraintSettings`/`Step` fields and iterating constraints (`constraint > 0` link pass), 3-slot async readback ring state (`pending`/`forgotten`/`run` epoch/skip-when-busy), decoding 10-bit quantized cell centroids in World Field readback (`(key >> 10*axis & 1023) - 512 + ...`), encoding stopped empty Point Set region headers (`Stop()`), `kLbGpuTailWord` (word 27) split in `WorldField` upload, `particleFieldSourceId` `"PFLD"` FNV-1a hash, `0 <= alpha < 1` blend fallback copy, and copying `SortInput` fields into `gpu_work::Builder`.
  - **Unreal:** `LiberaGpuConstraints.cpp` (`FLiberaGpuConstraintWork`), `LiberaGpuParticleBlend.cpp` (`BlendRender`, `MixParticles`), `LiberaGpuParticleSort.cpp` (`AddLiberaGpuParticleSort`), `LiberaGpuPointSetPublish.cpp` (`AddSnapshotPasses`, `Stop`, `AddLiberaGpuWorldFieldUpload`), `LiberaGpuFieldReadback.cpp` (`Decode`, `BeginStep`), `LiberaGpuParticleFieldReadback.cpp` (`AddPasses`).
  - **Unity:** `LiberaGpuParticleRuntime.Constraints.cs` (`RunConstraints`), `LiberaGpuParticleRuntime.Blend.cs` (`BlendRender`), `LiberaGpuParticleRuntime.Sort.cs` (`AddSort`), `LiberaGpuParticleRuntime.PointSets.cs` (`ConfigurePointSetPublishes`, `SnapshotPointSets`, `StopPointSets`), `LiberaGpuPointSetPublish.cs` (`Stop`, `RequestReadback`), `LiberaGpuFieldReadback.cs` (`Received`, `Begin`).
  - **Godot:** `LiberaFxGodotGpuConstraints.cpp` (`Pass`, `recordConstraintLinks`), `LiberaFxGodotGpuBlend.cpp` (`recordRenderBlend`), `LiberaFxGodotGpuSort.cpp` (`recordParticleSort`), `LiberaFxGodotGpuPointSets.cpp` (`setupPointSetPublishes`, `recordPointSetPublishes`, `handOffPointSets`), `LiberaFxGodotGpuParticleField.cpp` (`recordParticleFields`, `ParticleFieldHandOff::handOff`, `particleFieldSourceId`).
- **What Core would have to say instead:** Add a tiny reusable `LbReadbackRing<3>` utility + `world_field::decodeCells()` (replacing 3 copies of the 10-bit fixed-point decoder in `Decode` / `Received`) + `gpu_point_set::emptyHeader()` (so plugins don't hand-write `newest[3..5]`) + `LbFieldSourceIds` in Core.
- **Lines away (Unreal / Unity / Godot):** ~240 / ~300 / ~370.
- **Lines Core gains:** ~220–300 lines.
- **Danger:** Low. Pure math and state flags; thread-safe if callers supply their own mutex/thread affinity for callback delivery.
- **Runs each frame (speed):** Yes (`AddSnapshotPasses`, `BlendRender`, `RunConstraints` run per frame/step).

### Rank 6 (Row 6): GPU Topologies & CPU Ribbons (`1,076` `SAME` lines)
- **The same decision:**
  - Duplicating `BuiltCapacity` and `CurvePieces` rules, `512 MiB` Custom Topology register budget check, `TopologyInput` field packing, `Stage` `Step`/`Frame`/`All` partial-clear rules (`counterWords * 4` vs `8` bytes), `Direct` vs system `DrawMatrix` multiplication (`PointsToEffect`), `SurfaceEdges` header packing into `PointRows` (`Born >> 16`, `Born & 0xffff`), and `RibbonAdapter` `stripBuild` / `readStrip` / `StripRequest` visibility gate loop.
  - **Unreal:** `LiberaGpuTopology.cpp` (`TopologyInputOf`, `AddLiberaGpuTopologyBuildPasses`), `LiberaRibbonRenderer.cpp` (`Prepare`, `UpdateGroups`, `Update`, `Upload`).
  - **Unity:** `LiberaGpuTopology.cs` (`LiberaGpuTopologyDrawPayload::BuiltCapacity`, `Build`, `Settings`, `Allocate`), `LiberaFxRibbon.cs` (`LiberaFxRibbonRenderer`, `Fill`).
  - **Godot:** `LiberaFxGodotGpuTopology.cpp` (`topologyInput`, `setupTopologies`, `recordTopologies`), `LiberaFxGodotRibbon.cpp` (`RibbonRenderer::update`, `updateSurface`).
- **What Core would have to say instead:** Expose `liberafx::gpu_payload::TopologyDraw::builtCapacity` / `curvePieces` directly through the C ABI (`NativeDescriptions`) so Unity doesn't duplicate the formula, add `surfaceRowHeader()` to `LbGpuPointSetSource.h`, and wrap `TopologyStep` buffer/clear decisions alongside `addTopology` in Core.
- **Lines away (Unreal / Unity / Godot):** ~210 / ~350 / ~340.
- **Lines Core gains:** ~180–240 lines.
- **Danger:** Low.
- **Runs each frame (speed):** Yes, once per active topology/ribbon per step/frame.

### Rank 7 (Row 7): Scene lighting (Fake & Engine Lights), Decals & Metaballs (`850` `SAME` lines)
- **The same decision:**
  - Fake light 120-frame idle camera eviction (`kLbFakeLightForgetFrames` / `IdleFrames = 120`), calling `fakeLightStep`/`Room`/`Notice`/`Constants` and computing unprojection coefficients, GPU Decal/Light 3-slot async readback rings (`DecalReadbackRing = 3`, `ticket` staleness, `PlaceDecals`/`PlaceLights`), `cos(maxAngle)` decal normal fade clamping (`< 90°`), and `Metaball` `clamp(maxGridResolution, 8, 96)` + `GpuVertexBudget` + `addMetaballs` packing.
  - **Unreal:** `LiberaFakeLights.cpp` (`CollectFakeLights`, `NextStep`, `DrawFakeLights`), `LiberaGpuMetaballRenderer.cpp` (`GetMetaballMaxVertices`, `WriteMetaballSurface`).
  - **Unity:** `LiberaFxFakeLights.cs` (`Prepare`, `Record`, `Collect`), `LiberaGpuParticleRuntime.Decal.cs` (`StepDecals`, `PlaceDecals`), `LiberaGpuParticleRuntime.Light.cs` (`StepLights`, `PlaceLights`), `LiberaGpuParticleRuntime.Metaball.cs` (`DrawMetaball`), `LiberaGpuMetaballSurface.cs` (`Build`).
  - **Godot:** `LiberaFxGodotFakeLights.cpp` (`collect`, `used`, `findCameras`), `LiberaFxGodotGpuDecals.cpp` (`attachGpuDecals`, `placeRows`), `LiberaFxGodotGpuLights.cpp` (`attachGpuLights`, `needsGpuLights`, `placeGpuLights`), `LiberaFxGodotGpuRows.cpp` (`recordRowsReadback`, `takeRows`).
- **What Core would have to say instead:** Keep the raster/scene passes in the plugins (`§3.5`), while moving the `120-frame` view cache & unprojection-matrix builder into `LbFakeLight.h`, the `cos(maxAngle)` helper into `LbDecalBox.h`, and a shared `LbAsyncRowsRing<3>` helper for GPU Decals/Lights into Core.
- **Lines away (Unreal / Unity / Godot):** ~140 / ~290 / ~210.
- **Lines Core gains:** ~180–230 lines.
- **Danger:** Low (light/decal pass execution in engines remains untouched).
- **Runs each frame (speed):** Yes, once per active view / decal / light card per frame.

### Rank 8 (Row 8): CPU sprite draw batching (`835` `SAME` lines)
- **The same decision:**
  - Packing `draw_batches::Member` (`Describe`/`describe`), computing `chain` hash and lazy `MaterialHash` only when `needsMaterial` asks, merging member `PositionBox` bounds relative to `centroid`, computing per-member effect-space origin offsets, power-of-two capacity sizing (`64, 128, ...`), and handling `released`/`hidden`/`changed` batch maps plus multi-member `ParticleCustom` texture layout calculations.
  - **Unreal:** `LiberaCpuSpriteBatches.cpp` (`MaterialHash`, `Shape`, `Describe`, `BuildFrame`, `Flush`).
  - **Unity:** `LiberaFxCpuSpriteBatches.cs` (`MaterialKey`, `Describe`, `Flush`, `Build`).
  - **Godot:** `LiberaFxGodotCpuSpriteBatches.cpp` (`materialHash`, `describe`, `flush`).
- **What Core would have to say instead:** Expand `LbDrawBatches.h` so `DrawBatches` also computes the unioned `PositionBox`, `ReachMargin` resolved batch `AABB`, power-of-two capacity step, and procedural extra-texel upload plan (letting the plugin supply only its shader/material hash callback and engine `MultiMesh`/`ISMC` handle).
- **Lines away (Unreal / Unity / Godot):** ~230 / ~190 / ~240.
- **Lines Core gains:** ~180–220 lines.
- **Danger:** Low.
- **Runs each frame (speed):** Yes (`Flush` runs once per world per frame when `batch_draws` is active and ≥2 members coexist).

### Rank 9 (Row 9): GPU payload reading & asset/program translation (`821` `SAME` lines)
- **The same decision:**
  - Copying identical fields (`capacity`, `particleLayout`, `kernels`, `constraints`, `renderers`, `renderSlots`, `modelSlots`, `metaballSlots`, `decalSlots`, `lightSlots`, `SortMode`/`SortMethod`/`SortResolution`/`SortBox`, `fieldSource`, `particleFields`, `pointSetPublishes`, `eventSpawn`, `fluids2D`, `fluids3D`, `autoDestroyWhenIdle` lifetime validation) from `liberafx::gpu_payload::ScopePayload` / C ABI into engine config objects.
  - **Unreal:** `LiberaGpuEffectAsset.cpp` (`RenderStep`, `TopologyDraw`, `ImportBundle`, `ImportProgram`).
  - **Unity:** `LiberaGpuMetadata.cs` (`LiberaGpuProgram::FromCore`, `LiberaGpuMetadata`).
  - **Godot:** `LiberaFxGodotGpuPayload.cpp` (`topologyDraw`, `emitter`, `readGpuScope`), `LiberaFxGodotGpuCreate.cpp` (`PackageGpuRenderer::create`).
- **What Core would have to say instead:** Unreal and Godot link Core statically as C++, so they can store Core's `gpu_payload::Program`, `TopologyDraw`, and `Constraints` structs directly instead of copying 40+ scalar fields into `FLiberaGpuFlowStep` / `EmitterConfig`. Unity's C ABI can inspect `NativeDescriptions` structs directly in `LiberaGpuProgram` instead of duplicating `LiberaGpuResourceMetadata`, `LiberaGpuTopologyDrawPayload`, `LiberaGpuConstraintMetadata`, etc.
- **Lines away (Unreal / Unity / Godot):** ~200 / ~150 / ~340.
- **Lines Core gains:** ~50–100 lines (a few normalized defaults like clamped `SortMode` and `BuiltCapacity` on `ScopePayload`).
- **Danger:** Low. Pure load-time setup; Unreal UAsset serialization (`UPROPERTY`) must still serialize cached `FLiberaGpuFlowStep` fields for cooked builds unless binary `.lfxgpu` blob is stored and read via `LbGpuPayload`.
- **Runs each frame (speed):** No (load/import time only).

### Rank 10 (Row 10): `GpuWork` executors & world-batch pooling (`745` `SAME` lines)
- **The same decision:**
  - Managing world-scoped batch queues (`BeginScope`/`EndScope`), checking `stepList == list` conflict boundaries so two steps of one system never land in the same compute list, managing `Step / Copy / Blend` work entries (`LiberaGpuPool.cs` / `LiberaFxGodotGpuWorldBatch.cpp` / `LiberaGpuBatchDispatch.cpp`), `0.25–0.5s` trim cooldown checks, and (in Unity) 260+ lines of static array staging & `SetConstants` delta comparison.
  - **Unreal:** `LiberaGpuWork.cpp` (`AddLiberaGpuWork`, `FLiberaGpuStages`), `LiberaGpuPool.cpp` (`EnsureTrimTicker`, `LiberaGpuTrimPools`), `LiberaGpuBatchDispatch.cpp` (`TakePoolSlots`, `DispatchBatch`, `LiberaGpuDispatchBatches`).
  - **Unity:** `LiberaGpuWork.cs` (`LiberaGpuWork`, `LiberaGpuKeptBuffers`), `LiberaGpuPool.cs` (`BeginScope`, `EndScope`, `FlushAll`, `RunList`, `RunAlone`, `AddBatch`, `Trim`), `LiberaGpuParticleRuntime.Pool.cs` (`PutOffStep`, `AddWaitingStep`).
  - **Godot:** `LiberaFxGodotGpuWork.cpp` (`GpuKeptBuffers`, `prepareGpuWork`, `recordGpuWork`), `LiberaFxGodotGpuPool.cpp` (`allocateGpuPoolSlot`, `trimGpuPools`, `requestGpuPoolTrim`), `LiberaFxGodotGpuWorldBatch.cpp` (`runList`, `runGpuWorldBatch`), `LiberaFxGodotGpuBatch.cpp` (`prepareGpuBatch`, `recordGpuBatch`).
- **What Core would have to say instead:** Move the `Step / Copy / Blend` conflict splitter (`stepList == list` -> flush list) and `StepOrder` queue loop directly into Core's `gpu_batch::StepOrder` (`LbGpuStepOrder.h`) so Core outputs list boundaries (`newList` flag per run). In C++, let `Player`/`Stage` or a thin Core helper build `NativeGpuWorkList` cleanly without Unity recreating typed staging arrays in C# (`LiberaGpuWork.cs`).
- **Lines away (Unreal / Unity / Godot):** ~70 / ~410 (mostly staging/queueing in C#) / ~130.
- **Lines Core gains:** ~150–200 lines in `LbGpuStepOrder` + `GpuWork.h`.
- **Danger:** Low–medium. Unity's C# marshalling cost needs care so moving staging doesn't increase GC/PInvoke calls.
- **Runs each frame (speed):** Yes, once per scope/frame for all pooled systems.

*(Row 11 — Per-camera view groups, LOD fade bands & visibility skip, `614` SAME lines — is just outside the Top 10; wiring `#571` `LbViewBoxes.h` directly targets that row.)*

---

## 3. What of the 2026-12-28 Plan (`shared-plugin-code.md`) Is Done, What Is Not, and Why Real Savings Were Smaller

### 3.1 Status vs. 2026-12-28 Plan
- **Done:**
  1. `LbGpuWork.h` (`#574`) + one compute executor per engine (`LiberaGpuWork.cpp`, `LiberaGpuWork.cs`, `LiberaFxGodotGpuWork.cpp`).
  2. Shared `GpuPool` (`LbGpuPool.h`) + `GpuStepOrder` (`LbGpuStepOrder.h`) + batched GPU simulation (`LbGpuBatch.h`).
  3. Shared CPU ribbon core (`RibbonAdapter` / `LbRibbonStrip.h` / `LbRibbonHostUpdate.h`) and wired material input reader (`libera_render_input_read` / `readInputValue`).
  4. Shared playback object (`Player.h`, `LbPlayer.cpp`, `LbStage.cpp`) and parity test table (`Tests/playback-table.txt`).
  5. Shared CPU sprite batch grouping (`LbDrawBatches.h`), visibility skipping (`LbDrawVisibility.h`), and LOD band tracking (`LbLodViews.h`).
  6. Shared `LivePreview` library (`LivePreview.h`), `LbLights`/`LbFakeLight` + `addLightRows`, Fluid 3D lights & Procedural Textures on `GpuWork`, and `LbDecalBox.h`.
  7. Generated particle/instance layouts (`Editor/Assets/Gpu/Layout.json`, `Tools/Write-GpuLayout.py`, `LbGpuLayout.generated.h`, `LbInstanceLayout.generated.h`, `LiberaGpuLayout.generated.cs`) and C# P/Invoke ABI declarations (`LiberaNative.generated.cs`).
  8. Selected-frame GPU verification files in Unreal, Unity, and Godot from 2026-12-28 are deleted (`§2.5`), and `LiberaPackageNeeds` (`LbPackageNeeds.cpp`) + `setRenderer` (`§5.2` import/renderer part) exist.

- **Not Done / Partial:**
  1. **Unified frustum / LOD / batch visibility (`#571`)**: `Core/include/liberafx/engine/Renderer/LbViewBoxes.h` exists in Core, but **none of the three plugins call `liberafx::views::select` yet** — `LiberaLodViews.cpp`, `LiberaSpawnableRenderUpdate.cpp`, `LiberaFxLodViews.cs`, `LiberaFxGodotCpuParticles.cpp`, and `LiberaFxGodotGpuVisibility.cpp` still run separate culling, LOD fade, and view-variant split loops.
  2. **Unity's C# C-ABI wrapper (`LiberaFxNative.cs`, 1,269 lines)** still hand-wraps `LiberaNative.generated.cs` entry points (`§2.6`).
  3. **All Top-10 `SAME` areas above**: per-step emission/delta/discontinuity/birth input gathering (`LiberaFxGodotGpuFrameInputs.cpp`, `LiberaFxRenderScope.cs`, `LiberaSpawnableRenderUpdate.cpp`, `LiberaSpawnableRenderGpu.cpp`), Fluid 2D/3D orchestration & readback rings, CPU-sprite-on-GPU chain boilerplate, payload copying, and `Decal`/`Light` async readback rings.
  4. **Remaining test hooks**: `LiberaGpuEffectRuntimeVerification.cpp` (**684 lines** in Unreal), `LiberaFxGodotGpuTestHooks.cpp` (**325 lines**) + inline `#ifdef LIBERAFX_GODOT_TEST_HOOKS` blocks + inline `verifyEmitterOwnership()` (~90 lines in `LiberaFxGodotGpuResources.cpp`) in Godot, and `Read*ForTest` / `Read*ForDiagnostics` methods across Unity.
  5. **Engine-capability runtime refusal & per-stage check (`§5.2`–`§5.4`)**: `Core/include/liberafx/Gpu.h` has no `libera_gpu_check` (`§5.3`), Core has no runtime stage-to-command capability table / unified refusal message for missing engine features (`§5.2`), and `Core/examples/` has no 9-stage CI example suite (`§5.4`).

### 3.2 Why Real Savings Were Smaller Than Estimated (10,000 to 13,000 estimated, 800 to 4,400 seen)
`docs/design/shared-plugin-code.md` §2.1 & §4 expected `GpuWork` + Pools + Playback + Batches + LOD + Hook deletion to cut ~10,000 / 11,000 / 13,000 lines (`GpuWork` alone estimated 3,500 / 3,300 / 6,000 away). Code inspection shows four concrete reasons:

1. **`GpuWork` replaced shader binding, not orchestration or input/payload packing:**
   Every call to `addParticleSort`, `addRenderGraph`, `addMetaballs`, `addTopology`, `addConstraint*`, `addFluid2DStep` still requires each plugin to pack ~15–35 scalar struct fields, allocate/cache external buffers across frames (`LiberaGpuKeptBuffers`, `GpuKeptBuffers`, `TRefCountPtr<FRDGPooledBuffer>`), copy payload metadata (`LiberaGpuEffectAsset.cpp` 399, `LiberaGpuMetadata.cs` 230, `LiberaFxGodotGpuPayload.cpp` 378), and synchronize async 3-slot readback rings.
2. **Unity's `GpuWork` executor grew to 940 lines (nearly 2x the ~500-line ceiling):**
   Unreal's executor is `235` lines (RDG handles barrier/transient allocation) and Godot's is `449` lines (push-constant/UBO split + uniform set LRU + repeat/readback command-list split). Unity's `LiberaGpuWork.cs` hit `940` lines because C# stores mirror staging structs, pre-allocated static arrays (`AddGraph`, `AddSort`, `AddInstances`, ...), `fixed` pinning marshalling in `Run()`, buffer growth helpers, and a `SetConstants` delta cache.
3. **Core wrappers (`Batches`, `LodViews`, `Pool`) kept 130–670 lines of engine packing each:**
   Calling `LbDrawBatches.h` still left `669` / `470` / `673` lines in the three CPU sprite batch files for `MaterialHash`, `Describe` packing, position-box unioning, anchor/centroid coordinate shifts, and procedural extra-texel array packing. Likewise `LiberaGpuPool.cs` (424) and `LiberaFxGodotGpuWorldBatch.cpp` + `LiberaFxGodotGpuPool.cpp` (403) still implement their own `Entry` queues and `stepList == list` splitters around `LbGpuPool` / `LbGpuStepOrder`.
4. **Features that landed in the same days added glue in each engine**, so the difference between two dates is smaller than what the moves took away. How much each did was not counted.

---

## 4. What a Person Writes for an Own Engine Today (§5 & §5.1 Stage by Stage)

Comparison of `Core/examples/MinimalAdapter/` (`MinimalAdapter.c`, `PlaybackAdapter.c`), `Samples/OwnEngine.CSharp/Program.cs`, `docs/site/custom-engine.md` (734 lines), and the real plugin files against the goals in `docs/design/shared-plugin-code.md` §5 and §5.1 (quoted below as historical design goals, not new limits or decisions).

### 4.1 High-Level Level Totals (§5) vs. Real Files Today

| §5 Level (on top of the one before) | §5 Goal / Limit | Example code today (read) | Real plugin scale (from §1 / 2026-12-28) |
|---|---:|---|---|
| **Play only: load, advance, events** | 300 / 400 | `Samples/OwnEngine.CSharp/Program.cs` (**48 lines**), `PlaybackAdapter.c` (**228 lines**), `MinimalAdapter.c` (**644 lines**, logging-only host) | 1,580–2,745 lines for render-scope lifecycle/sync (`Row 2`) + player components (outside this GPU/Renderer audit) |
| **CPU sprites** | 400 / 500 | **0 drawing lines** (`MinimalAdapter.c` only logs counts and `--two-cameras` RenderGraph colour) | 1,452–1,674 lines across CPU sprite instances, Sprite-on-GPU chain, and sprite batching (`Rows 3, 8`) |
| **GPU particles: an executor and a draw** (Stages 3–5) | 900 / 1,200 | **0 lines** in `Core/examples/` (`logGpu` only inspects `LiberaGpuPayloadInfo`) | 3,900–5,500+ lines across executor, pools, payload reading, emissions/state, sort/blend/constraints/topology (`Rows 1, 5, 6, 9, 10`) |
| **Fluids** | 150 / 250 | **0 lines** in `Core/examples/` | 548 (partial) / 884 (Unity) / 2,262 (Godot) lines (`Row 4`) |
| **Live preview** | 100 / 150 | **0 lines** in `Core/examples/` (`MinimalAdapter.c` shows `--asset-override` only) | `LivePreview` library moved protocol out; engine socket/UI glue not audited here |

### 4.2 Stage-by-Stage Breakdown (§5.1 Stages 0–8 + Live Preview)

Note that `docs/site/custom-engine.md` groups integration into **three** documentation stages (**Stage 1: first particles**, **Stage 2: GPU**, **Stage 3: tools**), whereas `docs/design/shared-plugin-code.md` §5.1 splits bring-up into **Stage 0 through Stage 8 + Live preview**.

| §5.1 Stage | §5.1 Goal lines | `Core/examples/` & `Samples/` today (real lines) | `docs/site/custom-engine.md` coverage vs. real plugin gap |
|---|---:|---|---|
| **Stage 0: Log (load, advance, events)** | 300 | `MinimalAdapter.c` (**644 lines** read; §5 noted 610 non-blank lines on 2026-12-28) + `PlaybackAdapter.c` (**228 lines** read, two-component `Player.h`/`Stage` loop) + `Samples/OwnEngine.CSharp/Program.cs` (**48 lines** read). | `custom-engine.md` §`#play-effect` / `#playback` walks through `MinimalAdapter.c` and `PlaybackAdapter.c`. With `MinimalAdapter.c` at **644 lines** just for CLI, overrides, logging, and RenderGraph inspection, Stage 0 already exceeds the 300-line goal before any drawing begins. |
| **Stage 1: CPU sprites move** (one quad, instances, material) | 400 | **None in `Core/examples/`** (`MinimalAdapter.c` calls `libera_render_describe` and `libera_render_graph_evaluate` without creating a quad, instance buffer, or material). | `custom-engine.md` §`#draw-cpu` explains `LiberaRenderDescription` and channels 0–3 + flipbook data, but leaves `LiberaInstanceRows` packing, procedural extra-texel layout, Sprite-on-GPU `ChainKey` / `ReachMargin`, and batching unexemplified (plugins carry **470–673** lines for batching + **420–1,043** lines for CPU sprite drawing). |
| **Stage 2: CPU models and ribbons** (own mesh instances, `RibbonAdapter` buffer) | 150 | **None in `Core/examples/`.** | `custom-engine.md` documents `libera_ribbon_adapter_*` and `libera_render_input_read`, while mirror-determinant mesh splitting and ribbon vertex/view-group boilerplate remain only in the plugins (**386–502** lines for ribbons + **391–560** lines for CPU models). |
| **Stage 3: GPU particles move** (`GpuWork` executor + instance draw) | 700 | **None in `Core/examples/`** (`MinimalAdapter.c` `logGpu` only reads `libera_gpu_payload_info`). | `custom-engine.md` §`#gpu-work` gives an ~30-line pseudocode loop for `LiberaGpuWorkList`, but real executors are **235** (Unreal), **449** (Godot), and **940** (Unity) lines, plus **230–666** lines of payload copying (`Row 9`), **1,082–2,339** lines of emission/discontinuity/`FieldMappings`/`RenderView` state (`Row 1`), and **278–994** lines of pool/world-batching (`Row 10`). |
| **Stage 4: Transparent GPU particles in order** (switch on sort) | 0 to 20 | **None in `Core/examples/`.** | Sort runs through `LiberaGpuWorkSort`, so executor support is shared, yet plugins still spend **35–193** lines packing `SortInput` plus **95–864** lines on per-camera LOD/visibility (`Row 11`). |
| **Stage 5: GPU ribbons and metaballs** (indirect draw arguments + copy) | 100 | **None in `Core/examples/`.** | `custom-engine.md` notes indirect dispatch and `LiberaGpuWorkTopology*` / `LiberaGpuWorkMetaballs`, while plugins spend **267–508** lines on GPU topologies (`Row 6`) and **75–214** lines on metaball surface dispatch (`Row 7`). |
| **Stage 6: Real-box culling & effects reacting to GPU particles** (read-back with a tag) | 60 | **None in `Core/examples/`.** | `custom-engine.md` §`#gpu-fields` describes `setFieldSourceScope` and `LbFluidReadback`, while `#571` `LbViewBoxes.h` is not yet wired into any plugin (and not used in `MinimalAdapter.c`), and plugins duplicate **635–985** lines across Constraints/PointSets/Field readbacks (`Row 5`) + **216** lines in Godot `LiberaFxGodotGpuDrawBox.cpp`. |
| **Stage 7: Render Targets and moving textures** (textures, one raster pass) | 250 | **None in `Core/examples/`.** | `custom-engine.md` mentions Render Targets, Procedural Textures (`addProceduralBand`), and FakeLights raster passes (`shared-plugin-code.md` §3.5), with no runnable example; Unreal/Godot read files carry **545–855** lines (`Row 12`, Unity `not looked at`). |
| **Stage 8: Fluids** (place in frame, volume draw) | 150 | **None in `Core/examples/`.** | `custom-engine.md` documents `LiberaGpuWorkFluid2D` / `Fluid3D`, `Fluid3DLight`, and `LbFluidGridPool`, but plugins still carry **548** (partial) to **2,262** lines (`Row 4`) for `EffectMemory` refusal, `128x128` shallow-water mesh generation, singularity guards, and render-thread bridges. |
| **Any time after 1: Live preview** (three callbacks, §2.2) | 100 | `--asset-override` is demonstrated in `MinimalAdapter.c`; **no Live preview example in `Core/examples/`**. | `custom-engine.md` §`#live-preview` documents `liberafx/LivePreview.h` (`open`/`send`/`close` + certificate check + `preview_motion`) and points to Godot's `liberafx_live_preview.gd` as the smallest client to inspect. |

**Summary for an own engine today:** Starting from `Core/examples` gives **872 lines** of C (`MinimalAdapter.c` 644 + `PlaybackAdapter.c` 228) plus **48 lines** of C# (`Samples/OwnEngine.CSharp/Program.cs`) — **920 lines** total — covering only Stage 0 (host/playback loop, `--asset-override`, and `--two-cameras` RenderGraph log) and none of Stages 1–8 or Live preview. Bridging Stages 1–8 from `docs/site/custom-engine.md` still requires writing or copying thousands of lines of `SAME` orchestration (`FieldMappings`, `StepBirths`, 3-slot readback rings, payload copying, CPU sprite chains/batching, and fluid bridges) out of the Unreal, Unity, or Godot plugins.

---

## 5. What Must Stay in a Plugin, and Why

Keeping the boundaries established in `docs/design/shared-plugin-code.md` §3.5:

1. **All raster and post-process passes (`§3.5`):**
   `FakeLight` normals/light/resolve passes, `RenderTargetSprite` & `RenderTargetMeshes` raster draws, `PostProcess` viewport copy/screen distortion hooks, Fluid 2D quad/shallow-water spatial shaders, Fluid 3D raymarch volume passes, and indirect Metaball/Ribbon mesh draws. Each engine owns different render graph builders (`FRDGBuilder`, URP `ScriptableRenderPass` / Built-in `CommandBuffer`, Godot `CompositorEffect`), MSAA/depth-buffer/Y-flip/reversed-Z rules, and framebuffer lifetimes.
2. **Engine GPU device memory & compute command recording (`GpuWork` executors):**
   Creating engine-native buffers/textures (`FRDGPooledBuffer`, `ComputeBuffer`/`GraphicsBuffer`, Vulkan-style `RenderingDevice` RIDs), binding uniform sets / descriptor tables / root parameters, push-constant vs UBO fallbacks (`LiberaFxGodotGpuWork.cpp`), barriers, and `AsyncGPUReadback` / `FRHIGPUBufferReadback` / `buffer_get_data_async` submission.
3. **Scene graph, primitive proxies, materials, and instanced/dynamic mesh APIs:**
   Unreal `FPrimitiveSceneProxy` / `FGPUSceneWriteDelegate` / `UMaterialInstanceDynamic` (`MATUSAGE_InstancedStaticMeshes`); Unity `Graphics.DrawMeshInstancedIndirect` / `RenderMeshIndirect` / `MaterialPropertyBlock`; Godot `RenderingServer` `MultiMesh`, 20-layer camera `cull_mask` allocation, dynamic `ArrayMesh` updates, and `ShaderMaterial` parameter reflection.
4. **Thread synchronization & render-thread queues:**
   UE GameThread-to-RenderThread (`ENQUEUE_RENDER_COMMAND`, `FlushRenderingCommands`), Unity main-thread async callbacks, and Godot main-thread-to-render-thread queues (`call_on_render_thread`, `force_sync`, `CallableCustom`).
5. **Asset loading, engine lighting/camera sampling, and validation:**
   Resolving engine meshes, materials, textures, scene directional light direction/intensity, viewport/camera world transforms and projection quirks (`GL.GetGPUProjectionMatrix`, Vulkan projection, `FSceneView`).
