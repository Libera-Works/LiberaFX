#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LibraRuntimeTypes.h"
#include "LibraSpawnableComponent.h"
#include <cstddef>

#include "LibraEffectComponent.generated.h"

namespace liberafx::host { struct ParameterDeltaUpdate; }
class ULibraGpuEffectAsset;
class ULibraGpuEffectRuntime;
class UCameraComponent;

UCLASS(ClassGroup = (Effects), meta = (BlueprintSpawnableComponent, DisplayName = "Libra Effect"))
class LIBRARUNTIMEFORUNREAL_API ULibraEffectComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    void ClearPreviewDebugDraw();
    ULibraEffectComponent();
    virtual ~ULibraEffectComponent() override;

    // Experimental LFSA16 only: explicitly register one C++ game-thread
    // consumer before play; ordinary packages keep their existing delegates.
    ELibraRuntimeResult ConfigurePrivateCpuSpriteEventConsumer(UObject* consumer);
    ELibraRuntimeResult TakePrivateCpuSpriteEventBatch(UObject* consumer,
        FLibraPrivateCpuSpriteEventBatch& batch, bool& hasBatch);
    ELibraRuntimeResult AbandonPrivateCpuSpriteEventBatch();
    ELibraRuntimeResult TakePrivateCpuSpriteEventLoss(FLibraPrivateCpuSpriteEventLoss& loss, bool& hasLoss);
    bool HasPrivateCpuSpriteEventBatch() const
    {
        return PackagePlayback && PackagePlayback->HasPrivateCpuSpriteEventBatch();
    }

    // Development-only Blueprint diagnostics. Disable Auto Play and register
    // a live consumer before Play. The status delegate is a poll hint only.
    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Experimental", meta = (DevelopmentOnly))
    ELibraRuntimeResult EnableExperimentalCpuSpriteEventBatches(UObject* consumer);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Experimental", meta = (DevelopmentOnly))
    ELibraRuntimeResult TakeExperimentalCpuSpriteEventBatch(UObject* consumer,
        FLibraCpuSpriteEventBatchDiagnostic& batch, bool& hasBatch);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Experimental", meta = (DevelopmentOnly))
    ELibraRuntimeResult TakeExperimentalCpuSpriteEventLoss(FLibraCpuSpriteEventLossDiagnostic& loss, bool& hasLoss);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Experimental", meta = (DevelopmentOnly))
    ELibraRuntimeResult GetExperimentalCpuSpriteEventStatus(ELibraCpuSpriteEventDiagnosticStatus& status) const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Experimental", meta = (DevelopmentOnly))
    ELibraRuntimeResult AbandonExperimentalCpuSpriteEventBatches();

    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime|Experimental")
    FOnLibraCpuSpriteEventStatusChanged OnExperimentalCpuSpriteEventStatusChanged;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime", meta = (EditCondition = "GpuEffect == nullptr"))
    TObjectPtr<ULibraSpawnableAsset> Package;

    // Explicit, project-owned trust anchor for experimental private CPU Ribbon.
    UPROPERTY(EditAnywhere, Category = "Libra Runtime|Private Ribbon",
        meta = (ToolTip = "Project material mapping for experimental CPU Ribbon. Cooked direct playback additionally requires artifact and immutable-host approval. PIE authored-material preview is a separate opt-in. / 実験的CPUリボンのプロジェクト素材マッピング。cooked直接再生には追加承認が必要。PIE実素材プレビューは別途有効化。"))
    TObjectPtr<ULibraRibbonProjectAuthority> PrivateRibbonProjectAuthority;

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditAnywhere, Category = "Libra Runtime|Private Ribbon",
        meta = (DisplayName = "Experimental PIE Authored Material Ribbon / PIE実素材リボン（実験）",
            ToolTip = "PIE only. One UE procedural mesh per effect; 8-bit linear vertex colors, no shear. Requires the existing imported material mapping and project material approval. Matching topology uses vertex updates; topology changes rebuild the section. Performance and output unverified. / PIE専用。エフェクトごとにUEメッシュ1個を使用し、頂点色は線形8ビット、せん断は非対応。既存の素材マッピングとプロジェクト素材承認が必要。トポロジーが同じ場合は頂点を更新し、変更時はセクションを再構築。性能・描画は未検証。"))
    bool bExperimentalCpuRibbonMaterialPreview = false;

    UPROPERTY(EditAnywhere, Category = "Libra Runtime|Private Ribbon",
        meta = (DisplayName = "Experimental PIE Color-Only Ribbon Preview",
            ToolTip = "PIE only. Draws vertex color, not the authored material or textures. Unsupported sorting/views; no shipping approval. Do not unload the plugin or use Live Coding in this Editor session."))
    bool bExperimentalCpuRibbonColorPreview = false;

    UPROPERTY(EditAnywhere, Category = "Libra Runtime|Private Ribbon",
        meta = (DisplayName = "Experimental PIE Authored Material GPU Ribbon / GPU実素材PIEリボン（実験）",
            ToolTip = "PIE only. Enables authored-material preview for an approved GPU Ribbon asset on this component. Revokes automatically on material edit/recompilation. Performance and pixels unverified. / PIE専用。承認済みGPUリボンアセットの実素材プレビューを有効化します。素材編集・再コンパイル時に自動失効します。性能・描画は未検証。"))
    bool bExperimentalGpuRibbonMaterialPreview = false;
