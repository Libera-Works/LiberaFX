# LIBERA FX Engine Parity Matrix & Adapter Boundary (C-05 ~ C-11)

This document records the shared C++ Core / GPU Core contracts, engine-specific capability boundaries, and hot-path vs interop usage across **Unity**, **Unreal**, and **Godot**.

## 1. Shared Core Contracts vs Engine Adapter Responsibilities

| Area | Shared Core / Contract | Unity | Unreal | Godot | Notes |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **C-05 Host Quality** | `LbHostSignalContext.h` (`compareHostQuality`, `dispatchQualitySignal`) | `LiberaFxHostQuality.cs` -> `HostQualityTier` | `LiberaQualityContext.cpp` -> `HostQualityTier` | Unsupported (`Unprovided` / `Unknown`) | Never guess tier when engine quality is unmapped. |
| **C-07 Ribbon** | `LbRibbonDraw.cpp` + `LbRibbonAdapter.h` | `LiberaFxRibbon.cs` (`libera_ribbon_adapter_*` C API) | `LiberaRibbonRenderer.h` (`ribbon_adapter`) | `LiberaFxGodotRibbon.cpp` (`ribbon_adapter`) | All three build strips through `ribbon_adapter` (Unity via the C ABI), so validation is Core's. |
| **C-08 Procedural Cache** | `LbProceduralCache.h` (`staticIdentity`, `StaticResourceCache`) | `LiberaFxProceduralResources.cs` (`StaticKey` + `WeakReference`) | `LiberaProceduralScope.cpp` (`StaticResourceCache`) | `LiberaFxGodotProcedural.cpp` (`StaticResourceCache`) | All 3 reject connected inputs, `animatedBase`, modifier time flags, and pixel `time != 0`, and key texture dependencies by slot. |
| **C-09 / C-11 Atlas & Sprite** | `LbParticleAtlas.h`, `LbParticleSprite.cpp`, `LbSceneBindings.h` | C# `ParticleAtlas` / `ParticleSpriteAnimation` (CPU hot-path) + `LiberaFxNative.cs` (`libera_sample_sprite_atlas`) | Direct C++ `ParticleAtlas` / `ParticleSpriteAnimation` / `LbSceneBindings` | Direct C++ `ParticleAtlas` / `ParticleSpriteAnimation` / `LbSceneBindings` | Unity keeps C# per-particle sampling to avoid per-particle P/Invoke overhead; parity is enforced by `--engine-parity`. |
| **#128 Render views** | `LbRenderViews.h` (`cameraDraws`, `stereoCentre`) | `LiberaFxRenderViews.cs` (`LiberaFxRenderViews` tag, `LiberaFxRenderViewFilter` per camera, rules via `libera_render_view_*`) | `LiberaRenderViewTokens.h` (view tokens in `HiddenPrimitives`) + `ULiberaRenderViewsComponent` | `LiberaFxGodotRenderViews.cpp` (view layers 29-32, group `libera_view_<Name>`) | Simulate once, draw per view; VR faces the stereo centre (Unreal GPU option: per eye). |
| **C-10 GPU Package / ABI** | `LbGpuParticleLayout.h` + `LiberaGpu.Core/Model.cs` | `LiberaGpuMetadata.cs` + `LiberaGpuParticleRuntime.cs` | `LiberaGpuEffectRuntime.cpp` / `LiberaGpuState.h` + Core `readGpuPayload` / `readGpuProgram` | Core `LbGpuPayload.h` (`readGpuPayload`) | Shared ABI: stride=80B, uniform=48B, threadsX=64, maxResources=64, `LGPK` v1, metadata v1..3. |

## 2. C-10 GPU Package Capability Boundaries

| Capability / Limit | Shared Spec (`LbGpuParticleLayout.h`) | Unity | Unreal | Godot |
| :--- | :--- | :--- | :--- | :--- |
| **Particle Stride / Uniform ABI** | 80 bytes / 48 bytes (`10` uniforms) | Enforced in `LiberaGpuMetadata.Parse` | Enforced in `LiberaGpuEffectRuntime` | Enforced in Core `readGpuPayload` |
| **LGPK Packet / Max Registers** | Version `1`, `128` registers | Compute shader source export | Compute shader USF + LGPK | LGPK v1, max `128` registers |
| **Max Particle Capacity** | `1,000,000` (Core) / `3,355,443` (Unity) | `1..3,355,443` | `1..1,000,000` | `1..1,000,000` |
| **Fluid 2D Settings** | `LbFluid2D.h` (`validFluid2DSettings`) | `LiberaFluid2DManifestValidation.cs` | Core `readGpuPayload` + `validFluid2DSettings` | Core `readGpuPayload` + `validFluid2DSettings` |
| **World Fields / Topology (#82 W8)** | `LbWorldField*`, `LbRibbonAdapter.h`, shader SDK GpuTopology* / GpuFieldReduce | CPU world Field, Ribbon Draw topologies, GPU topologies (`LiberaGpuTopology`), GPU Field sources (`AsyncGPUReadback`) | Reference implementation (W1–W6) | Same; GPU topologies publish to a Texture2DRD (`gpu-topology-publish`), Field sources use `buffer_get_data_async` |
| **Field2D sampling (ops 52 / 53)** | `LbField.h` descriptor rules; FieldMappings rows 0–3 | `LiberaGpuMetadata.cs` contract + `LiberaGpuParticleRuntime.Fields.cs` | `ReadFieldSlot` + `LiberaGpuParticleDispatch.cpp` (also Fluid 3D volumes) | `readFieldContract` + `updateFieldMappings`; Fluid 3D volumes rejected |
| **Local Field ancestors** | `SpawnableHostEvent.parentInstanceId` (interop event 72 B); payload `ancestorProducers` + `parentScopes` | `LiberaFxRenderScope.TryGetGeneratedOutput` walks parent scopes | `FindAncestorProducer` walks `ParentInstance` | spawn-time `lineage` walk in `LiberaFxGodotGpu.cpp` (Fluid 2D) |
| **Particle Field (#120 phase 2)** | `LbParticleField.h` (fixed-point CIC), `LbWorldFieldGather.cpp`, shader SDK `GpuFieldGather`; C ABI `libera_spawnable_host_set_particle_field_source` / `_particle_field_source_collected` | `LiberaGpuParticleFieldGather.cs` + `LiberaFxRenderScope.ParticleField.cs` (`AsyncGPUReadback`, ring 3), compile-only | `LiberaGpuParticleFieldReadback` + `LiberaSpawnableRenderParticleFields.cpp` (RDG readback, ring 3), compile-only | `LiberaFxGodotGpuParticleField.cpp` (`buffer_clear` + Gather, async download, ring 3), compile-only |
| **Metaball Renderer** | `LbMetaballMesher.h/.cpp` + `GpuMetaball.lsl` | Metadata, Render Graph & CPU payload (`builtin:metaball` / `metaball`), engine render unverified | CPU (`FLiberaNativeRibbonPrimitive`) + GPU (`LiberaGpuMetaballRenderer`), engine render unverified | CPU (`ArrayMesh`) + GPU manifest (`builtin:metaball`), engine render unverified |
