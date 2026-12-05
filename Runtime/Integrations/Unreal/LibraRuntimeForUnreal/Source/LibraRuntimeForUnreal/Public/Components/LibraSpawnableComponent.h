#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LibraRuntimeTypes.h"
#include <memory>
#include <cstddef>
#include "LibraSpawnableComponent.generated.h"

namespace liberafx { class SpawnableHost; class SpawnableHostPool; struct SpawnableScope; struct CpuParticleSnapshot; struct CpuParticleTiming; struct CoordinateBasis; struct RenderParticle; namespace host { struct ParameterDeltaUpdate; } }
class ULibraSpawnableAsset;
class ULibraRibbonProjectAuthority;
class UCameraComponent;
class UMaterialInterface;
class UWorld;
class FLibraSpawnableRenderState;
class FLibraSpawnableDebugState;
class FLibraSkeletalPoseRuntime;
class FLibraCpuRibbonComponentState;
class FLibraCpuSpriteTopologyState;
struct LibraParticleMaterialValues;

// Keep deletion of these private runtime types out of the UHT-generated
// vtable-helper translation unit, where only forward declarations are visible.
struct FLibraSpawnableHostDeleter
{
    std::shared_ptr<liberafx::SpawnableHostPool> Pool;
    uint32 LeaseSlot = UINT32_MAX;
    uint64 LeaseGeneration = 0;
    void operator()(liberafx::SpawnableHost* value) const;
};

struct FLibraSpawnableRenderStateDeleter
{
    void operator()(FLibraSpawnableRenderState* value) const;
};

struct FLibraSpawnableDebugStateDeleter
{
    void operator()(FLibraSpawnableDebugState* value) const;
};

struct FLibraSkeletalPoseRuntimeDeleter
{
    void operator()(FLibraSkeletalPoseRuntime* value) const;
};
struct FLibraCpuRibbonComponentStateDeleter
{
    void operator()(FLibraCpuRibbonComponentState* value) const;
};
struct FLibraCpuSpriteTopologyStateDeleter
{
    void operator()(FLibraCpuSpriteTopologyState* value) const;
};

using FLibraSpawnableHostPtr = TUniquePtr<liberafx::SpawnableHost, FLibraSpawnableHostDeleter>;
using FLibraSpawnableRenderStatePtr = TUniquePtr<FLibraSpawnableRenderState, FLibraSpawnableRenderStateDeleter>;
using FLibraSpawnableDebugStatePtr = TUniquePtr<FLibraSpawnableDebugState, FLibraSpawnableDebugStateDeleter>;
using FLibraSkeletalPoseRuntimePtr = TUniquePtr<FLibraSkeletalPoseRuntime, FLibraSkeletalPoseRuntimeDeleter>;
using FLibraCpuRibbonComponentStatePtr = TUniquePtr<FLibraCpuRibbonComponentState, FLibraCpuRibbonComponentStateDeleter>;
using FLibraCpuSpriteTopologyStatePtr = TUniquePtr<FLibraCpuSpriteTopologyState, FLibraCpuSpriteTopologyStateDeleter>;

// Experimental pull contract. A take is not an external side-effect guarantee.
UENUM(BlueprintType)
enum class ELibraPrivateCpuSpriteEventOperation : uint8
{
    Advance,
    Stop,
    Force
};

UENUM(BlueprintType)
enum class ELibraPrivateCpuSpriteEventLossReason : uint8
{
    OperationFailed,
    Abandoned,
    Teardown
};

UENUM(BlueprintType)
enum class ELibraCpuSpriteEventDiagnosticStatus : uint8
{
    Empty,
    BatchReady,
    BatchQuarantined,
    LossPending
};

struct FLibraPrivateCpuSpriteEventLoss
{
    uint64 LossId = 0;
    uint64 HostGeneration = 0;
    uint64 BatchId = 0;
    ELibraPrivateCpuSpriteEventLossReason Reason = ELibraPrivateCpuSpriteEventLossReason::OperationFailed;
    ELibraPrivateCpuSpriteEventOperation Operation = ELibraPrivateCpuSpriteEventOperation::Advance;
    int32 KnownEventCount = 0;
    bool bCountExact = false;
};

