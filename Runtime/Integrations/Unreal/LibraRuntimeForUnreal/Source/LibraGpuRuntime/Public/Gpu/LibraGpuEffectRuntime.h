#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include <memory>
#include "liberafx/LbCoordinateBasis.h"
#include "LibraGpuEffectRuntime.generated.h"

class AActor;
class UTexture;
class ULibraFluidOutputTexture;
class ULibraGpuEffectAsset;
struct FLibraGpuState;
struct FLibraGpuFieldSource;
struct FLibraGpuFluid2DConfiguration;
struct FStreamableHandle;
class FLibraGpuViewExtension;
class ISceneViewExtension;
struct FLibraProceduralMaterialBinding;
struct FLibraGpuRibbonMaterialApproval;
struct FLibraGpuRibbonPreviewApproval;
namespace liberafx::gpu { struct Fluid2DSettings; }

UCLASS(Transient)
class LIBRAGPURUNTIME_API ULibraGpuEffectRuntime : public UObject
{
    GENERATED_BODY()

public:
    ULibraGpuEffectRuntime();
    virtual ~ULibraGpuEffectRuntime() override;

    void Initialize(AActor* owner);
    void Tick(float deltaTime) { Tick(deltaTime, deltaTime); }
    // emissionDelta (clamped to deltaTime) limits continuous births to the part
    // of the step before the owning scope's emission end.
    void Tick(float deltaTime, float emissionDelta);

    UPROPERTY(Transient)
    TObjectPtr<ULibraGpuEffectAsset> Effect;

    UPROPERTY(Transient)
    TSoftObjectPtr<ULibraGpuEffectAsset> SoftEffect;

    bool bAutoPlay = true;

    float SpawnPerSecond = 100;

    int32 EmitterSeed = 1;

    bool bIsPlaying = false;

    FString LastError;

    FBox LocalPreviewBounds = FBox(ForceInit);

    bool GetPreviewBounds(FBox& outBounds) const;
    bool HasRuntimeState() const { return State.IsValid(); }
    // SceneCapture components explicitly opt in to this billboard extension.
    TSharedPtr<ISceneViewExtension, ESPMode::ThreadSafe> GetSceneViewExtension() const;
    double GetSimulationTime() const;

    bool SetEffect(ULibraGpuEffectAsset* newEffect);
    // Native/private only. Success admits initialization recording, not GPU
    // completion or a Host ACK. Missing/stale shader approval closes the scope.
    bool BeginPrivateRibbon(ULibraGpuEffectAsset* effect,
        const FLibraGpuRibbonMaterialApproval& approval);
    // GT observation of asynchronous initialization/producer/material failure.
    // Ready means initialization recorded on RT, never pixels or gameplay ACK.
    bool GetPrivateRibbonFailure(FString& error) const;
    bool IsPrivateRibbonMaterialReady() const;
    // Complete GT snapshot for the next private World producer. Position is a
    // spawn default / explicit uniform, never an offset on authored Position
    // writes or committed particles/history. Rows are independent uniforms.
    bool SetPrivateRibbonEmitterInputs(const FVector3f& position, const FMatrix44f& rows);
    // Cooked material only. Validate scope/material and snapshot visibility. Each real
    // view derives camera-facing geometry/bounds from the last immutable GPU
    // cohort; no Tick, clock, birth, Trail append, counter or readback.
    bool RefreshPrivateRibbonPresentation();
    bool BeginPrivateRibbonPreview(ULibraGpuEffectAsset* effect,
        const FLibraGpuRibbonPreviewApproval& approval);
    bool IsPrivateRibbonPreviewReady() const;

    bool ConfigureEmitter(float emitterSpawnRate, int32 seed, bool canonicalSimulation = false);
    bool SetDynamicSpawnRate(double rate);

    // Fluid scopes use the shipped LibraFluid2D global shader and an engine-owned
    // RGBA16F output texture. No author-created component or user shader is used.
    bool SetFluid2D(const liberafx::gpu::Fluid2DSettings& settings, float sizeScale,
        const FMatrix44f& localToWorld, bool visible, bool automaticPlane = true);
    bool BindGeneratedTexture(const FString& resourceId, ULibraGpuEffectRuntime* producer, const FString& outputId);
    bool SetFluidPresentation(const FMatrix44f& localToWorld, bool visible);
    bool IsFluid2D() const;
    UTexture* GetFluidOutputTexture(const FString& outputId);

