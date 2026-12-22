#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "LiberaRuntimeTypes.h"
#include "LiberaSpawnableComponent.h"
#include <cstddef>

#include "LiberaEffectComponent.generated.h"

namespace liberafx::host { struct ParameterDeltaUpdate; }
class ULiberaGpuEffectAsset;
class ULiberaGpuEffectRuntime;
class UCameraComponent;

// #209: a scene component, so it attaches like the engine's own effect components: to a socket or bone with Setup
// Attachment, by dragging it onto a mesh in a Blueprint, or with Spawn Libera Effect Attached. When it is the actor's root
// or attached, its own world transform is the effect's owner (Owner Matrix); created at runtime and never attached, the
// actor's root is, as before.
UCLASS(ClassGroup = (Effects), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Effect"))
class LIBERARUNTIMEFORUNREAL_API ULiberaEffectComponent : public USceneComponent
{
    GENERATED_BODY()

public:
    void ClearPreviewDebugDraw();
    ULiberaEffectComponent();
    virtual ~ULiberaEffectComponent() override;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime", meta = (EditCondition = "GpuEffect == nullptr"))
    TObjectPtr<ULiberaSpawnableAsset> Package;



    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime", meta = (EditCondition = "Package == nullptr"))
    TObjectPtr<ULiberaGpuEffectAsset> GpuEffect;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Coordinates")
    FIntVector EffectAxes = FIntVector(2, 3, 1);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Coordinates", meta = (ClampMin = "0.000000001"))
    double HostUnitsPerMetre = 100;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance")
    bool bUseSharedSimulation = true;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Rendering")
    TArray<FLiberaSpawnableAssetBinding> AssetBindings;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Rendering", meta = (ClampMin = "0.0"))
    float GpuSpawnPerSecond = 100;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Rendering")
    int32 GpuEmitterSeed = 1;

    /** A lower limit for the live instances of one Spawnable Group (#376). 0 uses the runtime's own limit, the highest. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Limits", meta = (ClampMin = "0"))
    int32 MaxActivePerTemplate = 0;

    /** The bytes the live instances of one Spawnable Group may use (#376). 0 uses the runtime's own limit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Limits", meta = (ClampMin = "0"))
    int64 MemoryBudgetBytesPerTemplate = 0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Limits", meta = (ClampMin = "1"))
    int32 EventCapacity = 256;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Limits", meta = (ClampMin = "1", DisplayName = "Instruction Budget"))
    int32 PackageInstructionBudget = 10000;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bRootFinished = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FString LastError;

    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaSpawnableHostEvent OnHostEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaGameIoEvent OnGameIoEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaSpawnableRuntimeError OnRuntimeError;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    bool bAutoPlay = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime", meta = (ClampMin = "0.0"))
    double PlayRate = 1;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Libera FX|Playback")
    TObjectPtr<UCameraComponent> EffectCameraOverride;

    /** #128 Owner Discontinuity: the owner's root got another attach parent or socket since the last frame -> Kind -1. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity")
    bool bDetectReattach = true;

    /** #128: the owner moved farther than this (metres) in one frame -> Kind -2. 0 = off. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity", meta = (ClampMin = "0"))
    float TeleportDistance = 0;

    /** #128: the Game view reported a camera cut -> Kind -3, Previous / New = the camera before and after the cut. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity")
    bool bDetectCameraCut = true;

    /** #128: tells the effect its owner jumped from Previous to New (world transforms). Kind is the game's own value
        (negative values are clamped to 0). Published on the next frame; several reports in one frame keep the first
        Previous and the latest New and Kind. Effects without an Owner Discontinuity node ignore it. */
    UFUNCTION(BlueprintCallable, Category = "Libera|Owner Discontinuity")
    void ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind);

    /** #128: ReportOwnerDiscontinuity from the owner transform last published to the effect to the current one. */
    UFUNCTION(BlueprintCallable, Category = "Libera|Owner Discontinuity")
    void ReportOwnerJump(int32 Kind);

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    double TimeSeconds = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    double LastEvaluatedTimeSeconds = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bIsPlaying = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaRuntimeResult LastResult = ELiberaRuntimeResult::NotReady;

    // Read values in this game-thread event, before the next asynchronous evaluation starts.
    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaEvaluationCompleted OnEvaluationCompleted;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult SetPackage(ULiberaSpawnableAsset* newPackage);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult SetGpuEffect(ULiberaGpuEffectAsset* newEffect);

    // The soft end: emission stops, Owner Destroy reaches the live instances, and once everything has ended On Destroy
    // fires and the effect is finished. Seconds (effect time) is the latest end from now, 0 = now; negative = no limit.
    // Stop is another operation: at once, without Owner Destroy or On Destroy.
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Finish(float seconds = -1.0f);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ForceTerminate();

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ForceTerminateChild(FGuid containerId, int64 instanceId);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Signals")
    ELiberaRuntimeResult NotifyEndRequest(FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Signals")
    ELiberaRuntimeResult NotifyChildEndRequest(FGuid containerId, int64 instanceId, FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Signals")
    ELiberaRuntimeResult DispatchNodeSignal(FGuid nodeId);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignal(const FString& name);

    /** #196 fires an Input Signal that carries a value: 1, 2, 3, 4 or 16 values as they are (effect space, colours,
        numbers). Two firings in one frame each keep their own value. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithValues(const FString& name, const TArray<double>& values);

    /** #196 fires a Float signal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithFloat(const FString& name, double value);

    /** #196 fires a Color signal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithColor(const FString& name, FLinearColor color);

    /** #196 fires a Vector3 or World Position signal with a world location (cm): the effect reads metres, Y up. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalAtLocation(const FString& name, FVector location);

    /** #196 fires a Matrix signal with a transform, converted like the Owner Matrix. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithTransform(const FString& name, const FTransform& transform);

    /** #196 fires a signal with a value in Unreal coordinates (cm, Z up), converted like SetGameSpatialProperty:
        3 values for Position, Vector and Direction; 16 (row-major) for Transform. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSpatialSignal(const FString& name, ELiberaSpatialValueKind kind,
        const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameProperty(const FString& name, const TArray<double>& values);

    /** #162 a spatial Input Property in Unreal coordinates (cm, Z up), converted to the effect's metres and axes
        like the Owner Matrix. 3 values for Position, Vector and Direction; 16 (row-major) for Transform. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameSpatialProperty(const FString& name, ELiberaSpatialValueKind kind,
        const TArray<double>& values);

    /** #162 a world location (cm) as a Position: the effect reads metres, Y up. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameLocationProperty(const FString& name, FVector location);

    /** #162 a transform as a Transform: converted like the Owner Matrix. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameTransformProperty(const FString& name, const FTransform& transform);

    /** #162 an Output Property's values (effect space: metres, Y up, relative to the effect's origin) in Unreal world
        coordinates (cm, Z up): Position and Transform get the origin back; Vector and Direction only turn (Vector
        scales). 3 values (16 row-major for Transform). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult ConvertEffectToWorld(ELiberaSpatialValueKind kind, const TArray<double>& effectValues,
        TArray<double>& worldValues) const;

    /** #162 an effect-space position from an Output Property as an Unreal world location (cm). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Game I/O")
    FVector EffectLocationToWorld(FVector effectLocation) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetOwnerMatrix(const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId, const FString& name);

    /** #196 an Instance Input Signal with a value, as it is (effect space, colours, numbers). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values);

    /** #196 an Instance Input Signal with a value in Unreal coordinates, converted like FireGameSpatialSignal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, ELiberaSpatialValueKind kind, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const;
    /** #263: adds this effect's counters to Counters (see ULiberaSpawnableComponent::ReadStatisticsCounters). */
    bool ReadStatisticsCounters(TMap<FString, uint64>& Counters, uint32& SignalValuesPerFrame) const;
    void ReadGroupLimits(TArray<FLiberaGroupLimit>& Groups) const; // #376
    /** #285: this effect's limits and costs (see ULiberaSpawnableComponent::GetEffectStatistics), NotDrawn included. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance")
    bool GetEffectStatistics(FLiberaEffectStatistics& Statistics) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|CPU Particles")
    ELiberaRuntimeResult PopCpuParticleEvent(FLiberaCpuParticleEvent& particleEvent, bool& hasEvent);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|CPU Particles")
    ELiberaRuntimeResult PopScopedCpuParticleEvent(FGuid containerId, int64 instanceId,
        FLiberaCpuParticleEvent& particleEvent, bool& hasEvent);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
        FVector4& value, int32& componentCount) const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Rendering")
    int32 GetRenderObjectCount() const;

    // #141: true while this effect plays a package the editor transferred for its asset (development builds).
    bool IsPlayingAssetOverride() const { return PackagePlayback && PackagePlayback->IsPlayingAssetOverride(); }

    void GetNativeRenderSubmissionStats(int32& logicalRenderObjects, int32& nativePrimitives,
        int32& opaqueBatches, int32& cpuParticleBatches, int32& liveCpuParticles,
        int32& allocatedInstanceCapacity, uint64& submittedBytes) const;

    void GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const;
    /** Every native scene primitive's draw order and bounds (#130, #133): inspection, tests and editor framing. */
    void GetNativePrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Rendering")
    int32 GetGpuInstanceCount() const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Play(bool bRestart = true);

    /** #209: adds a Libera Effect to AttachTo's actor, attached to AttachTo (at SocketName when given: a socket or a
        bone) at the relative Location and Rotation, and plays Package when bAutoPlay. Null without an actor. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime", meta = (DisplayName = "Spawn Libera Effect Attached"))
    static ULiberaEffectComponent* SpawnEffectAttached(ULiberaSpawnableAsset* EffectPackage, USceneComponent* AttachTo,
        FName SocketName = NAME_None, FVector Location = FVector::ZeroVector, FRotator Rotation = FRotator::ZeroRotator,
        bool bAutoPlayEffect = true);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    void Pause();

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    void Stop();

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult EvaluateAtTime(double evaluationTimeSeconds);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Debugger")
    ELiberaRuntimeResult AttachExecutionDebugger(const FString& invitation);

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Debugger")
    int64 GetPackageDebuggerGeneration() const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Debugger")
    ELiberaRuntimeResult AttachPackageDebugger(int64 generation, FGuid containerId, int64 instanceId,
        const FString& invitation);

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Libera Runtime|Debugger")
    void DetachExecutionDebugger();

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libera Runtime|Debugger")
    FString LocalDebuggerInvitation;
#endif

    UFUNCTION(CallInEditor, Category = "Libera Runtime|Debugger")
    void AttachLocalDebugger();

    ELiberaRuntimeResult SetNodeParameters(const liberafx::host::ParameterDeltaUpdate* updates,
        std::size_t updateCount);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    bool GetScalar(FGuid nodeId, double& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    bool GetVector2(FGuid nodeId, FVector2D& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    bool GetVector3(FGuid nodeId, FVector& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    bool GetVector4(FGuid nodeId, FVector4& value) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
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
    ELiberaRuntimeResult PlayPackage(bool bRestart);
    ELiberaRuntimeResult EnsureGpuPlayback();
    ELiberaRuntimeResult ReportPackageError(ELiberaRuntimeResult result, const FString& message);
    void SyncPackageState();
    void ReleasePackagePlayback();
    void ReleaseGpuPlayback();
    UFUNCTION()
    void ForwardHostEvent(const FLiberaSpawnableHostEvent& event);
    UFUNCTION()
    void ForwardGameIoEvent(const FLiberaGameIoEvent& event);
    UFUNCTION()
    void ForwardRuntimeError(ELiberaRuntimeResult result);
    UPROPERTY(Transient)
    TObjectPtr<ULiberaSpawnableComponent> PackagePlayback;
    UPROPERTY(Transient)
    TObjectPtr<ULiberaGpuEffectRuntime> GpuPlayback;
    bool bStopping = false;
    bool ReadComponents(FGuid nodeId, double (&values)[4], uint8 width) const;
    void SyncOwnerDiscontinuitySettings();
    // #290: PlayRate and the package playback's own (which a game-tag query hands out): the latest change wins.
    void SyncPlayRate();
    double SyncedPlayRate = 1;
};
