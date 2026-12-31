# GPU Particles, Fields, and Point Sets: What Remains Duplicated Across Plugins

> Written by Gemini on 2026-12-31 at 518a7166de, by reading. A script checked that every file has a row and that the rows add up to the real lines. SAME, ENGINE and CHECK and the lines that go away are judgements:
> look at the code before relying on one. What was checked by hand is in [foundation-2.md](../foundation-2.md), section 2.7.

Classification follows [shared-plugin-code-left.md](../shared-plugin-code-left.md) across all 229 files listed in its list (all read in full, recorded in [left-gpu.tsv](left-gpu.tsv)):

| Engine | Files | Lines | SAME | ENGINE | CHECK |
| --- | ---: | ---: | ---: | ---: | ---: |
| Unreal | 104 | 5,296 | 790 | 3,699 | 807 |
| Unity | 38 | 4,612 | 1,371 | 3,073 | 168 |
| Godot | 87 | 11,970 | 1,514 | 10,144 | 312 |
| **Total** | **229** | **21,878** | **3,675** | **16,916** | **1,287** |

(`SAME` 16.8%, `ENGINE` 77.3%, `CHECK` 5.9%.) Estimates of lines removed per item subtract the packing, `fixed`/marshal, and result-unpacking code that calling Core adds at each boundary.

---

## Ten pieces of work with the most `SAME` lines

