# LIBERA FX Runtime & Engine Adapter Boundaries

This document records the responsibility split between `Runtime/Core` (shared engine-independent semantics, validation, and math) and the three engine adapters (`Unity`, `Unreal`, `Godot`), addressing the commonization audit items **C-01 through C-06**.

## 1. Shared Core vs. Engine Adapter Responsibilities

| Feature / Subsystem | Shared Core (`Runtime/Core`, `Runtime/include`, `Runtime/Shared`) | Engine Adapters (`Unity`, `Unreal`, `Godot`) |
| --- | --- | --- |
| **Coordinate Basis** | `LbCoordinateBasis` (canonical Y-up, metres, right/left-handed conversions) | Engine-specific `FVector`/`Vector3` conversions calling Core |
| **CPU Particle Simulation** | `LbCpuParticle*` VM, batch executor, `MeshEmissionSurface` (surface & vertex sampling) | Engine-native batch submission (Unity combined mesh, Unreal instanced primitives, Godot MultiMesh) |
| **Particle Topology foundation** | `LbTopology.h` provides caller-owned CPU topology snapshots, builders, queries and distance operations; `LbTopologyPaths.h` extracts directed, acyclic paths. See the [topology](../Runtime/Core/Topology.txt) and [path](../Runtime/TOPOLOGY-PATHS.txt) contracts for identity and limits. | This foundation alone does not provide authoring, Ribbon rendering or a GPU backend in any engine. |
| **Spawnable & Effect Lifecycle** | `SpawnableHost`, `GeneratorPool`, `EffectWorld` | Engine component/actor lifecycle (`LiberaFxSpawnableComponent`, `ALibraEffectActor`, `LibraFxPlayer`) |
| **Particle Atlas (C-01)** | `ParticleAtlas` (`LbParticleAtlas.h`); Unreal & Godot call C++ directly | Unity keeps managed `ParticleAtlas` (`LiberaFxParticleAtlas.cs`) to avoid per-particle P/Invoke; parity is enforced by matching test vectors in `Runtime/tests/CpuParticleTests.cpp` and `Tests/ParticleAtlasTests.cs` |
| **Particle Sprite Animation (C-02)** | `ParticleSpriteAnimation` (`LbParticleSprite.h/.cpp`); Unreal & Godot call C++ directly | Unity keeps managed `ParticleSpriteAnimation` (`LiberaFxParticleSpriteAnimation.cs`) for CPU/GPU batching; parity is enforced by matching test vectors in `Runtime/tests/ParticleSpriteTests.cpp` and `Tests/ParticleSpriteAnimationTests.cs` |
| **Fluid 2D Settings & Plan (C-03)** | `Fluid2DSettings`, `validFluid2DSettings()`, `makeFluid2DPlan()` (`LbFluid2D.h`), and C# `Fluid2DCompiler.Validate()` | JSON parsing & resource binding per engine; Unreal & Godot call `validFluid2DSettings()`, and Unity `LibraFluid2DManifestValidation` enforces the same field & range contract |
| **Procedural Shaders (C-04)** | Canonical source in `Runtime/Shared/Shaders/Procedural/LibraProcedural.compute`; generated via `Runtime/tools/Generate-ProceduralShaders.ps1` | Generated outputs in Unity (`.compute`), Unreal (`.usf`), and Godot (`LibraProceduralShaderSource.h`) |
| **Host Quality Signal (C-05)** | `HostQualitySnapshot`, `compareHostQuality()`, `dispatchQualitySignal()` (`LbHostSignalContext.h`) | Unity maps `QualitySettings`; Unreal maps `EffectsQuality`; Godot has no single built-in Effects Quality tier and explicitly publishes `HostQualityAvailability::Unprovided` |
| **Preview Connection Invitation** | `LbPreviewConnectionInvitation.h/.cpp` | Thin transport/discovery wrappers (`LibraPreviewConnectionInvitation.cpp`, Unity/Godot adapters) |
| **GPU Buffers, Textures, Render Thread, Asset Loading** | Not shared | Intentionally owned by each adapter (RHI / RenderingDevice / Unity CommandBuffer, UObject/Resource lifetime) |

The CPU topology snapshot has an opt-in C ABI and Unity managed binding with
caller-owned buffers and explicit host generation. This does not connect
topology to a Unity renderer, nor establish Unreal/Godot integration. The ABI
and Unity binding still require build and execution verification.

## 2. Verification Commands

- **C++ Runtime & Parity Tests**: `ctest --test-dir <build> -C Release --output-on-failure`
- **C# Parity & Smoke Tests**: `dotnet run --project Tests/CommentImageSmokeTests.csproj` and `--cpu-particles`
- **Procedural Shader Drift Check**: `pwsh -File Runtime/tools/Generate-ProceduralShaders.ps1 -Verify`
