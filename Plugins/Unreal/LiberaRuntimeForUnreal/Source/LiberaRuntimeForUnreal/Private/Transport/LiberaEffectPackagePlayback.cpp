#include "LiberaEffectComponent.h"

#include "LiberaSpawnableAsset.h"
#include "LiberaGpuEffectRuntime.h"
#include "GameFramework/Actor.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

auto ULiberaEffectComponent::ReportPackageError(ELiberaRuntimeResult result, const FString& message) -> ELiberaRuntimeResult
{
    LastResult = result;
    LastError = message;
    OnRuntimeError.Broadcast(result);
    return result;
}

auto ULiberaEffectComponent::SetPackage(ULiberaSpawnableAsset* newPackage) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (bStopping)
    {
        return ELiberaRuntimeResult::Busy;
    }
    if (newPackage)
    {
        auto result = ELiberaRuntimeResult::UnsupportedBinary;
        result = newPackage->ValidatePackage();
        if (result != ELiberaRuntimeResult::Ok) return LastResult = result;
    }
    Stop();
    if (Package && LastResult != ELiberaRuntimeResult::Ok) return LastResult;
    Package = newPackage;
    GpuEffect = nullptr;
    ReleaseGpuPlayback();
    if (PackagePlayback) PackagePlayback->Package = nullptr;
    LastError.Reset();
    return LastResult = newPackage ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::PlayPackage(bool bRestart) -> ELiberaRuntimeResult
{
    if (!GetOwner()) return LastResult = ELiberaRuntimeResult::NotReady;
    if (!PackagePlayback)
    {
        PackagePlayback = NewObject<ULiberaSpawnableComponent>(GetOwner(), NAME_None, RF_Transient);
        PackagePlayback->bAutoPlay = false;
        PackagePlayback->PlayRate = SyncedPlayRate = PlayRate;
        PackagePlayback->OnHostEvent.AddDynamic(this, &ULiberaEffectComponent::ForwardHostEvent);
        PackagePlayback->OnGameIoEvent.AddDynamic(this, &ULiberaEffectComponent::ForwardGameIoEvent);
        PackagePlayback->OnRuntimeError.AddDynamic(this, &ULiberaEffectComponent::ForwardRuntimeError);
        PackagePlayback->OnSharedFrameCompleted.AddWeakLambda(this, [this, playback = PackagePlayback.Get()]
        {
            if (PackagePlayback == playback) SyncPackageState();
        });
        GetOwner()->AddInstanceComponent(PackagePlayback);
        PackagePlayback->RegisterComponent();
    }
    auto playback = PackagePlayback;
    auto restart = bRestart || playback->Package != Package;
    playback->Package = Package;
    playback->PlacementSource = this;
    playback->EffectAxes = EffectAxes;
    playback->HostUnitsPerMetre = HostUnitsPerMetre;
    playback->bUseSharedSimulation = bUseSharedSimulation;
    playback->AssetBindings = AssetBindings;
    playback->GpuSpawnPerSecond = GpuSpawnPerSecond;
    playback->MaxActivePerTemplate = MaxActivePerTemplate;
    playback->MemoryBudgetBytesPerTemplate = MemoryBudgetBytesPerTemplate;
    playback->EventCapacity = EventCapacity;
    playback->InstructionBudget = PackageInstructionBudget;
    SyncPlayRate();
    playback->EffectCameraOverride = EffectCameraOverride;
    SyncOwnerDiscontinuitySettings();
    if (bSuppressPreviewDebugDraw) playback->ClearPreviewDebugDraw();
    auto result = playback->Play(restart);
    if (PackagePlayback != playback) return LastResult;
    SyncPackageState();
    return LastResult = result;
}

void ULiberaEffectComponent::SyncPlayRate()
{
    if (!PackagePlayback) return;
    if (PlayRate != SyncedPlayRate) PackagePlayback->PlayRate = PlayRate;
    else PlayRate = PackagePlayback->PlayRate;
    SyncedPlayRate = PlayRate;
}