### 1. Payload / settings mirrors and cooked asset validation (433 `SAME`)
*(Continuation of [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 9.)*

- **Same decision:** Mirroring Core's payload, fluid-2D/3D settings, and budget limits, and validating cooked GPU effect programs (2 kernels, `Flow.Num() <= 130`, `ContentHash.Len() == 64`, `validateKernelPacket`, matching `particleLayout` and `sceneDepth` slots, 256 MiB storage/register/program budget, `Flow[0..1]` Spawn/Update order, `TopologyDraws` constraint check, `SizeScale` range, sprite animation compatibility).
- **Where:**
  - Unreal: `LiberaGpuEffectAssetValidation.cpp` (`PacketWord`, `ULiberaGpuEffectAsset::GetParticleLayout`, `ValidateProgram`, `IsDataValid` — 98), `LiberaGpuEffectAsset.h` (35 — `MaximumBundleBytes`, `MaximumRegisters`, `MaximumGpuBytes`, payload structs, `GetParticleLayout`).
  - Unity: `LiberaFluid2DSettings.cs` (`Native()`, `FromCore()` — 95), `LiberaFluid3DSettings.cs` (`Native()`, `FromCore()` — 110).
  - Godot: `LiberaFxGodotGpuInternal.h` (~55 of 95 — `EmitterConfig`, `GpuScopeConfig`), `LiberaFxGodotFluid2D.h` (10), `LiberaFxGodotFluid2DBridge.h` (10), `LiberaFxGodotFluid3D.h` (12), `LiberaFxGodotFluid3DBridge.h` (8).
- **Core today vs. needed:** `Core/include/liberafx/Gpu.h`, `engine/Gpu/LbGpuPayload.h`, `engine/Fields/LbFluid2D.h`, and `engine/Fields/LbFluid3D.h` already define payload readers, `validateKernelPacket`, and `validFluid2DSettings`/`validFluid3DSettings`. Core lacks a shared `validateProgramAsset` entry point for cooked effect rules and generated/shared blittable C# structs to eliminate hand-written `Native()`/`FromCore()` copies.
- **Net lines removed / Core lines gained:** Unreal `-55`, Unity `-0` hand lines without generation (class serialization copies stay; generation removes 205 hand-written lines), Godot `-40`; Core `+85`.
- **Danger:** Low (load/cook-time validation; silent C# marshaling drift if generated structs are not used).
- **Runs each frame?** No (load, cook, or edit time).

### 2. GPU particle step input packing: emitter delta, discontinuity, epoch, and row/word packing (~384 `SAME`)
*(Continuation of [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 1.)*

- **Same decision:** Tracking emitter frame-to-frame affine deltas (`InvertAffine`, `AdvanceEmitterDelta`), owner-discontinuity/birth/field-mapping row updates (`EffectValueRowCount = 6`, `DiscontinuityRow = 16`, `EmitterDeltaRowCount = 5`, `BirthRowCount = 8`), generation-epoch tickets, and uniform word/lane packing.
- **Where:**
  - Unreal: `LiberaGpuEffectRuntime.h` (`FLiberaGpuEffectValues` — 30), `LiberaGpuEffectRuntimeOrigin.cpp` (8), `LiberaGpuPool.h` (6), `LiberaGpuParticleStep.h` (3).
  - Unity: `LiberaGpuParticleRuntime.EmitterDelta.cs` (`SetBirthSpread`, `EmitterDelta`, `InvertAffine`, `AdvanceEmitterDelta`, `ResetEmitterDelta` — 115), `LiberaGpuParticleRuntime.Discontinuity.cs` (`SetDiscontinuityValues`, `NewFieldMappings`, `ResetEffectValues` — 52), `LiberaGpuGenerationEpoch.cs` (36), `LiberaGpuParticleRuntime.Slots.cs` (12).
  - Godot: `LiberaFxGodotGpuInternal.h` (~40 of 95 — `EmitterFrame`, `anchoredRows`, `kLbDiscontinuityRow`, `kLbFieldMappingBytes`), `LiberaFxGodotGpuWords.cpp` (`word`, `floatWord`, `putWord`, `putFloat`, `isFloat`, `lanes` — 45), `LiberaFxGodotGpuDetail.h` (15), `LiberaFxGodotGpu.h` (12), `LiberaFxGodotGpuRows.h` (10).
- **Core today vs. needed:** Core already has C++ `LbGpuEmitterDelta.h` (`advance`, `invertAffine`) and `LbGpuGenerationEpoch.h` (`captureGeneration`, `generationOpen`), plus `LbGpuLayout.generated.h`. Neither is exposed in the C ABI (`Gpu.h`), forcing Unity to reimplement both in C#; Core also lacks a shared step-value/discontinuity row packer.
- **Net lines removed / Core lines gained:** Unreal `-20`, Unity `-145`, Godot `-55`; Core `+95`.
- **Danger:** Medium (matrix handedness/row-order mismatches and lost teleport discontinuity state).
- **Runs each frame?** Yes (every simulation step).

### 3. GPU topology surface projection, camera grouping, render budget, and compute clamps (369 `SAME`)
*(Continuation of [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 6.)*

- **Same decision:** Grouping topology builds by `readsView` camera, sizing direct vs own-draw dispatches (`OwnDraw * drawRows`, `256 * rows`, `ceil(points / 256)`), packing `TopologySurfaceInput` ortho/persp cameras and `widthToHost`, enforcing the 512 MiB topology render budget, and clamping `Max(1/3/16)` and `used * 12` in topology compute.
- **Where:**
  - Unreal: `LiberaGpuTopologySurface.cpp` (`GetTopologyValues`, `WriteTopologySurface` — 40), `LiberaGpuTopologyCompute.cpp` (`FLiberaGpuTopologyCompute::Run` — 35).
  - Unity: `LiberaGpuParticleRuntime.Topology.cs` (`ConfigureTopologies`, `BuildTopologies`, `DrawTopologies` — 50), `LiberaGpuTopologySurface.cs` (32), `LiberaGpuTopologyRender.cs` (30), `LiberaGpuTopology.Views.cs` (14).
  - Godot: `LiberaFxGodotGpuTopology.h` (`GpuTopologyDraw`, `GpuTopologyRenderFrame`, `useTopologyView` — 52), `LiberaFxGodotGpuRenderGraphs.cpp` (`recordRenderGraph`, `topologyRenderFrame`, `setupTopologyRender`, `recordTopologyRender` — 52), `LiberaFxGodotGpuTopologySurface.cpp` (`recordTopologySurfaces`, `setTopologySurfaceView` — 40), `LiberaFxGodotGpuTopologyViews.cpp` (24).
- **Core today vs. needed:** Core has `TopologyDraw` (`LbGpuPayload.h`) and `LbGpuWork.h` (`addTopology`, `addTopologyFrame`, `addTopologyRender`, `addTopologySurface`), but lacks shared helpers for `TopologySurfaceInput` camera/width projection, view grouping, compute sizing/clamps, and the 512 MiB budget check (plus C ABI exports).
- **Net lines removed / Core lines gained:** Unreal `-35`, Unity `-70`, Godot `-95`; Core `+110`.
- **Danger:** High (clip-space Y and depth-range differences between the three engines easily misalign strips and ribbons).
- **Runs each frame?** Yes (every frame/view that builds or draws topology).

### 4. Fluid field readback, delivery queue, and cross-effect grid sharing (~279 `SAME`)
*(Continuation of [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 4.)*

- **Same decision:** Sharing generated GPU fluid grids across emitters in a step (`BeginStep`, `Made`, `Remove`, `Find`), verifying grid sizes against `kLbFluid2DFieldGrid`/`kLbFluid3DFieldGrid`, queuing async fluid readbacks, delivering grid data to consumers (`FluidFieldDeliveries`, `LastFluidFieldSpeed`), and publishing `set_fluid_field_source` / `setFluidGrid`.
- **Where:**
  - Unreal: `LiberaGpuEffectRuntimeFluidField.cpp` (`PlaceLiberaFluidField`, `SetFluidField`, `GetFluidDomainToEffect`, `ConsumeFluidField` — 60), `LiberaGpuFluidFieldReadback.h` (10).
  - Unity: `LiberaFluidGrids.cs` (`BeginStep`, `Made`, `Remove`, `Find`, `LiberaFluidGridReader` — 55), `LiberaFluidFieldReadback.cs` (`LiberaFluidFieldGrid`, `Place`, `ForCpu`, `Taken`/`Receive`, `Consume`, `Stop` — 52).
  - Godot: `LiberaFxGodotFluidFieldReadback.cpp` (`uploadWorldFieldWords`, `FluidWorldFields::upload`, `FluidFieldHandOff::handOff` — 70), `LiberaFxGodotFluidFieldReadback.h` (20), `LiberaFxGodotGpuImpl.cpp` (~12 of 52 — fluid field hand-off).
- **Core today vs. needed:** Core already has `LbFluidGridShare.h` (C++ template only), `LbFluidReadback.h`, `LbFluidField.h`, and `Fields.h` (`libera_fluid_readback_*`, `libera_spawnable_host_set_fluid_field_source*`, `libera_world_field_fluid_grids`). Unity rewrote `FluidGridShare` in C# because `Fields.h` has no C ABI for it; Core also lacks a unified `FluidFieldHandOff` queue helper.
- **Net lines removed / Core lines gained:** Unreal `-35`, Unity `-65`, Godot `-55`; Core `+85`.
- **Danger:** Medium (dangling GPU grid handles if an owner emitter stops while another effect reads its shared grid).
- **Runs each frame?** Yes (each step when fluid fields are active).

### 5. World field source and particle field gather readbacks (~247 `SAME`)
*(Continuation of [shared-plugin-code-left.md](../shared-plugin-code-left.md) Rows 5 and 8.)*

- **Same decision:** Managing 3-slot async readback rings for `FieldReduce` and particle-field gather, hashing `fieldSourceId` (FNV-1a), decoding 10-bit packed cell keys `(key & 1023) - 512`, clamping particle counts (`MaxParticles = 65536`), and handing results to `libera_particle_field_grid_from_simulation` and world-field hosts.
- **Where:**
  - Unreal: `LiberaGpuEffectRuntimeParticleField.cpp` (5; world-field readback `.cpp` files live in [shared-plugin-code-left.md](../shared-plugin-code-left.md)).
  - Unity: `LiberaGpuParticleFieldGather.cs` (`LiberaGpuParticleFieldPayload`, `SetGridFromSimulation`, 3-slot ring, `MaxParticles=65536`, `Step`, `Received`, `Stop`, `Consume` — 75), `LiberaGpuParticleRuntime.ParticleFields.cs` (12), `LiberaGpuParticleRuntime.FieldReadback.cs` (10).
  - Godot: `LiberaFxGodotGpuFieldReadback.cpp` (`GpuFieldReadbackState::received`, `beginFieldReadback`, `recordFieldReadback`, `forgetFieldReadback`, `fieldSourceId`, `fieldSourceScope` — 85), `LiberaFxGodotGpuFieldReadback.h` (16), `LiberaFxGodotGpuParticleField.h` (14), `LiberaFxGodotGpuImpl.cpp` (~30 of 52 — `handOffFieldSources`).
- **Core today vs. needed:** Core has `Fields.h` (`libera_particle_field_grid_from_simulation`, `libera_spawnable_host_set_gpu_field_source*`, `libera_spawnable_host_set_particle_field_source`) and `LbGpuWork.h` (`addFieldReduce`, `addFieldGather`), but lacks a shared 10-bit cell-key decoder, FNV-1a ID helper, and 3-slot field-readback ring state.
- **Net lines removed / Core lines gained:** Unreal `-0`, Unity `-55`, Godot `-90`; Core `+75`.
- **Danger:** High (in-flight async callbacks delivering stale field grids after an effect stops or resets).
- **Runs each frame?** Yes (each simulation step when fields gather or publish).

### 6. CPU sprite-on-GPU chains, segment packing, and prewarm (218 `SAME`)
*(Continuation of [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 3.)*

- **Same decision:** Hashing CPU sprite chains (`chainHash`), growing and staging packed upload buffers (`appendSegment`, `growValues`, `recordValues`, `worldOffsetSlot`), adding reach margins (`reachMargin`), and prewarming CPU draw compute programs (`prewarmCpuDrawPrograms`).
- **Where:**
  - Unreal: `LiberaGpuCpuSprites.h` (15; `.cpp` audited in [shared-plugin-code-left.md](../shared-plugin-code-left.md)).
  - Unity: *(all Unity CPU-sprite-on-GPU files were in [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 3)*.
  - Godot: `LiberaFxGodotGpuCpuSpritesApi.cpp` (`prewarmCpuDrawPrograms`, `CpuSpriteGpu::chainHash`, `appendSegment`, `reachMargin`, `takeFrame` — 108), `LiberaFxGodotGpuCpuSpritesState.h` (`growValues`, `recordValues`, `grow`, `worldOffsetSlot` — 45), `LiberaFxGodotGpuCpuSprites.h` (30), `LiberaFxGodotGpuBatchUploads.h` (20).
- **Core today vs. needed:** Core already has `LbCpuSpriteGpu.h` (`packCpuSpriteGpuParticles`, `CpuSpriteUpload`, `CpuSpriteGpuBox`, `cpuSpriteGpuReach`, `CpuSpriteGpuReachTracker`). Godot still duplicates chain hashing, segment append/growth bookkeeping, and reach-margin math instead of extending `LbCpuSpriteGpu.h` with a chain-state helper.
- **Net lines removed / Core lines gained:** Unreal `-5`, Godot `-130`; Core `+65`.
- **Danger:** Medium (hot per-sprite loop; extra allocations or copies hurt frame time).
- **Runs each frame?** Yes (`appendSegment`/`takeFrame`/`recordValues` every frame; prewarm at load).

### 7. Preview draw-box measurement and visibility culling (190 `SAME`)
*(Continuation of [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 13.)*

- **Same decision:** Reading back GPU draw-box rows, sorting/polling drawn bounds (`Read`, `Poll`), sizing instance and strip half-extents (`0.5 * |SizeScale * UnitsPerMetre| * size`), deriving box corners, and evaluating camera-frustum visibility (`Visibility`).
- **Where:**
  - Unreal: `LiberaGpuDrawBoxes.cpp` (`FLiberaGpuDrawBoxLog::Read`, `Poll`, `PutRows`, `Wanted`, `AddLiberaGpuDrawBoxPass`, `AddLiberaGpuStripBoxPass` — 58), `LiberaGpuDrawBoxes.h` (10).
  - Unity: `LiberaGpuDrawBoxes.cs` (`MeasureInstances`, `MeasureStrips`, `Place`, `Run`, `Add`, `Boxes`, `NativeDrawnBoxSeen.Corners` — 78), `LiberaGpuParticleRuntime.Visibility.cs` (30).
  - Godot: `LiberaFxGodotGpuDrawBox.h` (14; `.cpp` audited in [shared-plugin-code-left.md](../shared-plugin-code-left.md)).
- **Core today vs. needed:** Core has `LbDrawnBox.h` (`decodeDrawnBox`, `drawnBoxRows`, `DrawnBoxSeen`) and `LbViewBoxes.h` (`views::select`, `inView`, `DrawBox`, `BoxState`), but lacks the strip/instance half-extent calculation (`0.5 * |SizeScale * UnitsPerMetre| * size`), sorted draw-box log wrapper, and C ABI for Unity visibility checks.
- **Net lines removed / Core lines gained:** Unreal `-35`, Unity `-65`, Godot `-5`; Core `+45`.
- **Danger:** Low (preview/bounds measurement and visibility culling).
- **Runs each frame?** Yes (each frame in preview or when visibility bounds run).

### 8. GPU material, screen, and instance parameter packing (174 `SAME`)

- **Same decision:** Packing per-step/instance parameters (`LiberaGpuSetStepParameters`, `LiberaGpuStepPort`, `LiberaGpuUnitsPerMetre`), per-material parameter rows, screen-effect parameter buffers, and sprite/model draw inputs.
- **Where:**
  - Unreal: `LiberaGpuInstanceParameters.cpp` (`LiberaGpuSetStepParameters`, `LiberaGpuStepPort`, `LiberaGpuUnitsPerMetre`, `AddLiberaGpuInstanceParameters` — 38).
  - Unity: *(Unity counterparts live in [shared-plugin-code-left.md](../shared-plugin-code-left.md))*.
  - Godot: `LiberaFxGodotGpuMaterialParameters.cpp` (36), `LiberaFxGodotGpuMaterialParameters.h` (4), `LiberaFxGodotGpuSprites.cpp` (36), `LiberaFxGodotGpuModelInputs.cpp` (34), `LiberaFxGodotScreenValues.cpp` (26).
- **Core today vs. needed:** Core has `LbGpuWork.h` (`addInstanceParameters`, `addSpriteInstances`, `addModelInstances`) and `LbGpuBatch.h` (`kLbInstanceRows = 8`, `kLbFieldMappingRows = 35`), but lacks a shared row-packing builder for step/material/screen parameter blocks and `UnitsPerMetre` normalization.
- **Net lines removed / Core lines gained:** Unreal `-18`, Godot `-70`; Core `+45`.
- **Danger:** Medium (slot/row offsets must stay aligned with `.lsl` shader declarations on all three backends).
- **Runs each frame?** Yes (each frame when drawn).

### 9. External field sources and shared point sources (168 `SAME`)

- **Same decision:** Deriving external-field velocity `(pos - lastPos) / dt`, mapping sphere/capsule/box extents, filtering ignored effects; rejecting reserved `"Alive"` attributes, synthesizing an `Alive = 0` column when source transforms go missing, packing 4-float point attribute tables, and throttling dangling-read warnings (`patience = 60, every = 30`).
- **Where:**
  - Unreal: *(Unreal equivalents live in `LiberaRuntimeForUnreal` outside its list)*.
  - Unity: `LiberaFxFieldSource.cs` (30), `LiberaFxPointSource.cs` (`Publish` — 38).
  - Godot: `LiberaFxGodotFieldNodes.cpp` (`LiberaFieldSource::process`, `LiberaFieldReceiver` — 44), `LiberaFxGodotPointSource.cpp` (`LiberaSharedEffectWorld::reportDanglingReads`, `LiberaPointSource::publish` — 56).
- **Core today vs. needed:** Core has `Fields.h` (`LiberaExternalFieldShape`, `libera_effect_world_set_external_shape`) and `LbSharedPointSets.h` (`kLbSharedAliveAttribute`, `AttributeConversion`, `NameStats`), but lacks helpers for velocity/shape packing, missing-transform `Alive = 0` column fallback, 4-float point-table packing, and dangling-read warning throttling.
- **Net lines removed / Core lines gained:** Unity `-40`, Godot `-58`; Core `+55`.
- **Danger:** Low (isolated component-to-Core input gathering).
- **Runs each frame?** Yes (`LateUpdate` / `_notification`).

### 10. Scene depth CPU downsampling, view mapping, and async readback state (146 `SAME`)

- **Same decision:** Choosing CPU downsample stride `step = ceil(max(w, h) / 256)`, pixel decimation/camera-flip handling, mapping world-to-view + `(p00, p11, 1, 1 / width)` rows (`originHost` shift in Unreal/Godot), gating async CPU depth readbacks (`Ring = 3` in Unreal; single `inFlight` flag in Unity/Godot), and timing out unused captures (`UnusedFrames = 10` in Unity).
- **Where:**
  - Unreal: `LiberaSceneDepthReadback.cpp` (`FShared::Collect`, `Consume`, `DivideAndRoundUp(max, 256)` — 36), `LiberaGpuSceneDepth.cpp` (12).
  - Unity: `LiberaFxSceneDepth.cs` (`Mapping`, `Unused` timeout, `Linearize` `step = ceil(max/256)` + `CpuImage` + flip — 45).
  - Godot: `LiberaFxGodotSceneDepth.cpp` (`sceneDepthMapping`, `recordCpuCopy`, `consumeCpuSceneDepth` — 45), `LiberaFxGodotSceneDepth.h` (8).
- **Core today vs. needed:** Core has only scene-depth slot bindings in `Gpu.h` / `LbGpuWork.h`; Core currently has nothing for CPU downsample stride math, `originHost`-shifted mapping rows, idle timeout eviction, or shared depth readback state.
- **Net lines removed / Core lines gained:** Unreal `-20`, Unity `-22`, Godot `-26`; Core `+45`.
- **Danger:** High (reversed-Z, `[0..1]` vs `[-1..1]` depth range, and UV vertical-flip conventions differ across all three engines).
- **Runs each frame?** Yes (each frame when an effect reads scene depth).

*(Closest runner-up across all three engines in its list: GPU Point Sets & Event Spawn Readbacks at 118 `SAME` across Unreal `LiberaGpuEffectRuntimePointSets.cpp` 38, Unity `LiberaGpuParticleRuntime.EventSpawn.cs` 52, Godot `LiberaFxGodotGpuPointSets.h` 16 + `LiberaFxGodotGpuEventSpawn.cpp` 12 — already tied to [shared-plugin-code-left.md](../shared-plugin-code-left.md) Row 5; followed by Fluid3D Light / Volume / Surface Events at 130 `SAME` and Fluid Pool key scan at 109 `SAME`.)*

---

## Whole files that could go away altogether

- **Unity:**
  - `Plugins/Unity/Runtime/Gpu/LiberaGpuGenerationEpoch.cs` (42 lines): pure C# mirror of `Core/include/liberafx/engine/Gpu/LbGpuGenerationEpoch.h`; goes away once exposed in Core's C ABI.
  - `Plugins/Unity/Runtime/Gpu/LiberaFluidGrids.cs` (165 lines): pure C# rewrite of `Core/include/liberafx/engine/Fields/LbFluidGridShare.h`; disappears once `FluidGridShare` has C ABI exports (any thin handle wrapper moves into `LiberaFluidFieldReadback.cs`).
  - `Plugins/Unity/Runtime/Gpu/LiberaGpuParticleRuntime.EmitterDelta.cs` (130 lines) and `LiberaGpuParticleRuntime.Discontinuity.cs` (63 lines): move behind C ABI step-input helpers in `LiberaGpuParticleRuntime.Slots.cs`.
- **Unreal:**
  - `LiberaGpuEffectAssetValidation.cpp` (137 lines): once `ValidateProgram` moves into Core, only a small `IsDataValid` call in the asset class remains.
  - `LiberaGpuEffectRuntimeOrigin.cpp` (28 lines): thin wrapper once origin/delta lives behind one Core step-input helper.
  - *(Build glue)* The 43 two-line `.cpp` forwarding files under `LiberaRuntimeCore/Private/{Fields,Gpu,PointSets}/` (86 lines) exist only for Unreal Build Tool module compilation and can be generated rather than maintained by hand.
- **Godot:**
  - `LiberaFxGodotGpuWords.cpp` (56 lines) and `LiberaFxGodotGpuRows.h` (36 lines): word/float/lane packing helpers that duplicate Core row writers.
- **Shipping-optional `CHECK` files (move to test/editor assemblies if separated):**
  - Unreal's 7 `LiberaTest*.h` headers (356 lines) and `LiberaGpuGameSmoke.cpp` (72 lines), Unity's `LiberaGpuInterpreterProbe.cs` (78 lines), and Godot's `LiberaFxGodotTestReadback.h` (22 lines).

---

## Code that nobody calls

Terminal/search tools (`rg`, dead-code/linker sweeps) are disabled in this workspace and the files outside its list (other runtime folders, Editor modules, and test suites) were not read. Because callers outside this 229-file slice could not be checked repo-wide, **no exported function can be reliably confirmed as having zero callers anywhere in the repository**.

Within the files read, test-only and diagnostic-only code already visible in production runtime files includes:
- Unreal `LiberaGpuRenderPasses.cpp` (`AddLiberaGpuBillboardRasterPass` documented as only rendering particles in tests and verification, `LiberaGpuDiagnosticSpriteStep`, and `LiberaGpuDiagnosticView`), `LiberaGpuEffectRuntime.h` lines 345–417, and `LiberaGpuEffectRuntimePointSets.cpp` (`ReadPointSetPublishForTest`) under `#if !UE_BUILD_SHIPPING`.
- Unity `LiberaGpuInterpreterProbe.cs` (78 `CHECK` lines) and test/debug helpers `SetForTest` / `Describe` in `LiberaFxSceneDepth.cs`.
- Godot `LiberaFxGodotGpuCpuSpritesApi.cpp` (`readInstances`, `readReach` under `#ifdef LIBERAFX_GODOT_TEST_HOOKS`) and `LiberaFxGodotTestReadback.h`.

---

## Hand-written code that a generator could write

- `Plugins/Unity/Runtime/Gpu/LiberaGpuModule.cs` (131 lines): `LiberaGpuModules.All[0..37]` mapping `LIBERA_GPU_WORK_MODULE_*` IDs and properties — can be generated alongside `Core/include/liberafx/GpuWork.h`.
- `Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaGpuRuntime/Private/LiberaGpuWork.h` (98 lines, 29 forward declarations) and `Plugins/Godot/src/Gpu/LiberaFxGodotGpuWork.h` (169 lines, 31 forward declarations).
- `Plugins/Unity/Runtime/Fields/LiberaFluid2DSettings.cs` (110 lines) and `LiberaFluid3DSettings.cs` (125 lines): `Native()` and `FromCore()` field-by-field copies mirroring `Gpu.h` / `Fields.h` C structs.
- `Plugins/Godot/src/Gpu/LiberaFxGodotPostProcessController.h` and `LiberaFxGodotPostProcessController.cpp` (`enum Module`, `moduleHint`, `ADD_PROPERTYI` entries), `LiberaFxGodotScreenRect.cpp` (`kLbShaders`), and `LiberaFxGodotScreenDraw.cpp` (`source()` switch) duplicating Core's post-process module/shader list.
- Payload mirror structs in `LiberaGpuEffectAsset.h`, `LiberaFxGodotGpuInternal.h`, and `LiberaFxGodotGpuTopology.h` matching `Core/include/liberafx/engine/Gpu/LbGpuPayload.h`.
- The 43 two-line `.cpp` include forwarders under `LiberaRuntimeCore/Private/{Fields,Gpu,PointSets}/` derivable from `Core/CMakeLists.txt`.

---

## What must stay, with the reason

Most of the audited code (**16,916 `ENGINE` lines, 77.3%**) belongs in the engine plugins and must stay:

- **Engine GPU execution, memory, and async readback plumbing:** `RDG` passes/uniform buffers in Unreal, `ComputeShader`/`CommandBuffer`/`GraphicsBuffer`/`AsyncGPUReadback` and URP/HDRP passes in Unity, and `RenderingDevice`/`RID`/push-constant/barrier management in Godot (`LiberaGpuAsyncReadback.*`, `LiberaGpuRetirement.cs`, `LiberaFxGodotComputeFiles.*`, `LiberaFxGodotRenderTargetLayerPass.*`).
- **Shader loading, permutation caching, and project-shader hooks:** Consuming `.lsl` shader builds per backend, caching pipelines, and binding engine render targets (`LiberaProjectShaders.*`, `LiberaFxProjectShaders.cs`, `LiberaFxGodotShaderCache.*`, `LiberaFxGodotScreenEffect.*`).
- **Engine object lifecycles, serialization, and scene queries:** `UObject`/`UPROPERTY` assets, `MonoBehaviour`/`[SerializeField]`/`LateUpdate` components, and `GDCLASS`/`ClassDB`/`_notification` nodes for scene lights, water extents, external field colliders, fluid volumes, and point sources (`LiberaWaterExtent.*`, `LiberaFxFieldSource.cs`, `LiberaSceneLight.cs`, `LiberaFxGodotFieldNodes.cpp`, `LiberaFxGodotFluid3DVolume.cpp`, `LiberaFxGodotSceneLight.cpp`, `LiberaFxGodotWaterExtent.cpp`).
- **Boundary coordinate, camera, and depth conversions:** Translating each engine's handedness, unit scale, projection matrices, and reversed-Z/UV conventions into Core's expected frame (`LiberaCameraProjection.h`, `LiberaFxSceneDepth.cs`, `LiberaFxGodotSceneDepth.cpp`).
- **Unreal Core module compilation units:** The 43 `LiberaRuntimeCore/Private/.../*.cpp` include forwarders needed by Unreal Build Tool module boundaries (even if generated).