struct FLibraPrivateCpuSpriteEventBatch
{
    uint64 HostGeneration = 0;
    uint64 BatchId = 0;
    uint64 TopologyEpoch = 0;
    bool bHasTopologyEpoch = false;
    ELibraPrivateCpuSpriteEventOperation Operation = ELibraPrivateCpuSpriteEventOperation::Advance;
    TArray<FLibraSpawnableHostEvent> Events;
};

USTRUCT(BlueprintType)
struct FLibraCpuSpriteEventBatchDiagnostic
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    FString HostGeneration;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    FString BatchId;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    FString TopologyEpoch;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    bool bHasTopologyEpoch = false;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    ELibraPrivateCpuSpriteEventOperation Operation = ELibraPrivateCpuSpriteEventOperation::Advance;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    TArray<FLibraSpawnableHostEvent> Events;
};

USTRUCT(BlueprintType)
struct FLibraCpuSpriteEventLossDiagnostic
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    FString LossId;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    FString HostGeneration;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    FString BatchId;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    ELibraPrivateCpuSpriteEventLossReason Reason = ELibraPrivateCpuSpriteEventLossReason::OperationFailed;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    ELibraPrivateCpuSpriteEventOperation Operation = ELibraPrivateCpuSpriteEventOperation::Advance;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    int32 KnownEventCount = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Experimental")
    bool bCountExact = false;
};

USTRUCT(BlueprintType)
struct FLibraSpawnableAssetBinding
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime")
    FString Identity;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime")
    TObjectPtr<UObject> Asset;
};

USTRUCT(BlueprintType)
struct FLibraCpuParticleEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|CPU Particles")
    FGuid SystemId;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|CPU Particles")
    FGuid NodeId;

    // Decimal string preserves the full unsigned native ID in Blueprint.
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|CPU Particles")
    FString ParticleId;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|CPU Particles")
    double Time = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|CPU Particles")
    FVector4 Values = FVector4(0, 0, 0, 0);

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|CPU Particles")
    int32 Kind = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|CPU Particles")
    int32 Width = 0;
};

