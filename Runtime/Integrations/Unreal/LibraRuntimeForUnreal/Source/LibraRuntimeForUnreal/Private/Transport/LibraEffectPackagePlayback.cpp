#include "LibraEffectComponent.h"

#include "LibraSpawnableAsset.h"
#include "LibraGpuEffectRuntime.h"
#include "GameFramework/Actor.h"
#if WITH_EDITOR
#include "LibraRibbonProjectAuthority.h"
#include "Engine/World.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#endif

auto ULibraEffectComponent::ReportPackageError(ELibraRuntimeResult result, const FString& message) -> ELibraRuntimeResult
{
    LastResult = result;
    LastError = message;
    OnRuntimeError.Broadcast(result);
    return result;
}

auto ULibraEffectComponent::SetPackage(ULibraSpawnableAsset* newPackage) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (bStopping || bPrivateSpriteNoticeInProgress || bPrivateSpriteDeferredRuntimeError ||
        (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress))
    {
        return ELibraRuntimeResult::Busy;
    }
    if (PackagePlayback && (PackagePlayback->HasPrivateCpuSpriteEventBatch() || PackagePlayback->PrivateCpuSpriteLossId() ||
        PackagePlayback->IsPrivateCpuSpriteOperationInProgress()))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    if (newPackage)
    {
        auto result = ELibraRuntimeResult::UnsupportedBinary;
#if WITH_EDITOR
        if (newPackage->IsPrivateRibbonColorPreviewOnly() && bExperimentalCpuRibbonColorPreview &&
            GetWorld() && GetWorld()->WorldType == EWorldType::PIE && IsValid(PrivateRibbonProjectAuthority))
        {
            auto package = liberafx::SpawnablePackage{};
            auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
            auto error = FString{};
            if (newPackage->LoadPrivateCpuRibbonColorPreview(PrivateRibbonProjectAuthority->ProjectId,
                package, descriptor, error))
            {
                result = ELibraRuntimeResult::Ok;
            }
            else
            {
                LastError = error;
            }
        }
        else if (newPackage->IsPrivateCpuRibbonEditorPreview() && bExperimentalCpuRibbonMaterialPreview &&
            GetWorld() && GetWorld()->WorldType == EWorldType::EditorPreview)
        {
            auto package = liberafx::SpawnablePackage{};
            auto entries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
            auto materials = TArray<UMaterialInterface*>{};
            auto error = FString{};
            if (newPackage->LoadPrivateCpuRibbonEditorPreviewEffect(package, entries, materials, error))
            {
                result = ELibraRuntimeResult::Ok;
            }
            else
            {
                LastError = error;
            }
        }
        else
#endif
        {
            result = newPackage->ValidatePackage();
            if (newPackage->IsPrivateRibbonColorPreviewOnly())
            {
                LastError = TEXT("This asset is a CPU Ribbon color-only preview; explicitly enable it in PIE with a matching project authority.");
            }
        }
        if (result != ELibraRuntimeResult::Ok) return LastResult = result;
    }
    Stop();
    if (Package && LastResult != ELibraRuntimeResult::Ok) return LastResult;
    if (PackagePlayback && (PackagePlayback->HasPrivateCpuSpriteEventBatch() || PackagePlayback->PrivateCpuSpriteLossId()))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    Package = newPackage;
    GpuEffect = nullptr;
    ReleaseGpuPlayback();
    if (PackagePlayback) PackagePlayback->Package = nullptr;
    LastError.Reset();
    return LastResult = newPackage ? ELibraRuntimeResult::Ok : ELibraRuntimeResult::NotReady;
}