#endif

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime", meta = (EditCondition = "Package == nullptr"))
    TObjectPtr<ULibraGpuEffectAsset> GpuEffect;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Coordinates")
    FIntVector EffectAxes = FIntVector(2, 3, 1);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Coordinates", meta = (ClampMin = "0.000000001"))
    double HostUnitsPerMetre = 100;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime|Performance")
    bool bUseSharedSimulation = true;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Rendering")
    TArray<FLibraSpawnableAssetBinding> AssetBindings;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Rendering", meta = (ClampMin = "0.0"))
    float GpuSpawnPerSecond = 100;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Rendering")
    int32 GpuEmitterSeed = 1;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Limits", meta = (ClampMin = "1"))
    int32 MaxActivePerTemplate = 32;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Limits", meta = (ClampMin = "1024"))
    int64 MemoryBudgetBytesPerTemplate = 4 * 1024 * 1024;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Limits", meta = (ClampMin = "1"))
    int32 EventCapacity = 256;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libra Runtime|Limits", meta = (ClampMin = "1", DisplayName = "Instruction Budget"))
    int32 PackageInstructionBudget = 10000;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    bool bRootFinished = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    FString LastError;

    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime")
    FOnLibraSpawnableHostEvent OnHostEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime")
    FOnLibraGameIoEvent OnGameIoEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime")
    FOnLibraSpawnableRuntimeError OnRuntimeError;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime")
    bool bAutoPlay = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libra Runtime", meta = (ClampMin = "0.0"))
    double PlayRate = 1;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Libera FX|Playback")
    TObjectPtr<UCameraComponent> EffectCameraOverride;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    double TimeSeconds = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    double LastEvaluatedTimeSeconds = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    bool bIsPlaying = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libra Runtime")
    ELibraRuntimeResult LastResult = ELibraRuntimeResult::NotReady;

    // Read values in this game-thread event, before the next asynchronous evaluation starts.
    UPROPERTY(BlueprintAssignable, Category = "Libra Runtime")
    FOnLibraEvaluationCompleted OnEvaluationCompleted;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult SetPackage(ULibraSpawnableAsset* newPackage);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult SetGpuEffect(ULibraGpuEffectAsset* newEffect);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult RequestNaturalEnd();

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ForceTerminate();

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ForceTerminateChild(FGuid containerId, int64 instanceId);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Signals")
    ELibraRuntimeResult NotifyEndRequest(FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Signals")
    ELibraRuntimeResult NotifyChildEndRequest(FGuid containerId, int64 instanceId, FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Signals")
    ELibraRuntimeResult DispatchNodeSignal(FGuid nodeId);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Game I/O")
    ELibraRuntimeResult FireGameSignal(const FString& name);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Game I/O")
    ELibraRuntimeResult SetGameProperty(const FString& name, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Game I/O")
    ELibraRuntimeResult SetOwnerMatrix(const TArray<double>& values);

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

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|CPU Particles")
    ELibraRuntimeResult PopCpuParticleEvent(FLibraCpuParticleEvent& particleEvent, bool& hasEvent);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|CPU Particles")
    ELibraRuntimeResult PopScopedCpuParticleEvent(FGuid containerId, int64 instanceId,
        FLibraCpuParticleEvent& particleEvent, bool& hasEvent);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
        FVector4& value, int32& componentCount) const;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Rendering")
    int32 GetRenderObjectCount() const;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Rendering")
    int32 GetNativeDrawPrimitiveCount() const;

    void GetNativeRenderSubmissionStats(int32& logicalRenderObjects, int32& nativePrimitives,
        int32& opaqueBatches, int32& cpuParticleBatches, int32& liveCpuParticles,
        int32& allocatedInstanceCapacity, uint64& submittedBytes) const;

    void GetDrawSnapshots(TArray<FTransform>& transforms, TArray<FBoxSphereBounds>& bounds,
        TArray<FGuid>& drawIds, TArray<FGuid>& containerIds, TArray<int64>& instanceIds) const;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Rendering")
    int32 GetGpuInstanceCount() const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult Play(bool bRestart = true);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    void Pause();

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    void Stop();

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    ELibraRuntimeResult EvaluateAtTime(double evaluationTimeSeconds);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Debugger")
    ELibraRuntimeResult AttachExecutionDebugger(const FString& invitation);

    UFUNCTION(BlueprintPure, Category = "Libra Runtime|Debugger")
    int64 GetPackageDebuggerGeneration() const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime|Debugger")
    ELibraRuntimeResult AttachPackageDebugger(int64 generation, FGuid containerId, int64 instanceId,
        const FString& invitation);

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Libra Runtime|Debugger")
    void DetachExecutionDebugger();

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libra Runtime|Debugger")
    FString LocalDebuggerInvitation;
#endif

    UFUNCTION(CallInEditor, Category = "Libra Runtime|Debugger")
    void AttachLocalDebugger();

    ELibraRuntimeResult SetNodeParameters(const liberafx::host::ParameterDeltaUpdate* updates,
        std::size_t updateCount);

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    bool GetScalar(FGuid nodeId, double& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    bool GetVector2(FGuid nodeId, FVector2D& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    bool GetVector3(FGuid nodeId, FVector& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    bool GetVector4(FGuid nodeId, FVector4& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libra Runtime")
    bool GetLinearColor(FGuid nodeId, FLinearColor& value) const;

    virtual void TickComponent(float deltaTime, ELevelTick tickType,
        FActorComponentTickFunction* tickFunction) override;
    virtual void BeginDestroy() override;
    void OnUnregister() override;
    void Deactivate() override;
#if WITH_EDITOR
    void PostEditChangeProperty(FPropertyChangedEvent& event) override;
#endif

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type endPlayReason) override;
    virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
    bool bSuppressPreviewDebugDraw = false;
    TWeakObjectPtr<UObject> PrivateSpriteEventConsumer;
    bool bPrivateSpritePullEvents = false;
    bool bPrivateSpriteTickInProgress = false;
    bool bPrivateSpriteNoticeInProgress = false;
    bool bPrivateSpriteDeferredRuntimeError = false;
    ELibraRuntimeResult PrivateSpriteDeferredRuntimeError = ELibraRuntimeResult::Ok;
    FString PrivateSpriteDeferredErrorMessage;
    uint64 LastPrivateSpriteNotifiedBatchId = 0;
    uint64 LastPrivateSpriteNotifiedQuarantineId = 0;
    uint64 LastPrivateSpriteNotifiedLossId = 0;
    bool HasPrivateCpuSpriteStatusNotice() const;
    bool DispatchPrivateCpuSpriteStatusNotice();
    ELibraRuntimeResult PlayPackage(bool bRestart);
    ELibraRuntimeResult EnsureGpuPlayback();
    ELibraRuntimeResult PlayCookedGpuRibbon(bool restart);
    bool HasCookedGpuRibbonPlayback() const;
    bool TickCookedGpuRibbon(float deltaTime);
    bool ValidateCookedGpuRibbonConfiguration(FString& error) const;
    ELibraRuntimeResult ReportPackageError(ELibraRuntimeResult result, const FString& message);
    void SyncPackageState();
    void ReleasePackagePlayback();
    void ReleaseGpuPlayback();
    UFUNCTION()
    void ForwardHostEvent(const FLibraSpawnableHostEvent& event);
    UFUNCTION()
    void ForwardGameIoEvent(const FLibraGameIoEvent& event);
    UFUNCTION()
    void ForwardRuntimeError(ELibraRuntimeResult result);
    UPROPERTY(Transient)
    TObjectPtr<ULibraSpawnableComponent> PackagePlayback;
    UPROPERTY(Transient)
    TObjectPtr<ULibraGpuEffectRuntime> GpuPlayback;
    UPROPERTY(Transient)
    TObjectPtr<ULibraGpuEffectAsset> CookedGpuRibbonSource;
    bool bCookedSavedTickWhenPaused = false;
    int32 CookedGpuEmitterSeed = 1;
    bool bStopping = false;
    bool ReadComponents(FGuid nodeId, double (&values)[4], uint8 width) const;
};