UCLASS(HideDropdown, ClassGroup = (Effects), meta = (DisplayName = "Libra Spawnable (Internal)"))
class LIBRARUNTIMEFORUNREAL_API ULibraSpawnableComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    void ClearPreviewDebugDraw();
    bool IsPrivateCpuRibbonActive() const { return PrivateRibbon.IsValid(); }
    bool IsPrivateCpuRibbonMaterialPreviewActive() const;
    bool IsPrivateCpuRibbonSharedSpriteActive() const;
    bool IsPrivateCpuSpriteTopologyActive() const { return PrivateSpriteTopology.IsValid(); }
    // Explicit, one-consumer, game-thread-only mode. nullptr selects the
    // previous single-event delegate profile. Never changes ordinary LFXP.
    ELibraRuntimeResult ConfigurePrivateCpuSpriteEventConsumer(UObject* consumer);
    ELibraRuntimeResult TakePrivateCpuSpriteEventBatch(UObject* consumer,
        FLibraPrivateCpuSpriteEventBatch& batch, bool& hasBatch);
    // Explicitly loses a pending batch and retires playback; not an acceptance.
    ELibraRuntimeResult AbandonPrivateCpuSpriteEventBatch();
    ELibraRuntimeResult TakePrivateCpuSpriteEventLoss(FLibraPrivateCpuSpriteEventLoss& loss, bool& hasLoss);
    ELibraRuntimeResult RetirePrivateCpuSpriteEventBatchForTeardown();
    bool HasPrivateCpuSpriteEventBatch() const { return !PrivateSpriteEventBatch.Events.IsEmpty(); }
    uint64 PrivateCpuSpriteBatchId() const { return HasPrivateCpuSpriteEventBatch() ? PrivateSpriteEventBatch.BatchId : 0; }
    uint64 PrivateCpuSpriteLossId() const { return PrivateSpriteEventLoss.LossId; }
    bool IsPrivateCpuSpriteBatchQuarantined() const { return HasPrivateCpuSpriteEventBatch() && bPrivateSpriteBatchInvalid; }
    bool IsPrivateCpuSpriteOperationInProgress() const { return bPrivateSpriteOperation; }
    void InvalidatePrivateCpuSpritePlayback();
    bool IsPreviewDebugDrawSuppressed() const { return bSuppressPreviewDebugDraw; }
    ULibraSpawnableComponent();
    static bool EnsureProceduralMaterialMasters(FString& error);
    // Effect-space axes expressed in host axes: +X=1, +Y=2, +Z=3, with optional sign.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Coordinates")
    FIntVector EffectAxes = FIntVector(2, 3, 1);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Coordinates", meta = (ClampMin = "0.000000001"))
    double HostUnitsPerMetre = 100;

    FMatrix EffectToHostMatrix() const;
    liberafx::CoordinateBasis EffectCoordinateBasis() const;
    virtual ~ULibraSpawnableComponent() override;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime")
    TObjectPtr<ULibraSpawnableAsset> Package;

    // Independent project-owner trust anchor, not supplied by the LFXP file.
    // Required only for the experimental private CPU Ribbon playback path.
    UPROPERTY(EditAnywhere, Category = "Libra Runtime|Private Ribbon")
    TObjectPtr<ULibraRibbonProjectAuthority> PrivateRibbonProjectAuthority;

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditAnywhere, Category = "Libra Runtime|Private Ribbon",
        meta = (DisplayName = "Experimental PIE Authored Material Ribbon / PIE実素材リボン（実験）",
            ToolTip = "PIE only. One UE procedural mesh per CPU Ribbon system (each entry of a CPU-only multi-system effect has its own; mixed CPU+GPU effects are cooked-only); 8-bit linear vertex colors, no shear. Requires the existing imported material mapping and project material approval. Matching topology uses vertex updates; topology changes rebuild the section. Performance and output unverified. / PIE専用。CPUリボンシステムごとにUEメッシュ1個を使用し（CPUのみの複数システムエフェクトは各エントリーに1個、CPU+GPU混在はcooked専用）、頂点色は線形8ビット、せん断は非対応。既存の素材マッピングとプロジェクト素材承認が必要。トポロジーが同じ場合は頂点を更新し、変更時はセクションを再構築。性能・描画は未検証。"))
    bool bExperimentalCpuRibbonMaterialPreview = false;

    // Explicit diagnostic, never artist-material rendering or a shipping mode.
    UPROPERTY(EditAnywhere, Category = "Libra Runtime|Private Ribbon",
        meta = (DisplayName = "Experimental PIE Color-Only Ribbon Preview",
            ToolTip = "PIE only. Draws vertex color, not the authored material or textures. Unsupported sorting/views; no shipping approval. Do not unload the plugin or use Live Coding in this Editor session."))
    bool bExperimentalCpuRibbonColorPreview = false;