void ULiberaEffectComponent::SyncOwnerDiscontinuitySettings()
{
    if (!PackagePlayback) return;
    PackagePlayback->bDetectReattach = bDetectReattach;
    PackagePlayback->TeleportDistance = TeleportDistance;
    PackagePlayback->bDetectCameraCut = bDetectCameraCut;
}

void ULiberaEffectComponent::ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind)
{
    check(IsInGameThread());
    if (Package && PackagePlayback) PackagePlayback->ReportOwnerDiscontinuity(Previous, New, Kind);
}

void ULiberaEffectComponent::ReportOwnerJump(int32 Kind)
{
    check(IsInGameThread());
    if (Package && PackagePlayback) PackagePlayback->ReportOwnerJump(Kind);
}

void ULiberaEffectComponent::SyncPackageState()
{
    if (!PackagePlayback) return;
    TimeSeconds = LastEvaluatedTimeSeconds = PackagePlayback->TimeSeconds;
    bIsPlaying = PackagePlayback->bIsPlaying;
    bRootFinished = PackagePlayback->bRootFinished;
    LastResult = PackagePlayback->LastResult;
    LastError = PackagePlayback->LastError;
    // The public component is the only tick owner, including after callbacks.
    PackagePlayback->SetComponentTickEnabled(false);
    SetComponentTickEnabled(bIsPlaying || PackagePlayback->HasPendingDebugWork() ||
        PackagePlayback->GetRenderObjectCount() > 0 || PackagePlayback->GetGpuInstanceCount() > 0);
}

int64 ULiberaEffectComponent::GetPackageDebuggerGeneration() const
{
    check(IsInGameThread());
    return PackagePlayback ? PackagePlayback->GetDebuggerGeneration() : 0;
}

auto ULiberaEffectComponent::AttachPackageDebugger(int64 generation, FGuid containerId,
    int64 instanceId, const FString& invitation) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!PackagePlayback) return ELiberaRuntimeResult::NotReady;
    auto result = PackagePlayback->AttachExecutionDebugger(generation, containerId, instanceId, invitation);
    SyncPackageState();
    return result;
}

auto ULiberaEffectComponent::SetNodeParameters(
    const liberafx::host::ParameterDeltaUpdate* updates, std::size_t updateCount) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback)
    {
        return LastResult = ELiberaRuntimeResult::NotReady;
    }
    auto playback = PackagePlayback;
    auto result = playback->SetNodeParameters(updates, updateCount);
    if (PackagePlayback == playback)
    {
        SyncPackageState();
    }
    return LastResult = result;
}

void ULiberaEffectComponent::ReleasePackagePlayback()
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

ELiberaRuntimeResult ULiberaEffectComponent::PopCpuParticleEvent(
    FLiberaCpuParticleEvent& particleEvent, bool& hasEvent)
{
    if (PackagePlayback)
    {
        return PackagePlayback->PopCpuParticleEvent(particleEvent, hasEvent);
    }
    particleEvent = {};
    hasEvent = false;
    return ELiberaRuntimeResult::NotReady;
}

ELiberaRuntimeResult ULiberaEffectComponent::PopScopedCpuParticleEvent(
    FGuid containerId, int64 instanceId, FLiberaCpuParticleEvent& particleEvent, bool& hasEvent)
{
    if (PackagePlayback)
    {
        return PackagePlayback->PopScopedCpuParticleEvent(containerId, instanceId, particleEvent, hasEvent);
    }
    particleEvent = {};
    hasEvent = false;
    return ELiberaRuntimeResult::NotReady;
}

void ULiberaEffectComponent::ForwardHostEvent(const FLiberaSpawnableHostEvent& event)
{
    SyncPackageState();
    OnHostEvent.Broadcast(event);
}