auto ULibraEffectComponent::PlayPackage(bool bRestart) -> ELibraRuntimeResult
{
    if (!GetOwner()) return LastResult = ELibraRuntimeResult::NotReady;
    if (PackagePlayback && (PackagePlayback->HasPrivateCpuSpriteEventBatch() || PackagePlayback->PrivateCpuSpriteLossId()))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    if (bPrivateSpritePullEvents && !PrivateSpriteEventConsumer.IsValid())
    {
        LastError = TEXT("CPU Sprite topology batch consumer is no longer valid.");
        return LastResult = ELibraRuntimeResult::NotReady;
    }
    if (!PackagePlayback)
    {
        PackagePlayback = NewObject<ULibraSpawnableComponent>(GetOwner(), NAME_None, RF_Transient);
        PackagePlayback->bAutoPlay = false;
        PackagePlayback->OnHostEvent.AddDynamic(this, &ULibraEffectComponent::ForwardHostEvent);
        PackagePlayback->OnGameIoEvent.AddDynamic(this, &ULibraEffectComponent::ForwardGameIoEvent);
        PackagePlayback->OnRuntimeError.AddDynamic(this, &ULibraEffectComponent::ForwardRuntimeError);
        GetOwner()->AddInstanceComponent(PackagePlayback);
        PackagePlayback->RegisterComponent();
        if (bPrivateSpritePullEvents)
        {
            const auto result = PackagePlayback->ConfigurePrivateCpuSpriteEventConsumer(PrivateSpriteEventConsumer.Get());
            if (result != ELibraRuntimeResult::Ok)
            {
                return LastResult = result;
            }
        }
    }
    auto playback = PackagePlayback;
    if (playback->IsPrivateCpuSpriteTopologyActive() && playback->Package != Package)
    {
        playback->InvalidatePrivateCpuSpritePlayback();
        LastError = TEXT("CPU Sprite topology source was replaced without stopping its owner.");
        return LastResult = ELibraRuntimeResult::NotReady;
    }
    auto restart = bRestart || playback->Package != Package;
    playback->Package = Package;
    playback->PrivateRibbonProjectAuthority = PrivateRibbonProjectAuthority;
#if WITH_EDITOR
    playback->bExperimentalCpuRibbonColorPreview = bExperimentalCpuRibbonColorPreview;
    playback->bExperimentalCpuRibbonMaterialPreview = bExperimentalCpuRibbonMaterialPreview;
#endif
    playback->EffectAxes = EffectAxes;
    playback->HostUnitsPerMetre = HostUnitsPerMetre;
    playback->bUseSharedSimulation = bUseSharedSimulation;
    playback->AssetBindings = AssetBindings;
    playback->GpuSpawnPerSecond = GpuSpawnPerSecond;
    playback->MaxActivePerTemplate = MaxActivePerTemplate;
    playback->MemoryBudgetBytesPerTemplate = MemoryBudgetBytesPerTemplate;
    playback->EventCapacity = EventCapacity;
    playback->InstructionBudget = PackageInstructionBudget;
    playback->PlayRate = PlayRate;
    playback->EffectCameraOverride = EffectCameraOverride;
    if (bSuppressPreviewDebugDraw) playback->ClearPreviewDebugDraw();
    auto result = playback->Play(restart);
    if (PackagePlayback != playback) return LastResult;
    SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::ConfigurePrivateCpuSpriteEventConsumer(UObject* consumer) -> ELibraRuntimeResult
{
    if (!IsInGameThread())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (bPrivateSpriteNoticeInProgress || bPrivateSpriteDeferredRuntimeError ||
        (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress))
    {
        return ELibraRuntimeResult::Busy;
    }
    if (consumer && !IsValid(consumer))
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    if (bPrivateSpritePullEvents && consumer && PrivateSpriteEventConsumer.Get() != consumer)
    {
        return ELibraRuntimeResult::Busy;
    }
    if (PackagePlayback)
    {
        const auto result = PackagePlayback->ConfigurePrivateCpuSpriteEventConsumer(consumer);
        if (result != ELibraRuntimeResult::Ok)
        {
            return result;
        }
    }
    PrivateSpriteEventConsumer = consumer;
    bPrivateSpritePullEvents = consumer != nullptr;
    return ELibraRuntimeResult::Ok;
}

auto ULibraEffectComponent::TakePrivateCpuSpriteEventBatch(UObject* consumer,
    FLibraPrivateCpuSpriteEventBatch& batch, bool& hasBatch) -> ELibraRuntimeResult
{
    hasBatch = false;
    if (!IsInGameThread())
    {
        return ELibraRuntimeResult::Busy;
    }
    auto playback = PackagePlayback;
    if (!playback)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (playback->IsPrivateCpuSpriteOperationInProgress())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (playback->HasPrivateCpuSpriteEventBatch() &&
        (GpuEffect || Package != playback->Package))
    {
        playback->InvalidatePrivateCpuSpritePlayback();
        SyncPackageState();
        LastError = TEXT("CPU Sprite topology batch quarantined because its package or GPU selection changed.");
        return LastResult = ELibraRuntimeResult::NotReady;
    }
    playback->EffectAxes = EffectAxes;
    playback->HostUnitsPerMetre = HostUnitsPerMetre;
    playback->AssetBindings = AssetBindings;
    const auto result = playback->TakePrivateCpuSpriteEventBatch(consumer, batch, hasBatch);
    if (PackagePlayback == playback && (result == ELibraRuntimeResult::NotReady ||
        (result == ELibraRuntimeResult::Ok && hasBatch)))
    {
        SyncPackageState();
    }
    return result;
}

auto ULibraEffectComponent::AbandonPrivateCpuSpriteEventBatch() -> ELibraRuntimeResult
{
    if (!IsInGameThread() || bPrivateSpriteNoticeInProgress ||
        (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress))
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!PackagePlayback)
    {
        return ELibraRuntimeResult::NotReady;
    }
    const auto result = PackagePlayback->AbandonPrivateCpuSpriteEventBatch();
    if (result == ELibraRuntimeResult::Ok)
    {
        PrivateSpriteEventConsumer.Reset();
        bPrivateSpritePullEvents = false;
        SyncPackageState();
    }
    return result;
}