    // Updates billboard placement only. Compute dispatches and particle storage
    // continue to use their original simulation-space positions.
    bool SetDrawTransform(const FMatrix44f& drawTransform, bool connected);
    // Effect coordinate basis used by Render Graphs: the view is converted into effect space and
    // the outputs back to Unreal space. Without it, effect space is Unreal world space.
    bool SetRenderBasis(const liberafx::CoordinateBasis& basis);
    bool SetEmitterTransform(const FMatrix44f& matrix);
    // W6-1: the effect's World Field bindings packed for the GPU (world_field::pack layout),
    // as of the native advance that precedes this tick. Null or empty clears them.
    void SetWorldFieldData(const uint32* words, int32 count);
    // W6-3: the program's World Field source (tags, cell), or null. While enabled (a Field
    // collected the tags in the last advance) each step reduces the particles on the GPU and
    // queues an async readback; ConsumeFieldPoints returns the newest finished one once:
    // xyz triples in effect space, a stable cell id per point and how many steps late it is.
    const FLibraGpuFieldSource* GetFieldSource() const;
    void SetFieldReduceEnabled(bool enabled);
    bool ConsumeFieldPoints(TArray<double>& points, TArray<uint64>& ids, int32& latencySteps);
    void QueueBurst(uint32 count);
    void ClearPendingBursts();
    bool SetProceduralMaterial(const FLibraProceduralMaterialBinding& binding, const FString& flowId = FString());

    void LoadSoftEffect();

    bool Play();

    void Pause();

    void Stop();

    bool ResetEffect();

#if !UE_BUILD_SHIPPING
    // Explicit development-only diagnostic; never used by gameplay rendering.
    bool VerifyGpuSmoke(FString& report);
    // Tests: copies the first `count` 80-byte particles (position/age, velocity/lifetime,
    // color, size/rotation, seed/alive) of the live buffer to the CPU.
    bool ReadParticlesForTest(int32 count, TArray<uint8>& bytes, FString& report);
    // Tests (W6-2): topology `index`'s counters (points, segments; 4..7 the draw arguments) and its
    // first `pointCount` built points (3 float4 each: position + width, color, u / along / strip).
    int32 GetTopologyCount() const;
    bool ReadTopologyForTest(int32 index, int32 pointCount, TArray<uint32>& counters, TArray<FVector4f>& points, FString& report);
    bool VerifyGeneratedTextureFramebuffer(FString& report);
    bool VerifyFluid2DReadback(TArray<FLinearColor>& pixels, FString& report);
    bool VerifyFluid2DSettings(uint32 width, uint32 height, uint32 pressureIterations);
    bool VerifyFluid2DPresentation(const FMatrix44f& localToWorld, bool visible);
#endif

    virtual void BeginDestroy() override;

private:
    void InvalidateParticleScope();
    bool RejectSelectedMutation();
    void TickGpuRibbonPlayback(float deltaTime,float emissionDelta);
#if WITH_DEV_AUTOMATION_TESTS
    bool BeginSelectedVerification(bool lifecycleEvents = false, bool gpuRibbon = false,
        std::shared_ptr<void> physicalBudget = {});
    // Private offscreen GPU-only presentation; CPU Host/events remain unadvanced.
    bool VerifyGpuRibbonPresentation(bool validation = false, bool cross = false,
        bool profile = false, bool wave = false, bool trail = false);
    // PRIVATE explicit sequential-root policy; no authored branch/Host events.
    // Ordinary Tick drives this adapter after opt-in. Not Blueprint/capability exposure.
    bool BeginGpuRibbonPlaybackVerification();
    void TickSelectedVerification(float deltaTime, float emissionDelta, bool forceRoot = false,
        bool lifecyclePulse = false);
    bool RejectNextSelectedForVerification = false;
    friend class FLibraGpuScopeLifetimeTest;
    friend class FLibraGpuRibbonPlaybackTest;
    friend class FLibraGpuCrossPresentationTest;
    friend class FLibraGpuDefaultEmitterRendererTest;
    friend class FLibraGpuFluid2DExecutionTest;
    friend class FLibraGpuFluid2DVorticityTest;
    friend class FLibraGpuFluid2DModelsTest;
    friend class FLibraGpuFluid2DFieldConsumersTest;
#endif
    UPROPERTY(Transient)
    TArray<TObjectPtr<ULibraFluidOutputTexture>> FluidOutputTextures;
    TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe> State;
    TSharedPtr<FLibraGpuFluid2DConfiguration, ESPMode::ThreadSafe> FluidConfiguration;
    TSharedPtr<FLibraGpuViewExtension, ESPMode::ThreadSafe> ViewExtension;
    TSharedPtr<FStreamableHandle> LoadHandle;
    TWeakObjectPtr<AActor> Owner;
    uint64 LoadGeneration = 0;
    uint32 SpawnCursor = 0;
    uint32 FrameIndex = 0;
    double Elapsed = 0;
    double SpawnRemainder = 0;
    double DynamicSpawnRate = -1;
    uint32 PendingBurst = 0;
    FMatrix44f DrawTransform = FMatrix44f::Identity;
    FMatrix44f EmitterTransform = FMatrix44f::Identity;
    TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe> WorldFieldData;
    FMatrix44f AuthoredDrawTransform = FMatrix44f::Identity;
    bool bHasDrawTransform = false;
    bool bCanonicalSimulation = false;
    bool bHasRenderBasis = false;
    liberafx::CoordinateBasis RenderBasis{};
    FMatrix44f RenderEffectToHost = FMatrix44f::Identity;
    TMap<FString, TWeakPtr<FLibraGpuState, ESPMode::ThreadSafe>> GeneratedTextureSources;
};