void ULiberaEffectComponent::ForwardGameIoEvent(const FLiberaGameIoEvent& event)
{
    SyncPackageState();
    OnGameIoEvent.Broadcast(event);
}

void ULiberaEffectComponent::ForwardRuntimeError(ELiberaRuntimeResult result)
{
    SyncPackageState();
    OnRuntimeError.Broadcast(result);
}

auto ULiberaEffectComponent::Finish(float seconds) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->Finish(seconds);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::ForceTerminate() -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback)
        return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->ForceTerminate();
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->ForceTerminateChild(containerId, instanceId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::NotifyEndRequest(FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->NotifyEndRequest(userSignalNodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::NotifyChildEndRequest(FGuid containerId, int64 instanceId,
    FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->NotifyChildEndRequest(containerId, instanceId, userSignalNodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::DispatchNodeSignal(FGuid nodeId) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->DispatchSignal(nodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::FireGameSignal(const FString& name) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->FireGameSignal(name);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::SetGameProperty(const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetGameProperty(name, values);
}

auto ULiberaEffectComponent::SetGameSpatialProperty(const FString& name, ELiberaSpatialValueKind kind,
    const TArray<double>& values) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetGameSpatialProperty(name, kind, values);
}

auto ULiberaEffectComponent::SetGameLocationProperty(const FString& name, FVector location) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetGameLocationProperty(name, location);
}

auto ULiberaEffectComponent::SetGameTransformProperty(const FString& name, const FTransform& transform)
    -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetGameTransformProperty(name, transform);
}

auto ULiberaEffectComponent::ConvertEffectToWorld(ELiberaSpatialValueKind kind, const TArray<double>& effectValues,
    TArray<double>& worldValues) const -> ELiberaRuntimeResult
{
    if (PackagePlayback) return PackagePlayback->ConvertEffectToWorld(kind, effectValues, worldValues);
    // Not playing yet: this component's basis, origin at the world origin.
    worldValues.Reset();
    const auto width = kind == ELiberaSpatialValueKind::Transform ? 16 : 3;
    if (effectValues.Num() != width) return ELiberaRuntimeResult::InvalidArgument;
    worldValues.SetNumZeroed(width);
    if (liberafx::effectToWorld(liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre},
            static_cast<liberafx::SpatialValueKind>(kind), effectValues.GetData(), static_cast<std::size_t>(width), nullptr,
            worldValues.GetData()) != liberafx::Result::Ok)
    {
        worldValues.Reset();
        return ELiberaRuntimeResult::InvalidArgument;
    }
    return ELiberaRuntimeResult::Ok;
}

FVector ULiberaEffectComponent::EffectLocationToWorld(FVector effectLocation) const
{
    auto world = TArray<double>{};
    return ConvertEffectToWorld(ELiberaSpatialValueKind::Position, {effectLocation.X, effectLocation.Y, effectLocation.Z},
        world) == ELiberaRuntimeResult::Ok ? FVector(world[0], world[1], world[2]) : FVector(NAN, NAN, NAN);
}

auto ULiberaEffectComponent::SetOwnerMatrix(const TArray<double>& values) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetOwnerMatrix(values);
}

auto ULiberaEffectComponent::GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    generation = 0;
    return Package && PackagePlayback ? PackagePlayback->GetInstanceTarget(containerId, instanceId, generation)
        : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    return Package && PackagePlayback ? PackagePlayback->SetInstanceProperty(generation, containerId, instanceId, name, values)
        : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, TArray<double>& values) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    values.Reset();
    return Package && PackagePlayback ? PackagePlayback->GetInstanceProperty(generation, containerId, instanceId, name, values)
        : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback) return ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->FireInstanceSignal(generation, containerId, instanceId, name);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

bool ULiberaEffectComponent::ReadStatisticsCounters(TMap<FString, uint64>& Counters, uint32& SignalValuesPerFrame) const
{
    return Package && PackagePlayback && PackagePlayback->ReadStatisticsCounters(Counters, SignalValuesPerFrame);
}