#endif

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Rendering")
    TArray<FLibraSpawnableAssetBinding> AssetBindings;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Rendering", meta = (ClampMin = "0.0"))
    float GpuSpawnPerSecond = 100;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    FString LastError;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime")
    bool bAutoPlay = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime", meta = (ClampMin = "0.0"))
    double PlayRate = 1;

    UPROPERTY()
    TObjectPtr<UCameraComponent> EffectCameraOverride;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime", meta = (ClampMin = "1"))
    int32 MaxActivePerTemplate = 32;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime", meta = (ClampMin = "1024"))
    int64 MemoryBudgetBytesPerTemplate = 4 * 1024 * 1024;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime", meta = (ClampMin = "1"))
    int32 EventCapacity = 128;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Performance")
    bool bUsePreparedHosts = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Performance", meta = (ClampMin = "1", ClampMax = "1024"))
    int32 PreparedHostCapacity = 256;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Performance", meta = (ClampMin = "1", ClampMax = "16"))
    int32 PreparationWorkers = 4;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Performance")
    bool bUseSharedSimulation = true;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime|Performance")
    int32 LastSimulationBatchSize = 0;
    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Performance")
    bool UsesPreparedStorage() const;
    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Performance")
    ELibraRuntimeResult PrewarmEffect();

    bool SharedFrameIsCurrent(liberafx::SpawnableHost* host, uint64 generation) const;
    void CompleteSharedFrame(liberafx::SpawnableHost* host, uint64 generation, double delta, uint8 result, int32 batchSize = 1);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime", meta = (ClampMin = "1"))
    int32 InstructionBudget = 10000;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    double TimeSeconds = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    double RealTimeSeconds = 0;
    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult SetTimeScale(double ratio);

    ELibraRuntimeResult SetNodeParameter(const FGuid& containerId, const FGuid& nodeId,
        uint32 inputSlot, uint32 component, bool isInt32, int32 intValue, double floatValue);
    ELibraRuntimeResult SetNodeParameters(const liberafx::host::ParameterDeltaUpdate* updates,
        std::size_t updateCount);

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    bool bIsPlaying = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    bool bRootFinished = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    ELibraRuntimeResult LastResult = ELibraRuntimeResult::NotReady;

    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime")
    FOnLibraSpawnableHostEvent OnHostEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime")
    FOnLibraGameIoEvent OnGameIoEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime")
    FOnLibraSpawnableRuntimeError OnRuntimeError;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult Play(bool bRestart = true);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    void Pause();

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult RequestNaturalEnd();

    // Force never dispatches natural Destroy or an automatic End phase.
    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ForceTerminate();

    // InstanceId is an opaque 64-bit identity; preserve event bits, including sign.
    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ForceTerminateChild(FGuid containerId, int64 instanceId);

    // User-authored signal entry; this notification does not select End policy.
    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Signals")
    ELibraRuntimeResult NotifyEndRequest(FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Signals")
    ELibraRuntimeResult NotifyChildEndRequest(FGuid containerId, int64 instanceId, FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult Stop();

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Signals")
    ELibraRuntimeResult DispatchSignal(FGuid nodeId);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Game I/O")
    ELibraRuntimeResult FireGameSignal(const FString& name);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Game I/O")
    ELibraRuntimeResult SetGameProperty(const FString& name, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Game I/O")
    ELibraRuntimeResult SetGameBoolProperty(const FString& name, bool value);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Instance Game I/O")
    ELibraRuntimeResult GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Instance Game I/O")
    ELibraRuntimeResult SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Instance Game I/O")
    ELibraRuntimeResult GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Instance Game I/O")
    ELibraRuntimeResult FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId, const FString& name);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Game I/O")
    ELibraRuntimeResult SetOwnerMatrix(const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
        FVector4& value, int32& componentCount) const;

    // Effect time after which the scope creates no new particles (+inf while open).
    // An invalid container reads the root scope.
    ELibraRuntimeResult ReadScopeEmissionEnd(FGuid containerId, int64 instanceId, double& endTime) const;
    // C++ only, read-only: the generation of the current Host (or private
    // CPU Ribbon Consumer). Render states pin it to reject stale boundaries.
    uint64 GetRenderHostGeneration() const { return HostGeneration; }
    ELibraRuntimeResult ReadCpuParticleCount(FGuid systemId, uint32& count) const;
    ELibraRuntimeResult PopCpuParticleEvent(FLibraCpuParticleEvent& particleEvent, bool& hasEvent);
    ELibraRuntimeResult PopScopedCpuParticleEvent(FGuid containerId, int64 instanceId,
        FLibraCpuParticleEvent& particleEvent, bool& hasEvent);
    ELibraRuntimeResult ReadCpuParticleCount(FGuid containerId, int64 instanceId,
        FGuid systemId, uint32& count) const;
    ELibraRuntimeResult ReadCpuParticleTiming(FGuid containerId, int64 instanceId,
        FGuid systemId, SIZE_T index, double& age, double& life) const;
    ELibraRuntimeResult ReadCpuParticleBatch(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, liberafx::CpuParticleSnapshot* snapshots, liberafx::CpuParticleTiming* timings,
        SIZE_T capacity, SIZE_T& written) const;
    // Render Graph inputs (simulation space); custom receives customStride slots per particle.
    ELibraRuntimeResult ReadCpuParticleRender(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, liberafx::RenderParticle* particles, SIZE_T capacity, SIZE_T& written,
        double* custom = nullptr, SIZE_T customStride = 0) const;
    ELibraRuntimeResult ReadCpuParticleMaterialBatch(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, LibraParticleMaterialValues* values, SIZE_T capacity, SIZE_T& written, const uint32* customSlots = nullptr) const;
    ELibraRuntimeResult ReadCpuParticleMaterialCustom(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, const uint32* slots, SIZE_T slotCount, float* values, SIZE_T capacity, SIZE_T& written) const;
    ELibraRuntimeResult ReadCpuParticleAt(FGuid containerId, int64 instanceId,
        FGuid systemId, SIZE_T index, uint64& particleId,
        double& positionX, double& positionY, double& positionZ,
        double& colorR, double& colorG, double& colorB, double& colorA,
        double& sizeX, double& sizeY) const;
    ELibraRuntimeResult ReadCpuParticleAt(FGuid systemId, SIZE_T index, uint64& particleId,
        double& positionX, double& positionY, double& positionZ,
        double& colorR, double& colorG, double& colorB, double& colorA,
        double& sizeX, double& sizeY) const;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Rendering")
    int32 GetRenderObjectCount() const;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Rendering")
    int32 GetNativeDrawPrimitiveCount() const;
    void GetNativeRenderSubmissionStats(int32& logicalRenderObjects, int32& nativePrimitives,
        int32& opaqueBatches, int32& cpuParticleBatches, int32& liveCpuParticles,
        int32& allocatedInstanceCapacity, uint64& submittedBytes) const;
    void UpdateOwnerPresentation();
    void GetDrawSnapshots(TArray<FTransform>& transforms, TArray<FBoxSphereBounds>& bounds,
        TArray<FGuid>& drawIds, TArray<FGuid>& containerIds, TArray<int64>& instanceIds) const;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Rendering")
    int32 GetGpuInstanceCount() const;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Debugger")
    int64 GetDebuggerGeneration() const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Debugger")
    ELibraRuntimeResult AttachExecutionDebugger(int64 generation, FGuid containerId, int64 instanceId, const FString& invitation);

    UFUNCTION(CallInEditor, Category = "Libra Runtime|Debugger")
    void AttachLocalDebugger();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Libra Runtime|Debugger")
    void DetachExecutionDebugger();
    bool HasPendingDebugWork() const { return DebugJobPending(); }

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libra Runtime|Debugger")
    FString LocalDebuggerInvitation;
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libra Runtime|Debugger")
    FGuid DebugContainerId;
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libra Runtime|Debugger")
    int64 DebugInstanceId = 0;
#endif

    virtual void TickComponent(float deltaTime, ELevelTick tickType,
        FActorComponentTickFunction* tickFunction) override;
    virtual void Deactivate() override;
    virtual void BeginDestroy() override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type endPlayReason) override;
    virtual void OnUnregister() override;
    virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
    // Hard references on the component CDO keep the shipped masters in cooked builds.
    UPROPERTY()
    TArray<TObjectPtr<UMaterialInterface>> ProceduralMaterialMasters;
    // Keep SceneProxy's material and approved assets alive until primitive
    // removal has completed, even if public properties change during play.
    UPROPERTY(Transient)
    TObjectPtr<ULibraSpawnableAsset> PrivateRibbonPinnedSource;
    UPROPERTY(Transient)
    TObjectPtr<ULibraRibbonProjectAuthority> PrivateRibbonPinnedProject;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> PrivateRibbonPinnedMaterial;
    UPROPERTY(Transient)
    TObjectPtr<ULibraSpawnableAsset> PrivateSpriteTopologyPinnedSource;
    bool bSuppressPreviewDebugDraw = false;
    ELibraRuntimeResult ForceTerminateScope(FGuid containerId, int64 instanceId, bool wholeEffect);
    ELibraRuntimeResult NotifyEndRequestScope(FGuid containerId, int64 instanceId,
        FGuid userSignalNodeId, bool wholeEffect);
    ELibraRuntimeResult Report(ELibraRuntimeResult result);
    void DrainEvents();
    bool DrainPrivateRibbonEvents();
    ELibraRuntimeResult PlayPrivateRibbon(bool colorPreview);
    ELibraRuntimeResult PlayPrivateRibbonEffect();
    ELibraRuntimeResult AdvancePrivateRibbon(double at, double delta,
        const liberafx::SpawnableScope* forceScope = nullptr);
    ELibraRuntimeResult ForcePrivateRibbonChild(FGuid containerId, int64 instanceId);
    ELibraRuntimeResult StopPrivateRibbon(bool force);
    ELibraRuntimeResult RequestPrivateRibbonNaturalEnd();
    ELibraRuntimeResult PlayPrivateCpuSpriteTopology();
    ELibraRuntimeResult AdvancePrivateCpuSpriteTopology(double at, double delta);
    ELibraRuntimeResult StopPrivateCpuSpriteTopology(bool force);
    bool CollectPrivateCpuSpriteEvents(TArray<FLibraSpawnableHostEvent>& events);
    ELibraRuntimeResult PreparePrivateCpuSpriteBatch();
    void CommitPrivateCpuSpriteBatch(TArray<FLibraSpawnableHostEvent>& events,
        ELibraPrivateCpuSpriteEventOperation operation, uint64 generation, uint64 epoch, bool hasEpoch);
    void RecordPrivateCpuSpriteEventLoss(ELibraPrivateCpuSpriteEventLossReason reason,
        ELibraPrivateCpuSpriteEventOperation operation, uint64 generation, uint64 batchId,
        int32 knownCount, bool countExact);
    void ReleaseHost();
    bool RefreshRendering();
    bool DebugJobPending() const;
    void TickDebugger(float deltaTime);
    void ReleaseDebugger();
    FLibraSpawnableHostPtr NativeHost;
    FLibraSpawnableRenderStatePtr RenderState;
    FLibraSpawnableDebugStatePtr DebugState;
    FLibraSkeletalPoseRuntimePtr SkeletalPoseState;
    FLibraCpuRibbonComponentStatePtr PrivateRibbon;
    FLibraCpuSpriteTopologyStatePtr PrivateSpriteTopology;
    TWeakObjectPtr<UObject> PrivateSpriteEventConsumer;
    FLibraPrivateCpuSpriteEventBatch PrivateSpriteEventBatch;
    TWeakObjectPtr<ULibraSpawnableAsset> PrivateSpriteBatchSource;
    TWeakObjectPtr<UWorld> PrivateSpriteBatchWorld;
    FIntVector PrivateSpriteBatchAxes;
    double PrivateSpriteBatchUnits = 0;
    uint64 PrivateSpriteBatchSourceRevision = 0;
    uint64 PrivateSpriteNextBatchId = 1;
    uint64 PrivateSpriteNextLossId = 1;
    FLibraPrivateCpuSpriteEventLoss PrivateSpriteEventLoss;
    bool bPrivateSpritePullEvents = false;
    bool bPrivateSpriteOperation = false;
    bool bPrivateSpriteBatchInvalid = false;
    uint64 DebugPackageIdentity = 0;
    uint64 HostGeneration = 0;
    bool bStopping = false;
    bool bSourceInitialAdvancePending = false;
    bool bForceTerminated = false;
    int32 EventDrainDepth = 0;
    TMap<FGuid, TSet<int64>> CancelledBatchScopes;
};
