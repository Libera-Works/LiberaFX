# Shared Plugin Code Still Left in Effect Playback

> Written by Gemini on 2026-12-31 at 518a7166de, by reading. A script checked that every file has a row and that the rows add up to the real lines. SAME, ENGINE and CHECK and the lines that go away are judgements:
> look at the code before relying on one. What was checked by hand is in [foundation-2.md](../foundation-2.md), section 2.7.

**Status:** Audit of the 386 effect-playback files listed in its list (components, players, stages, assets, globals, Signals, clips/timelines, C# interop, and Unreal Core wrappers; after [`shared-plugin-code-left.md`](../shared-plugin-code-left.md)).  
**How numbers were gathered:** All 386 files listed in its list (including all 184 `LiberaRuntimeCore` files, all 86 `LiberaRuntimeForUnreal` files, all 74 Unity `.cs` files, and all 42 Godot `.cpp`/`.h`/`.gd` files) are read (`read`). Counts per row in [`left-play.tsv`](left-play.tsv) satisfy `SAME + ENGINE + CHECK = Lines`.

---

## 1. Totals by Engine

| Engine | Files | Lines | `SAME` | `ENGINE` | `CHECK` | `SAME %` | Notes |
|---|---:|---:|---:|---:|---:|---:|---|
| Unreal (`LiberaRuntimeCore`) | 184 | 424 | 0 | 424 | 0 | 0.0% | `LiberaRuntimeCore.Build.cs` (51), `LiberaRuntimeCoreModule.cpp` (9), 182 1–3-line `#include` wrappers |
| Unreal (`LiberaRuntimeForUnreal`) | 86 | 13,956 | 3,346 | 9,424 | 1,186 | 24.0% | Includes 474 `CHECK` lines in `LiberaSpawnableComponentInspection.cpp` and `LiberaRuntimeTypes.h` (499) |
| **Unreal total** | **270** | **14,380** | **3,346** | **9,848** | **1,186** | **23.3%** | |
| **Unity** | **74** | **10,222** | **4,048** | **5,837** | **337** | **39.6%** | `Interop/` (35 files) holds 4,135 lines (`1,366 SAME` / `2,592 ENGINE` / `177 CHECK`) |
| **Godot** | **42** | **8,951** | **2,420** | **5,182** | **1,349** | **27.0%** | Includes `LiberaFxGodotDebugPlayback.h` (923) + `LiberaFxGodotSpawnableDebug.h` (198) (`CHECK`) |
| **Total** | **386** | **33,553** | **9,814** | **20,867** | **2,872** | **29.2%** | |

---

## 2. Top Ten Pieces of Work by `SAME` Lines

Ordered strictly by summed `SAME` lines across all three engines from [`left-play.tsv`](left-play.tsv). "Lines away" subtracts the glue each engine would keep to pack inputs, call Core, unpack results, and forward engine types.

### Rank 1: Effect Playback Lifecycle, Host Setup, Plans, Seeds & Limits (`1,929` `SAME` lines)
*(Unreal `583` / Unity `722` / Godot `624`)*

- **The same decision:** `ChooseSeed` (`Shared`/`TrulyRandom`/`overrideSeed` and re-choosing on package change while Loading); `StartPlayback`/`CreateHost` pipeline (`EffectPlan` `HoldPlan`/`ReadPlanAhead` two-slot `[own, bound]` cache, `Prepared` pool acquire with fallback to direct `SpawnableHost::create`, `applyLimits` merging `RuntimeProfile` limits, `setCoordinateBasis`, `setOrigin`, `reportRenderer` warn-once, `warnOfEmptyValues` warn-once, `checkSignalBindings`, `Player->begin`); `Stop` immediate vs Signal vs pause/finish/tick-to-end; and `LeaveStage`/reparent survival (`OwnerGone`).
- **Where each engine has it:**
  - **Unreal:** `LiberaSpawnableComponent.cpp` (`CreateHost`, `TickComponent`, `Finish`, `LeaveStage`), `LiberaSpawnableComponentPlayback.cpp` (`ChooseSeed`, `Play`, `Restart`, `Stop`, `StartHost`), `LiberaEffectComponent.cpp`, `LiberaEffectFinished.cpp`, `LiberaSpawnableComponentPostProcess.cpp`, `LiberaEffectPackagePlayback.cpp`, `LiberaEffectGpuPlayback.cpp`, `LiberaPreparedPoolLibrary.cpp`.
  - **Unity:** `LiberaFxEffect.cs` (`StartPlayback`, `CreateHost`, `ApplyLimits`, `Advance`, `DrawFrame`), `LiberaFxEffect.State.cs` (`ChooseSeed`, `HoldPlan`, `Play`, `Stop`), `LiberaFxEffect.Events.cs`, `LiberaFxEffect.Finished.cs`, `LiberaFxEffect.FixedStep.cs`, `LiberaFxEffect.PostProcess.cs`, `LiberaFxPreparedRuntime.cs`, `LiberaFxGraphics.cs`.
  - **Godot:** `LiberaFxGodotPlayer.cpp` (`startPlayback`, `advance`, `applyLimits`, `warnOfEmptyValues`, `reportRenderer`, `drawFrame`), `LiberaFxGodotPlayerState.cpp` (`chooseSeed`, `startBytes`, `holdPlan`, `play`, `stopWith`, `stopUnlessBack`), `LiberaFxGodotPlayer.h`, `LiberaFxGodotPlayerBindings.cpp`, `LiberaFxGodotPlayerFinished.cpp`, `LiberaFxGodotPlayerPostProcess.cpp`, `LiberaFxGodotGraphics.h`.
- **What Core has vs. what Core would say instead:** Core already provides `Core/include/liberafx/Player.h` (`libera_player_*`), `Core/include/liberafx/Playback.h` (`libera_prepared_cache_*`, `libera_spawnable_host_set_seed`/`set_renderer`/`copy_renderer_warning`/`finish`/`stop`), `LbEffectPlan.h`, and `LbSpawnableHost.h`. Each engine still writes the host-configuration and seed-selection sequence around them. Adding a single start/prepare helper on `Player` / `EffectPlan` (choosing seed from a Core seed policy, merging `RuntimeProfile` + `EffectPlan` limits, configuring basis/origin/renderer, caching `[own, bound]` plans inside `EffectPlan`, and tracking `told` renderer/no-graphics warnings once per package) removes the three startup copies.
- **Lines away (Unreal / Unity / Godot):** **~290 / ~360 / ~320** (total **~970** net lines away; Core gains **~350–450** C++ lines).
- **Danger:** Medium–high. Scene-tree leave/re-enter timing (`EndPlay`/`stopUnlessBack`/`OnDisable` and Unity edit-mode cleanup) differs by engine.
- **Runs each frame:** Start/stop/seed parts run on play transitions; `advance`/`drawFrame`/`warnOfEmptyValues`/`reportRenderer`/`pollLibraries` run every frame.

---

### Rank 2: Deferred & Validated Game I/O, Signal Bindings & Control Forwarders (`1,639` `SAME` lines)
*(Unreal `686` / Unity `530` / Godot `423`)*

- **The same decision:** Pre-start `keepGameValue` storage + `Fits`/`CheckGameValue`/`TypeName` validation + warn-once `told` tracking until a play starts (`ApplyGameValues` / `ApplyInitialProperties`); folding `signalValue` ports onto Signal port widths in `GetGameIoPorts`; copy-before-iterate `BindSignal`/`UnbindSignal`/`CallSignalBindings`/`CheckSignalBindings`; `isScriptPortName`/`InvokeScriptAction` checks; `Delivery`-token validation on `GetEventProperty`; typed coordinate/vector packing (`TransformValues`, `SetProperty*`, `SendSignal*`); and diff-checking `SharedNameList`.
- **Where each engine has it:**
  - **Unreal:** `LiberaEffectComponentGameIo.cpp`, `LiberaEffectGameValues.cpp`, `LiberaSpawnableComponentControl.cpp`, `LiberaGameIoEvents.cpp`, `LiberaName.cpp`, `LiberaName.h`, `LiberaSharedNameList.h`.
  - **Unity:** `LiberaFxEffect.GameIo.cs`, `LiberaFxEffect.Control.cs`, `LiberaFxEffect.GameValues.cs`, `LiberaFxEffect.SignalBindings.cs`, `LiberaFxEffect.Actions.cs`, `LiberaFxGameIoEvent.Unity.cs`, `LiberaFxName.cs`, `LiberaFxPackageNames.cs`.
  - **Godot:** `LiberaFxGodotPlayerGameIo.cpp`, `LiberaFxGodotPlayerGameValues.cpp`, `LiberaFxGodotPlayerInitial.cpp`, `LiberaFxGodotPlayerSignals.cpp`, `LiberaFxGodotGameIoEvent.h`, `LiberaFxGodotGameValue.h`.
- **What Core has vs. what Core would say instead:** Core already has `Core/include/liberafx/GameIo.h` (`libera_spawnable_host_set_game_property`, `libera_spawnable_host_set_start_game_property`, `libera_spawnable_host_fire_game_signal`, `libera_spawnable_host_fire_game_signal_value`, `libera_spawnable_host_next_game_io_event`, `libera_spawnable_host_game_io_event_property`, plus `_by_id` variants) and `Core/include/liberafx/Package.h` (`libera_package_read_game_io_port`). Core would own pre-start property keeping/validation + warn-once deduplication on `Player` (using `PackageGameIo` port metadata directly), fold `signalValue` width inside `libera_package_read_game_io_port`, and own per-port Output Signal callback bindings (`Bind`/`Unbind`/dead-port warning check) plus `isScriptPortName`. Typed Blueprint/C#/Variant wrapper methods stay `ENGINE`.
- **Lines away (Unreal / Unity / Godot):** **~330 / ~260 / ~220** (total **~810** net lines away; Core gains **~280–360** C++ lines).
- **Danger:** Low–medium. Pre-start initial values (`SetInitialProperty` / `_set`) must stay readable before a host exists (`Loading` or `Idle`).
- **Runs each frame:** Property setters, Signal sends, `SharedNameList::Read`, and `next_game_io_event` run each frame during gameplay; `GetGameIoPorts` / `checkSignalBindings` run at start/load.

---

### Rank 3: Native ABI Mirrors, Constant Tables, Result/GUID Helpers & Packing (`1,198` `SAME` lines)
*(Unreal `128` / Unity `1,070` / Godot `0`; Godot's `guidText` helper is in `LiberaFxGodotLibrary.cpp`, counted in Rank 5)*

- **The same decision:** Hand-written mirrors of Core enum/flag tables (`LIBERA_GPU_*`, `LIBERA_DRAW_*`, `LIBERA_FLUID_*`, `LIBERA_PLAYER_EVENT_*`, `LIBERA_STATE_*`, `ELiberaRuntimeResult`, `ELiberaEffectState`, `ELiberaStateSignalType`), result-code switches (`ToLiberaResult`/`ToNativeResult`), two-pass query/copy array/UTF-8 helpers (`ReadString`/`ReadValues`), 16-byte big-endian GUID byte-swapping/hex formatting (`LiberaNodeIdBytes`/`LiberaNodeIdOf`, `NativePackage::ReadInfo`, `NativeSignal`), `DescribeDependencies` text formatting, `NativeOrigin` basis-matrix caching, `CoordinateBasis::IsValid`, `DrawBatches` power-of-two capacity sizing, and unused `InstanceSession` structs.
- **Where it is:**
  - **Unreal:** `LiberaNativeState.h`, `LiberaRuntimeTypes.h` (`UENUM` mirrors).
  - **Unity:** `LiberaFxNative.cs`, `LiberaFxNativeDescriptions.cs`, `LiberaFxNativePackage.cs`, `LiberaFxNativeTypes.cs`, `LiberaFxNativeOrigin.cs`, `LiberaFxInstanceSession.cs`, `LiberaFxNativeFrameInputs.cs`, `LiberaFxCoordinates.cs`, `LiberaFxCoordinates.Unity.cs`, `LiberaFxNativeGpuWork.cs`, `LiberaFxNativeStateSignals.cs`, `LiberaFxNativeGlobals.cs`, `LiberaFxNativeDrawBatches.cs`, plus the remaining constant/helper files in `Plugins/Unity/Runtime/Interop/` (`LiberaFxNativeFluidField.cs`, `LiberaFxNativeParticleField.cs`, `LiberaFxNativeFluid.cs`, `LiberaFxNativeCpuSpriteGpu.cs`, `LiberaFxNativeParticleSprite.cs`, `LiberaFxNativePlayer.cs`, `LiberaFxNativeRenderViews.cs`, `LiberaFxNativeInstanceMatrix.cs`, `LiberaFxNativePostProcess.cs`, `LiberaFxNativePreview.cs`).
- **What Core has vs. what Core would say instead:** `LiberaNative.generated.cs` already declares the C ABI functions and POD structs, and Core exposes `libera_coordinate_basis`, `libera_gpu_payload_*`, `libera_render_description_*`, and `libera_spawnable_host_*`. Core's C ABI + code generator (§5) can emit the enum/flag constants, managed array/string helpers, and `DescribeDependencies` string formatting, while Core caches `effectToHostMatrix` / `hostOrigin` so C# doesn't re-implement `Origin` caching.
- **Lines away (Unreal / Unity / Godot):** **~40 / ~620 / ~0** from Core/generator overlap on the `SAME` portion (another ~900+ `ENGINE` P/Invoke lines in `LiberaFxNative.cs` / `LiberaFxNativeDescriptions.cs` can be generated — see §5); Core gains **~120–160** lines (plus generator rules).
- **Danger:** Low.
- **Runs each frame:** `NativeOrigin`, `FrameInputs`, `DrawBatches`, and `GpuWork` helpers run each frame; constant tables and `Package` helpers run at load time or statically.

---

### Rank 4: Shared Effect World Orchestration, Stage Delivery, Physics Events & Discontinuity (`1,084` `SAME` lines)
*(Unreal `508` / Unity `385` / Godot `191`)*

- **The same decision:** Per-world singleton creation with `RuntimeProfile` budget & prepared-pool options; tracking mixed `CoordinateBasis` and logging once; `largestDelta` / idle `worldDelta` computation; `Stage::Listen`/`ApplyScopes`/`Tell`/`Leave`/`FrameIsTold` frame sequence; `BeforeBudget` / `ApplyBudgetVisibility` loop; `FieldPhysicsEvent` falloff (`Clamp(1 - dist / radius)`) + `forceMode` `0=attract`/`1=along`/`2=vortex` vector math (`ApplyPhysicsEvents`); `CurrentOwnerParentIdentity` mixing and discontinuity camera/jump forwarding; and field-source velocity finite difference (`(location - Last) / Delta`).
- **Where each engine has it:**
  - **Unreal:** `LiberaSharedEffectWorld.cpp`, `LiberaStage.cpp`, `LiberaFieldComponents.cpp`, `LiberaSpawnableComponentDiscontinuity.cpp`, `LiberaSpawnableComponentPrivate.h`.
  - **Unity:** `LiberaFxSharedSimulation.cs`, `LiberaFxSharedSimulation.Budget.cs`, `LiberaFxStage.cs`, `LiberaFxEffect.Camera.cs`, `LiberaFxEffect.Discontinuity.cs`.
  - **Godot:** `LiberaFxGodot.cpp`, `LiberaFxGodotPlayerBudget.cpp`, `LiberaFxGodotPlayerDiscontinuity.cpp`.
- **What Core has vs. what Core would say instead:** Core has `Core/include/liberafx/Playback.h` (`libera_effect_world_*`), `Core/include/liberafx/Player.h` (`libera_stage_*`), `Core/include/liberafx/Fields.h`, and `LbFrameInputs.h`. Core can compute the resolved physics force/impulse vector on `FieldPhysicsEvent`, move mixed-basis validation and `largestDelta` selection into `EffectWorld`/`Stage`, and run the budget-visibility delta decision directly in `Stage`.
- **Lines away (Unreal / Unity / Godot):** **~210 / ~180 / ~95** (total **~485** net lines away; Core gains **~160–220** C++ lines).
- **Danger:** Medium — Unreal runs `EffectWorld::advance` on an async task (`JoinAdvance`) while game components may leave; Godot folds `Stage` handling into `LiberaFxGodotPlayer.cpp` / `LiberaFxGodot.cpp`.
- **Runs each frame:** **Yes**, every frame.

---

### Rank 5: Package Dependencies, Soft Library Binding, Fit Checks & Resource Keys (`852` `SAME` lines)
*(Unreal `359` / Unity `258` / Godot `235`)*

- **The same decision:** Formatting slot labels and `LibraryFit` error strings (`Output`, `PointKind`, `Attribute` `Float..Float4`); iterating `SoftLibraries` slots, calling `bindLibrary`, and emitting `#581` warn-once + empty Point Set fallback when a bound asset is missing; scanning dependency tables (`Resource` + `Hard`, skipping `builtin:`, warning on name-only cross-engine exports, summarizing counts across `particles`/`fields`/`fluids`/`game`/`points`); checking package bytes (`ValidatePackageBuffer` target engine / GPU scopes); walking scopes for resource keys; and matching `LiberaFxTextureBinding` content hashes (`userPicture || content == definition.Content`).
- **Where each engine has it:**
  - **Unreal:** `LiberaSpawnableAsset.cpp`, `LiberaPackageDependencies.cpp`, `LiberaLibraryBinding.cpp`, `LiberaLibraryAsset.cpp`, `LiberaAssetOverride.cpp`.
  - **Unity:** `LiberaFxEffectAsset.cs`, `LiberaFxEffectAsset.Dependencies.cs`, `LiberaFxEffectAsset.Textures.cs`, `LiberaFxLibraryInterop.cs`, `LiberaFxLibraryAsset.cs`, `LiberaFxScopeKey.cs`.
  - **Godot:** `LiberaFxGodotLibrary.cpp`, `LiberaFxGodotPackageDependencies.cpp`, `liberafx_package.gd`.
- **What Core has vs. what Core would say instead:** `Core/include/liberafx/Package.h` has `read_dependency`, `read_library_slot`, `bind_library`, `read_library_info`, and `LiberaLibraryFit`, leaving every plugin to switch on `LiberaLibraryFit` codes and walk dependency channels. Adding `libera_library_fit_message`, `libera_package_describe_dependencies`, `libera_package_validate_for_engine`, and batch `bind_library_slots` to Core leaves only engine asset lookup (`hasAsset`) in plugins.
- **Lines away (Unreal / Unity / Godot):** **~190 / ~145 / ~135** (total **~470** net lines away; Core gains **~220–280** C++ lines).
- **Danger:** Low.
- **Runs each frame:** **No** (asset import, load, and play setup).

---

### Rank 6: Point Set Meshes, Textures, Skins, Morphs, Curves & Shared Point Sources (`816` `SAME` lines)
*(Unreal `317` / Unity `312` / Godot `187`)*

- **The same decision:** Packing 18-float Point Set vertices with default normal/tangent/UV/color fill, 4-bone normalized skin weights, `256` morph cap, `2048` texture cap, missing-asset warning skip tracking; packing 16-float spline knots + closed-loop end duplication + dirty compare (`SentSplineKnots`); packing 18-float external points; shared point sources synthesizing reserved `"Alive" = 0` columns for missing sockets + warn-once; and `DanglingPatience = 60 / DanglingEvery = 30` shared-point dangling-read warning tracker.
- **Where each engine has it:**
  - **Unreal:** `LiberaSpawnableComponentPointSets.cpp`, `LiberaSpawnableComponentPointSetCurves.cpp`, `LiberaPointSourceComponent.cpp`.
  - **Unity:** `LiberaFxEffect.PointSets.cs`, `LiberaFxEffect.PointSetCurves.cs`, `LiberaFxSharedSimulation.SharedPoints.cs`, `LiberaFxNativeGpuPointSets.cs`, `LiberaFxUnityBindingAsset.cs`.
  - **Godot:** `LiberaFxGodotPlayerPointSets.cpp`, `LiberaFxGodotPlayerPointSetCurves.cpp`. *(Godot has no shared point-source component file in its list.)*
- **What Core has vs. what Core would say instead:** `Core/include/liberafx/PointSets.h` has `set_point_set_mesh`/`_sections`/`_skin`/`_pose`/`_morphs`/`_texture`/`_curve`/`_points` and `set_shared_points` / `dangling_shared_reads`, but requires exact pre-packed 18-float vertices and 16-float closed knots, and leaves dirty checks and dangling timers to engines. Core can accept sparse streams / default-fill in C++, duplicate closed spline tails & diff inside `set_point_set_curve`, enforce the 256-morph / 2048-texture caps uniformly, and run the 60-advance dangling-read timer inside `EffectWorld`.
- **Lines away (Unreal / Unity / Godot):** **~155 / ~150 / ~95** (total **~400** net lines away; Core gains **~180–230** C++ lines). Engine-specific winding flip `(b-a)x(c-a)`, spline tangent scaling (`/3.0`), and BGRA/RGBA reads remain in `ENGINE`.
- **Danger:** Low–medium. Coordinate conversions and winding must stay unambiguous between engine and Core.
- **Runs each frame:** Poses, moving curves, and point sources run **each frame**; mesh/texture baking and upload run once per change/load.

---

### Rank 7: Global Game I/O Store, Basis Adoption, Signal Dispatch & State Signals (`710` `SAME` lines)
*(Unreal `213` / Unity `288` / Godot `209`)*

- **The same decision:** Lazy `GlobalGameIo` creation with project block loading (`globals-list`) and error formatting; `AdoptBasis` + mixed-basis check/warning; `Join` checking `typeMismatches`; `Say` warn-once `Told` set per GUID for `NodeNotFound`/`InvalidValueType`; `BindSignal`/`UnbindSignal` deduplication & copy-on-write dispatch; `TellSignal` constructing event + checking `Delivery` token; and `FindEffect` resolving `EffectId` back to the host component.
- **Where each engine has it:**
  - **Unreal:** `LiberaGlobalGameIo.cpp`, `LiberaStateSignals.cpp`.
  - **Unity:** `LiberaFxGlobals.cs`, `LiberaFxGlobals.Signals.cs`, `LiberaFxGlobals.States.cs`.
  - **Godot:** `LiberaFxGodotGlobals.cpp`, `LiberaFxGodotGlobals.h`, `LiberaFxGodotStateSignals.cpp`, `LiberaFxGodotProjectFile.h`.
- **What Core has vs. what Core would say instead:** `Core/include/liberafx/GlobalGameIo.h` (`libera_global_io_*`, `global_io_mismatches`) and `Core/include/liberafx/StateSignals.h`. Core can fold `AdoptBasis` mixed-basis detection, `Join` mismatch warning text, warn-once GUID tracking, and global signal subscription checks into `GlobalGameIo` (`LbGlobalGameIo`), leaving only mutexes and native delegate invocation in engines.
- **Lines away (Unreal / Unity / Godot):** **~115 / ~155 / ~110** (total **~380** net lines away; Core gains **~140–190** C++ lines).
- **Danger:** Low.
- **Runs each frame:** Property updates and Signal events run **each frame** when used; `AdoptBasis`/`Join` run at effect start.

---

### Rank 8: Clips, Sequencer / Timeline & Editor Scrubbing (`410` `SAME` lines)
*(Unreal `112` / Unity `94` / Godot `204`)*

- **The same decision:** Evaluating clips with `Tolerance = 1e-4`, detecting sub-frame `passed`/`playedOverRange`, distinguishing natural `ReachedEnd` vs `Jumped` vs `Interrupted` (`WasAtEnd` / `keyedClipEnd`), computing normalized `Progress` `[0,1]`, running `OnEffectEnding` then choosing `RemoveAtOnce ? Stop : Finish`, and accumulating `LongestPreviewStep = 1/30` steps for editor scrubbing (`Show` / `previewClip`).
- **Where each engine has it:**
  - **Unreal:** `LiberaEffectTrackTemplate.cpp`.
  - **Unity:** `LiberaFxEffectPlayable.cs`, `LiberaFxClipEnd.cs`.
  - **Godot:** `LiberaFxGodotPlayerClip.cpp`.
- **What Core has vs. what Core would say instead:** `Core/include/liberafx/Playback.h` has `libera_preview_time_step` (used only by Unity `NativePreview`), while **nothing in Core tracks clip ranges or end reasons**. Adding a small C++ / C-ABI `ClipTracker` (taking current time, clip `[start, end]`, playing flag, looping flag and returning `{start, finish, stop, reason, progress, previewStep}`) replaces all three state machines and enum copies.
- **Lines away (Unreal / Unity / Godot):** **~65 / ~50 / ~125** (total **~240** net lines away; Core gains **~100–130** C++ lines).
- **Danger:** Low. Sequencer (`MovieScene`), Timeline (`PlayableBehaviour`), and `AnimationPlayer` track hooks stay in `ENGINE`.
- **Runs each frame:** **Yes**, every frame the sequence or preview evaluates.

---

### Rank 9: Bone Slots & Skeletal Follower Management (`393` `SAME` lines)
*(Unreal `124` / Unity `135` / Godot `134`)*

- **The same decision:** Merging user-configured `BoneSlots` with `packageBoneSlots`, polling missing skeleton bones up to `LookAgain = 30` advances (`MissingBoneLookupTries`), packing 3x4 affine matrices with degenerate-axis scale handling (`PutBoneSlotMatrix`), clearing removed slots, and tracking bone-follower attachments until bones leave or finish.
- **Where each engine has it:**
  - **Unreal:** `LiberaSpawnableComponentBoneSlots.cpp`.
  - **Unity:** `LiberaFxEffect.BoneSlots.cs`.
  - **Godot:** `LiberaFxGodotPlayerBoneSlots.cpp`.
- **What Core has vs. what Core would say instead:** `Core/include/liberafx/PointSets.h` (`point_set_bone_slots`, `set_point_set_bones`, `point_set_bone_turns`, `set_point_set_bone_pose`). Moving slot merge state, the 30-frame retry countdown, stale-slot diffing, and 3x4 transpose/pack into `SpawnableHost` lets each engine just resolve socket names and pass raw bone transforms.
- **Lines away (Unreal / Unity / Godot):** **~65 / ~70 / ~70** (total **~205** net lines away; Core gains **~80–110** C++ lines).
- **Danger:** Low. Engine component/bone attachment remains `ENGINE`.
- **Runs each frame:** **Yes**, on ticks where an effect has active bone slots or bone followers.

---

### Rank 10: Game Tags Query, Hiding/Freezing/Stopping & Time Source Delta (`312` `SAME` lines)
*(Unreal `96` / Unity `118` / Godot `98`)*

- **The same decision:** Walking playing effects to match asset + component tags (`Matching`), reporting `Stop` counts (`matched`, `killed`, `signalled`), refreshing visibility immediately on `Hide`/`HideAndFreeze`/`Show`, and tracking unscaled delta time in `TimeSourceDelta`.
- **Where each engine has it:**
  - **Unreal:** `LiberaSpawnableComponentGameTags.cpp`.
  - **Unity:** `LiberaFxGameTags.cs`.
  - **Godot:** `LiberaFxGodotPlayerGameTags.cpp`.
- **What Core has vs. what Core would say instead:** `Core/include/liberafx/GameIo.h` (`LiberaTagQuery`, `libera_effect_world_find_by_game_tags`, `libera_effect_world_apply_game_tags`). Having Core's `Stage` / `EffectWorld` execute `applyGameTagOperation` directly and return `{matched, killed, signalled}` eliminates the per-engine `Playing` list scans and stop-accounting copies.
- **Lines away (Unreal / Unity / Godot):** **~50 / ~60 / ~50** (total **~160** net lines away; Core gains **~60–85** C++ lines).
- **Danger:** Low.
- **Runs each frame:** `Hide`/`Show`/`Stop` run on game calls; `TimeSourceDelta` runs **each frame** when active.

*(Just outside Top 10: Quality Tier & Platform Profiles `212` `SAME` lines across `LiberaQualityContext.cpp`, `LiberaQualityLibrary.cpp`, `LiberaFxHostQuality.cs`, `LiberaFxRuntimeProfile.cs`, `LiberaFxGodotQuality.cpp`, `LiberaFxGodotQuality.h`; Random Seed Source `136` `SAME` lines across `LiberaRandom.cpp`, `LiberaFxRandom.cs`, `LiberaFxGodotRandom.cpp`, `LiberaFxGodotRandom.h`.)*

---

## 3. Whole Files That Could Go Away Altogether

1. `Plugins/Unity/Runtime/Interop/LiberaFxNativeSharedPoints.cs` (**6 lines**): Empty `namespace LiberaFx.Unity {}`.
2. `Plugins/Unity/Runtime/Interop/LiberaFxNativeParticleSprite.cs` (**10 lines**): Two constants that `LiberaFxParticleSpriteAnimation.cs` uses; they can move there.
3. `Plugins/Unity/Runtime/Interop/LiberaFxInstanceSession.cs` (**63 lines**): **Must stay for now:** the live game session uses its structs, and nine files use `UnityInstanceSession` (checked by hand).
4. `Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaRuntimeForUnreal/Private/Transport/LiberaSlotCopies.h` (**10 lines**) and `LiberaEffectPackagePlayback.cpp` (**397 lines**): Exists only to mirror settings and forward calls between `ULiberaEffectComponent` and `ULiberaSpawnableComponent` (if merged into one component, as in Unity and Godot).
5. **Unity constant-only files:** `LiberaFxNativePlayer.cs` (25), `LiberaFxNativeStateSignals.cs` (37), `LiberaFxNativeCpuSpriteGpu.cs` (18), `LiberaFxNativeFluid.cs` (34) could all go if their constants were emitted into `LiberaNative.generated.cs`.

*(Note: the 182 tiny `#include` `.cpp` files in `Plugins/Unreal/.../Source/LiberaRuntimeCore/Private/` (`364` lines) are `ENGINE` trampolines required by Unreal Build Tool while `LiberaRuntimeCore` compiles Core sources directly instead of linking a library.)*

---

## 4. Code That Nobody Calls

- None found. (Two that were named here are in use; checked by hand.)
- **Test-only / debug-only code (`2,872` `CHECK` lines in [`left-play.tsv`](left-play.tsv), unused in shipping game playback):**
  - Unreal `LiberaSpawnableComponentInspection.cpp` (`474 CHECK` lines), `LiberaHandoffTimings.h` (`59`), `LiberaExecutionDebugAdapter.h` (`6`), `LiberaSlotCopies.h` (`10`), `BeginPreviewForTest` / `ReadPhysicsEventsForTest` / `SetImageForTest` / `SharedEffectWorld` counters.
  - Godot `LiberaFxGodotDebugPlayback.h` (`873 CHECK` lines), `LiberaFxGodotSpawnableDebug.h` (`180 CHECK` lines), `_test_*` bindings guarded by `LIBERAFX_GODOT_TEST_HOOKS` in `LiberaFxGodotPlayerBindings.cpp` (`160 CHECK` lines), and `set_scene_depth_for_test` (`LiberaFxGodot.cpp`).
  - Unity `LiberaFxExecutionDebugger.cs` (`38`), `ReferencePointSetParticles` / `ReferencePointSetTopology` (`35` lines in `LiberaFxNativeGpuPointSets.cs`), `CpuParticleRead*` in `LiberaFxNative.cs`, and `RendererForVerification` / `PreparedPools` stats.

---

## 5. Hand-Written Code That a Generator Could Write

1. **Unity C# native wrappers & constant tables (`~1,200+` lines):**
   - `LiberaFxNativeDescriptions.cs` (604 lines): hand-copies `LIBERA_GPU_*` / `LIBERA_DRAW_*` enum flags from `Gpu.h` / `renderer/Draw.h` and wraps `libera_gpu_payload_*` / `libera_render_description_*` calls with identical `ReadString`/`ReadValues` boilerplate.
   - `LiberaFxNative.cs` (1,267 lines): wraps `LiberaNative.generated.cs` P/Invoke entry points with repetitive `fixed` pinning, UTF-8 byte encoding, and two-pass query/copy loops.
   - `LiberaFxNativeStateSignals.cs`, `LiberaFxNativeFluid.cs`, `LiberaFxNativePlayer.cs`, `LiberaFxNativeCpuSpriteGpu.cs`, `LiberaFxNativeTypes.cs`: hand-copied Core enum constants and `StructLayout` mirrors. Extending the `LiberaNative.generated.cs` generator to emit typed `Span`/string/array helpers and Core constants replaces most of these files.
2. **Unreal result/enum & typed Game I/O forwarders (`~250–350` lines):**
   - `LiberaNativeState.h` (82): hand-written `ToLiberaResult` / `ToNativeResult` switches and big-endian `FGuid` byte converters; `LiberaRuntimeTypes.h` `UENUM` mirrors.
   - Repetitive `Float`/`Bool`/`Color`/`Location`/`Transform`/`Spatial`/`Values` forwarding overloads in `LiberaEffectComponentGameIo.cpp`, `LiberaName.cpp` / `LiberaName.h`, `LiberaGlobalGameIo.cpp`, and `LiberaFxEffect.GameIo.cs` (the same pattern as the per-project generated globals header described in `LiberaGlobalGameIo.h`).

---

## 6. What Must Stay in a Plugin, and Why

1. **Engine component lifecycles & scene-tree attachment:** `UActorComponent`/`AActor`/`UGameInstanceSubsystem` (`LiberaEffectComponent`, `LiberaSpawnableComponent`, `LiberaEffectActor`), Unity `MonoBehaviour`/`ScriptableObject`/`PlayableBehaviour` (`LiberaFxEffect`, `LiberaEditModeEffects`), and Godot `Node3D`/`ClassDB`/`ResourceFormatLoader` (`LiberaFxGodotPlayer`). Each engine owns tick order, scene entry/exit, destroy, and undo hooks.
2. **Engine reflection, inspector properties & asset serialization:** Unreal `UENUM`/`USTRUCT`/`UPROPERTY`/`UFUNCTION` headers (`LiberaEffectComponent.h`, `LiberaSpawnableComponent.h`, `LiberaRuntimeTypes.h`, `LiberaGlobalGameIo.h`, `LiberaSpawnableAsset.h`), Unity `[SerializeField]`/`LazyLoadReference<T>` (`LiberaFxEffectAsset`), Godot `_bind_methods`/`_get_property_list`, and module build/startup files (`LiberaRuntimeCore.Build.cs`, `LiberaRuntimeForUnreal.Build.cs`, `LiberaRuntimeCoreModule.cpp`, `LiberaRuntimeForUnrealModule.cpp`).
3. **Engine asset extraction & convention conversions:** Mesh/skeleton/texture readers (`ReadMeshDescription`, `ReadRenderData`, `ReadSkeletalModel`, winding flip `(b-a)x(c-a)`, BGRA->RGBA swizzle, spline tangent `/3.0` + arrive negation, Unity `Mesh.vertices`/`BoneWeight`/`Texture2D`, Godot `ArrayMesh`/`Skeleton3D`/`Image::FORMAT_RGBA8`) and `BoneSlots` skeleton attachment (`FollowBonePose` / `BoneAttachment3D`).
4. **Cameras, RenderViews, physics bodies & ViewPlace:** Sampling active camera/scene-capture views (`SampleLiberaGameView`, `LiberaRenderViewsComponent`, `LiberaFxEffect.Camera`), pushing engine rigid bodies (`UPrimitiveComponent`, `Rigidbody`, `RigidBody3D`), `FieldSource`/`FieldReceiver` component transforms, and Godot's 2D-to-3D `ViewPlace` layout (`LiberaFxGodotViewPlace.cpp`, `LiberaFxGodotViewPlaceLayout.cpp`).
5. **Engine thread pools, locks & script callbacks:** `FLiberaTaskScheduler` (UE `ParallelFor`/TaskGraph), `LiberaFxWorkerThreads` (.NET `Thread`), `LiberaFxGodotThreads` (`WorkerThreadPool`), and `liberafx_parameter_node.gd` (`VisualShaderNodeCustom`).