void ULiberaEffectComponent::ReadGroupLimits(TArray<FLiberaGroupLimit>& Groups) const
{
    if (Package && PackagePlayback) PackagePlayback->ReadGroupLimits(Groups);
}

bool ULiberaEffectComponent::GetEffectStatistics(FLiberaEffectStatistics& Statistics) const
{
    Statistics = FLiberaEffectStatistics{};
    return Package && PackagePlayback && PackagePlayback->GetEffectStatistics(Statistics);
}

auto ULiberaEffectComponent::ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const -> ELiberaRuntimeResult
{
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    return Package && PackagePlayback ? PackagePlayback->ReadRootValue(nodeId, value, componentCount) : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
    FVector4& value, int32& componentCount) const -> ELiberaRuntimeResult
{
    value = FVector4(0, 0, 0, 0);
    componentCount = 0;
    return Package && PackagePlayback ? PackagePlayback->ReadChildValue(containerId, instanceId, nodeId, value, componentCount)
        : ELiberaRuntimeResult::NotReady;
}

int32 ULiberaEffectComponent::GetRenderObjectCount() const
{
    return PackagePlayback ? PackagePlayback->GetRenderObjectCount() : 0;
}

void ULiberaEffectComponent::GetNativeRenderSubmissionStats(int32& logicalRenderObjects,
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


void ULiberaEffectComponent::GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const
{
    draws.Reset();
    if (PackagePlayback)
    {
        PackagePlayback->GetNativeDraws(draws);
    }
}

void ULiberaEffectComponent::GetNativePrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const
{
    primitives.Reset();
    if (PackagePlayback)
    {
        PackagePlayback->GetNativePrimitiveSortInfo(primitives);
    }
}

int32 ULiberaEffectComponent::GetGpuInstanceCount() const
{
    if (Package)
    {
        return PackagePlayback ? PackagePlayback->GetGpuInstanceCount() : 0;
    }
    return GpuEffect && GpuPlayback && GpuPlayback->HasRuntimeState() ? 1 : 0;
}

// #196: valued signals, forwarded to the package playback.
#define LIBERA_FORWARD_SIGNAL(Call) \
    check(IsInGameThread()); \
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady; \
    auto playback = PackagePlayback; \
    auto result = playback->Call; \
    if (PackagePlayback == playback) SyncPackageState(); \
    return LastResult = result

auto ULiberaEffectComponent::FireGameSignalWithValues(const FString& name, const TArray<double>& values)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(FireGameSignalWithValues(name, values)); }
auto ULiberaEffectComponent::FireGameSignalWithFloat(const FString& name, double value)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(FireGameSignalWithFloat(name, value)); }
auto ULiberaEffectComponent::FireGameSignalWithColor(const FString& name, FLinearColor color)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(FireGameSignalWithColor(name, color)); }
auto ULiberaEffectComponent::FireGameSignalAtLocation(const FString& name, FVector location)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(FireGameSignalAtLocation(name, location)); }
auto ULiberaEffectComponent::FireGameSignalWithTransform(const FString& name, const FTransform& transform)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(FireGameSignalWithTransform(name, transform)); }
auto ULiberaEffectComponent::FireGameSpatialSignal(const FString& name, ELiberaSpatialValueKind kind,
    const TArray<double>& values) -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(FireGameSpatialSignal(name, kind, values)); }
auto ULiberaEffectComponent::FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{ LIBERA_FORWARD_SIGNAL(FireInstanceSignalWithValues(generation, containerId, instanceId, name, values)); }
auto ULiberaEffectComponent::FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, ELiberaSpatialValueKind kind, const TArray<double>& values) -> ELiberaRuntimeResult
{ LIBERA_FORWARD_SIGNAL(FireInstanceSpatialSignal(generation, containerId, instanceId, name, kind, values)); }
#undef LIBERA_FORWARD_SIGNAL