auto ULibraEffectComponent::TakePrivateCpuSpriteEventLoss(
    FLibraPrivateCpuSpriteEventLoss& loss, bool& hasLoss) -> ELibraRuntimeResult
{
    hasLoss = false;
    if (!IsInGameThread())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!PackagePlayback)
    {
        return ELibraRuntimeResult::NotReady;
    }
    return PackagePlayback->TakePrivateCpuSpriteEventLoss(loss, hasLoss);
}

auto ULibraEffectComponent::EnableExperimentalCpuSpriteEventBatches(UObject* consumer) -> ELibraRuntimeResult
{
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
    return ELibraRuntimeResult::UnsupportedBinary;
#else
    if (!consumer)
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    return ConfigurePrivateCpuSpriteEventConsumer(consumer);
#endif
}

auto ULibraEffectComponent::TakeExperimentalCpuSpriteEventBatch(UObject* consumer,
    FLibraCpuSpriteEventBatchDiagnostic& batch, bool& hasBatch) -> ELibraRuntimeResult
{
    hasBatch = false;
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
    return ELibraRuntimeResult::UnsupportedBinary;
#else
    auto native = FLibraPrivateCpuSpriteEventBatch{};
    const auto result = TakePrivateCpuSpriteEventBatch(consumer, native, hasBatch);
    if (result == ELibraRuntimeResult::Ok && hasBatch)
    {
        batch.HostGeneration = LexToString(native.HostGeneration);
        batch.BatchId = LexToString(native.BatchId);
        batch.bHasTopologyEpoch = native.bHasTopologyEpoch;
        batch.TopologyEpoch = native.bHasTopologyEpoch ? LexToString(native.TopologyEpoch) : FString{};
        batch.Operation = native.Operation;
        batch.Events = MoveTemp(native.Events);
    }
    return result;
#endif
}

auto ULibraEffectComponent::TakeExperimentalCpuSpriteEventLoss(
    FLibraCpuSpriteEventLossDiagnostic& loss, bool& hasLoss) -> ELibraRuntimeResult
{
    hasLoss = false;
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
    return ELibraRuntimeResult::UnsupportedBinary;
#else
    auto native = FLibraPrivateCpuSpriteEventLoss{};
    const auto result = TakePrivateCpuSpriteEventLoss(native, hasLoss);
    if (result == ELibraRuntimeResult::Ok && hasLoss)
    {
        loss.LossId = LexToString(native.LossId);
        loss.HostGeneration = LexToString(native.HostGeneration);
        loss.BatchId = native.BatchId ? LexToString(native.BatchId) : FString{};
        loss.Reason = native.Reason;
        loss.Operation = native.Operation;
        loss.KnownEventCount = native.KnownEventCount;
        loss.bCountExact = native.bCountExact;
    }
    return result;
#endif
}

