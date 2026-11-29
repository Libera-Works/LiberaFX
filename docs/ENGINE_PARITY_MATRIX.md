# LIBERA FX Engine Parity Matrix & Adapter Boundary (C-05 ~ C-11)

This document records the shared C++ Core / GPU Core contracts, engine-specific capability boundaries, and hot-path vs interop usage across **Unity**, **Unreal**, and **Godot**.

## 1. Shared Core Contracts vs Engine Adapter Responsibilities

| Area | Shared Core / Contract | Unity | Unreal | Godot | Notes |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **C-05 Host Quality** | `LbHostSignalContext.h` (`compareHostQuality`, `dispatchQualitySignal`) | `LiberaFxHostQuality.cs` -> `HostQualityTier` | `LibraQualityContext.cpp` -> `HostQualityTier` | Unsupported (`Unprovided` / `Unknown`) | Never guess tier when engine quality is unmapped. |
| **C-07 Flexible Plane** | `LbFlexiblePlaneDraw.cpp` + `LbFlexiblePlaneAdapter.h` | `LiberaFxFlexiblePlane.cs` + `libra_flexible_*` C API | `LibraFlexiblePlaneRenderer.h` (`flexible_adapter`) | `LibraFxGodotFlexiblePlane.cpp` (`flexible_adapter`) | Unity validates inputs (<=256, non-empty ID, history=5 inputs, points 2..64) identically to `flexible_adapter::validate()`. |
| **C-08 Procedural Cache** | `LbProceduralCache.h` (`staticIdentity`, `StaticResourceCache`) | `LiberaFxProceduralResources.cs` (`StaticKey` + `WeakReference`) | `LibraProceduralScope.cpp` (`StaticResourceCache`) | `LibraFxGodotProcedural.cpp` (`StaticResourceCache`) | All 3 reject connected inputs, `animatedBase`, modifier time flags, and pixel `time != 0`, and key texture dependencies by slot. |
| **C-09 / C-11 Atlas & Sprite** | `LbParticleAtlas.h`, `LbParticleSprite.cpp`, `LbSceneBindings.h` | C# `ParticleAtlas` / `ParticleSpriteAnimation` (CPU hot-path) + `LiberaFxNative.cs` (`libra_sample_sprite_atlas`) | Direct C++ `ParticleAtlas` / `ParticleSpriteAnimation` / `LbSceneBindings` | Direct C++ `ParticleAtlas` / `ParticleSpriteAnimation` / `LbSceneBindings` | Unity keeps C# per-particle sampling to avoid per-particle P/Invoke overhead; parity is enforced by `--engine-parity`. |
| **C-10 GPU Package / ABI** | `LbGpuParticleLayout.h` + `LibraGpu.Core/Model.cs` | `LibraGpuMetadata.cs` + `LibraGpuParticleRuntime.cs` | `LibraGpuEffectRuntime.cpp` + `LibraFluid2DJson.h` | `LibraFxGodotGpuManifest.cpp` | Shared ABI: stride=80B, uniform=48B, threadsX=64, maxResources=64, `LGPK` v1, metadata v1..3. |

## 2. C-10 GPU Package Capability Boundaries

| Capability / Limit | Shared Spec (`LbGpuParticleLayout.h`) | Unity | Unreal | Godot |
| :--- | :--- | :--- | :--- | :--- |
| **Particle Stride / Uniform ABI** | 80 bytes / 48 bytes (`10` uniforms) | Enforced in `LibraGpuMetadata.Parse` | Enforced in `LibraGpuEffectRuntime` | Enforced in `LibraFxGodotGpuManifest.cpp` |
| **LGPK Packet / Max Registers** | Version `1`, `128` registers | Compute shader source export | Compute shader USF + LGPK | LGPK v1, max `128` registers |
| **Max Particle Capacity** | `1,000,000` (Core) / `3,355,443` (Unity) | `1..3,355,443` | `1..1,000,000` | `1..1,000,000` |
| **Fluid 2D Settings** | `LbFluid2D.h` (`validFluid2DSettings`) | `LibraFluid2DManifestValidation.cs` | `LibraFluid2DJson.h` + `validFluid2DSettings` | `LibraFxGodotGpuManifest.cpp` + `validFluid2DSettings` |