auto ULibraEffectComponent::AbandonExperimentalCpuSpriteEventBatches() -> ELibraRuntimeResult
{
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
    return ELibraRuntimeResult::UnsupportedBinary;
#else
    return AbandonPrivateCpuSpriteEventBatch();
#endif
}

auto ULibraEffectComponent::GetExperimentalCpuSpriteEventStatus(
    ELibraCpuSpriteEventDiagnosticStatus& status) const -> ELibraRuntimeResult
{
    status = ELibraCpuSpriteEventDiagnosticStatus::Empty;
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
    return ELibraRuntimeResult::UnsupportedBinary;
#else
    if (!IsInGameThread())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (!PackagePlayback)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (PackagePlayback->IsPrivateCpuSpriteOperationInProgress())
    {
        return ELibraRuntimeResult::Busy;
    }
    if (PackagePlayback->PrivateCpuSpriteLossId())
    {
        status = ELibraCpuSpriteEventDiagnosticStatus::LossPending;
    }
    else if (PackagePlayback->IsPrivateCpuSpriteBatchQuarantined())
    {
        status = ELibraCpuSpriteEventDiagnosticStatus::BatchQuarantined;
    }
    else if (PackagePlayback->HasPrivateCpuSpriteEventBatch())
    {
        status = ELibraCpuSpriteEventDiagnosticStatus::BatchReady;
    }
    return ELibraRuntimeResult::Ok;
#endif
}

bool ULibraEffectComponent::HasPrivateCpuSpriteStatusNotice() const
{
    return bPrivateSpriteDeferredRuntimeError || (PackagePlayback &&
        ((PackagePlayback->PrivateCpuSpriteBatchId() != 0 &&
          PackagePlayback->PrivateCpuSpriteBatchId() != LastPrivateSpriteNotifiedBatchId) ||
         (PackagePlayback->PrivateCpuSpriteLossId() != 0 &&
          PackagePlayback->PrivateCpuSpriteLossId() != LastPrivateSpriteNotifiedLossId) ||
         (PackagePlayback->IsPrivateCpuSpriteBatchQuarantined() &&
          PackagePlayback->PrivateCpuSpriteBatchId() != LastPrivateSpriteNotifiedQuarantineId)));
}

bool ULibraEffectComponent::DispatchPrivateCpuSpriteStatusNotice()
{
    if (!HasPrivateCpuSpriteStatusNotice() || bPrivateSpriteNoticeInProgress)
    {
        return false;
    }
    TGuardValue<bool> noticeGuard(bPrivateSpriteNoticeInProgress, true);
    if (bPrivateSpriteDeferredRuntimeError)
    {
        const auto result = PrivateSpriteDeferredRuntimeError;
        auto message = MoveTemp(PrivateSpriteDeferredErrorMessage);
        bPrivateSpriteDeferredRuntimeError = false;
        SyncPackageState();
        LastResult = result;
        LastError = MoveTemp(message);
        OnRuntimeError.Broadcast(result);
        return true;
    }
    LastPrivateSpriteNotifiedBatchId = PackagePlayback->PrivateCpuSpriteBatchId();
    LastPrivateSpriteNotifiedLossId = PackagePlayback->PrivateCpuSpriteLossId();
    if (PackagePlayback->IsPrivateCpuSpriteBatchQuarantined())
    {
        LastPrivateSpriteNotifiedQuarantineId = PackagePlayback->PrivateCpuSpriteBatchId();
    }
    SyncPackageState();
    OnExperimentalCpuSpriteEventStatusChanged.Broadcast();
    return true;
}

void ULibraEffectComponent::SyncPackageState()
{
    if (!PackagePlayback) return;
    TimeSeconds = LastEvaluatedTimeSeconds = PackagePlayback->TimeSeconds;
    bIsPlaying = PackagePlayback->bIsPlaying;
    bRootFinished = PackagePlayback->bRootFinished;
    LastResult = PackagePlayback->LastResult;
    LastError = PackagePlayback->LastError;
    // The public component is the only tick owner, including after callbacks.
    PackagePlayback->SetComponentTickEnabled(false);
    SetComponentTickEnabled(bIsPlaying || PackagePlayback->HasPrivateCpuSpriteEventBatch() ||
        HasPrivateCpuSpriteStatusNotice() || PackagePlayback->HasPendingDebugWork() ||
        PackagePlayback->GetRenderObjectCount() > 0 || PackagePlayback->GetGpuInstanceCount() > 0);
}

int64 ULibraEffectComponent::GetPackageDebuggerGeneration() const
{
    check(IsInGameThread());
    return PackagePlayback ? PackagePlayback->GetDebuggerGeneration() : 0;
}

auto ULibraEffectComponent::AttachPackageDebugger(int64 generation, FGuid containerId,
    int64 instanceId, const FString& invitation) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!PackagePlayback) return ELibraRuntimeResult::NotReady;
    auto result = PackagePlayback->AttachExecutionDebugger(generation, containerId, instanceId, invitation);
    SyncPackageState();
    return result;
}

auto ULibraEffectComponent::SetNodeParameters(
    const liberafx::host::ParameterDeltaUpdate* updates, std::size_t updateCount) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback)
    {
        return LastResult = ELibraRuntimeResult::NotReady;
    }
    auto playback = PackagePlayback;
    auto result = playback->SetNodeParameters(updates, updateCount);
    if (PackagePlayback == playback)
    {
        SyncPackageState();
    }
    return LastResult = result;
}

void ULibraEffectComponent::ReleasePackagePlayback()
{
    auto playback = PackagePlayback;
    PackagePlayback = nullptr;
    if (playback)
    {
        playback->OnHostEvent.RemoveAll(this);
        playback->OnGameIoEvent.RemoveAll(this);
        playback->OnRuntimeError.RemoveAll(this);
        playback->DestroyComponent();
    }
    bIsPlaying = false;
    SetComponentTickEnabled(false);
}

ELibraRuntimeResult ULibraEffectComponent::PopCpuParticleEvent(
    FLibraCpuParticleEvent& particleEvent, bool& hasEvent)
{
    if (PackagePlayback)
    {
        return PackagePlayback->PopCpuParticleEvent(particleEvent, hasEvent);
    }
    particleEvent = {};
    hasEvent = false;
    return ELibraRuntimeResult::NotReady;
}

ELibraRuntimeResult ULibraEffectComponent::PopScopedCpuParticleEvent(
    FGuid containerId, int64 instanceId, FLibraCpuParticleEvent& particleEvent, bool& hasEvent)
{
    if (PackagePlayback)
    {
        return PackagePlayback->PopScopedCpuParticleEvent(containerId, instanceId, particleEvent, hasEvent);
    }
    particleEvent = {};
    hasEvent = false;
    return ELibraRuntimeResult::NotReady;
}

void ULibraEffectComponent::ForwardHostEvent(const FLibraSpawnableHostEvent& event)
{
    SyncPackageState();
    OnHostEvent.Broadcast(event);
}

void ULibraEffectComponent::ForwardGameIoEvent(const FLibraGameIoEvent& event)
{
    SyncPackageState();
    OnGameIoEvent.Broadcast(event);
}

void ULibraEffectComponent::ForwardRuntimeError(ELibraRuntimeResult result)
{
    SyncPackageState();
    if (bPrivateSpritePullEvents && PackagePlayback && PackagePlayback->IsPrivateCpuSpriteOperationInProgress())
    {
        bPrivateSpriteDeferredRuntimeError = true;
        PrivateSpriteDeferredRuntimeError = result;
        PrivateSpriteDeferredErrorMessage = LastError;
        SetComponentTickEnabled(true);
        return;
    }
    OnRuntimeError.Broadcast(result);
}

auto ULibraEffectComponent::RequestNaturalEnd() -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->RequestNaturalEnd();
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::ForceTerminate() -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (bPrivateSpriteNoticeInProgress || (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    if (!Package || !PackagePlayback)
        return LastResult = ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->ForceTerminate();
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (bPrivateSpriteNoticeInProgress || (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->ForceTerminateChild(containerId, instanceId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::NotifyEndRequest(FGuid userSignalNodeId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->NotifyEndRequest(userSignalNodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::NotifyChildEndRequest(FGuid containerId, int64 instanceId,
    FGuid userSignalNodeId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->NotifyChildEndRequest(containerId, instanceId, userSignalNodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::DispatchNodeSignal(FGuid nodeId) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->DispatchSignal(nodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::FireGameSignal(const FString& name) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->FireGameSignal(name);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::SetGameProperty(const FString& name, const TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetGameProperty(name, values);
}

auto ULibraEffectComponent::SetOwnerMatrix(const TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELibraRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetOwnerMatrix(values);
}

auto ULibraEffectComponent::GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    generation = 0;
    return Package && PackagePlayback ? PackagePlayback->GetInstanceTarget(containerId, instanceId, generation)
        : ELibraRuntimeResult::NotReady;
}

auto ULibraEffectComponent::SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    return Package && PackagePlayback ? PackagePlayback->SetInstanceProperty(generation, containerId, instanceId, name, values)
        : ELibraRuntimeResult::NotReady;
}

auto ULibraEffectComponent::GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, TArray<double>& values) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    values.Reset();
    return Package && PackagePlayback ? PackagePlayback->GetInstanceProperty(generation, containerId, instanceId, name, values)
        : ELibraRuntimeResult::NotReady;
}

auto ULibraEffectComponent::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return ELibraRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->FireInstanceSignal(generation, containerId, instanceId, name);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULibraEffectComponent::ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const -> ELibraRuntimeResult
{
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    return Package && PackagePlayback ? PackagePlayback->ReadRootValue(nodeId, value, componentCount) : ELibraRuntimeResult::NotReady;
}

auto ULibraEffectComponent::ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
    FVector4& value, int32& componentCount) const -> ELibraRuntimeResult
{
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    return Package && PackagePlayback ? PackagePlayback->ReadChildValue(containerId, instanceId, nodeId, value, componentCount)
        : ELibraRuntimeResult::NotReady;
}

int32 ULibraEffectComponent::GetRenderObjectCount() const
{
    return PackagePlayback ? PackagePlayback->GetRenderObjectCount() : 0;
}

int32 ULibraEffectComponent::GetNativeDrawPrimitiveCount() const
{
    return PackagePlayback ? PackagePlayback->GetNativeDrawPrimitiveCount() : 0;
}

void ULibraEffectComponent::GetNativeRenderSubmissionStats(int32& logicalRenderObjects,
    int32& nativePrimitives, int32& opaqueBatches, int32& cpuParticleBatches,
    int32& liveCpuParticles, int32& allocatedInstanceCapacity, uint64& submittedBytes) const
{
    logicalRenderObjects = 0;
    nativePrimitives = 0;
    opaqueBatches = 0;
    cpuParticleBatches = 0;
    liveCpuParticles = 0;
    allocatedInstanceCapacity = 0;
    submittedBytes = 0;
    if (PackagePlayback)
    {
        PackagePlayback->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives,
            opaqueBatches, cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity,
            submittedBytes);
    }
}

void ULibraEffectComponent::GetDrawSnapshots(TArray<FTransform>& transforms,
    TArray<FBoxSphereBounds>& bounds, TArray<FGuid>& drawIds,
    TArray<FGuid>& containerIds, TArray<int64>& instanceIds) const
{
    transforms.Reset();
    bounds.Reset();
    drawIds.Reset();
    containerIds.Reset();
    instanceIds.Reset();
    if (PackagePlayback)
    {
        PackagePlayback->GetDrawSnapshots(transforms, bounds, drawIds, containerIds, instanceIds);
    }
}

int32 ULibraEffectComponent::GetGpuInstanceCount() const
{
    if (Package)
    {
        return PackagePlayback ? PackagePlayback->GetGpuInstanceCount() : 0;
    }
    return GpuEffect && GpuPlayback && GpuPlayback->HasRuntimeState() ? 1 : 0;
}
