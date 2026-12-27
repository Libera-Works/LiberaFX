#include "LiberaEffectComponent.h"
#include "LiberaSlotCopies.h"
#include "Components/LiberaGameThread.h"

#include "LiberaSpawnableAsset.h"
#include "LiberaGpuEffectRuntime.h"
#include "GameFramework/Actor.h"

namespace LiberaSlotCopies
{
static uint64 GCopies = 0;

// Names are compared with their case: the playback looks them up as they are written.
static bool Same(const FLiberaPointSetSplineSlot& a, const FLiberaPointSetSplineSlot& b)
{
    return a.Slot.Equals(b.Slot) && a.Splines == b.Splines;
}

static bool Same(const FLiberaBoneSlot& a, const FLiberaBoneSlot& b)
{
    return a.Slot.Equals(b.Slot) && a.Bones.Equals(b.Bones) && a.Skeleton == b.Skeleton;
}

// Every frame comes here, and the slots almost never change.
template <typename T> static void Copy(TArray<T>& to, const TArray<T>& from)
{
    auto same = to.Num() == from.Num();
    for (auto index = 0; same && index < from.Num(); ++index) same = Same(to[index], from[index]);
    if (same) return;
    to = from;
    ++GCopies;
}

uint64 Count() { return GCopies; }
}

auto ULiberaEffectComponent::SetPackage(ULiberaSpawnableAsset* newPackage) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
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

ULiberaSpawnableComponent* ULiberaEffectComponent::EnsurePackagePlayback()
{
    if (PackagePlayback || !GetOwner()) return PackagePlayback;
    PackagePlayback = NewObject<ULiberaSpawnableComponent>(GetOwner(), NAME_None, RF_Transient);
    PackagePlayback->bAutoPlay = false;
    PackagePlayback->PlacementSource = this;
    PackagePlayback->OnHostEvent.AddDynamic(this, &ULiberaEffectComponent::ForwardHostEvent);
    PackagePlayback->OnSignal.AddDynamic(this, &ULiberaEffectComponent::ForwardSignal);
    PackagePlayback->OnPropertyChanged.AddDynamic(this, &ULiberaEffectComponent::ForwardPropertyChanged);
    PackagePlayback->OnError.AddDynamic(this, &ULiberaEffectComponent::ForwardError);
    PackagePlayback->OnSharedFrameCompleted.AddWeakLambda(this, [this, playback = PackagePlayback.Get()]
    {
        if (PackagePlayback == playback) SyncPackageState();
    });
    PackagePlayback->OnHostStarted.AddUObject(this, &ULiberaEffectComponent::CheckSignalBindings);
    GetOwner()->AddInstanceComponent(PackagePlayback);
    PackagePlayback->RegisterComponent();
    return PackagePlayback;
}

auto ULiberaEffectComponent::StartPackage() -> ELiberaRuntimeResult
{
    auto* playback = EnsurePackagePlayback();
    if (!playback)
    {
        bStartFailed = true;
        return LastResult = ELiberaRuntimeResult::NotReady;
    }
    playback->Package = Package;
    playback->EffectAxes = EffectAxes;
    playback->HostUnitsPerMetre = HostUnitsPerMetre;
    playback->bUseSharedSimulation = bUseSharedSimulation;
    playback->AssetBindings = AssetBindings;
    playback->GpuSpawnPerSecond = GpuSpawnPerSecond;
    playback->MaxActivePerTemplate = MaxActivePerTemplate;
    playback->MemoryBudgetBytesPerTemplate = MemoryBudgetBytesPerTemplate;
    playback->EventCapacity = EventCapacity;
    playback->InstructionBudget = PackageInstructionBudget;
    playback->bOverrideSeed = bOverrideSeed;
    playback->Seed = Seed;
    playback->GameTags = GameTags;
    playback->InitialProperties = InitialProperties;
    playback->GameValues = GameValues;
    playback->bUseRealTime = bUseRealTime;
    if (bUseRealTime) SetTickableWhenPaused(true); // this component ticks the playback, also through the game's pause
    playback->TopologyBackend = TopologyBackend;
    playback->bUsePreparedHosts = bUsePreparedHosts;
    playback->PreparedHostCapacity = PreparedHostCapacity;
    playback->PreparationWorkers = PreparationWorkers;
    if (playback->PointSetMeshBakes.IsEmpty()) playback->PointSetMeshBakes = PointSetMeshBakes;
    if (playback->PointSetTextureBakes.IsEmpty()) playback->PointSetTextureBakes = PointSetTextureBakes;
    SyncSettings();
    if (bSuppressPreviewDebugDraw) playback->ClearPreviewDebugDraw();
    const auto result = playback->Restart();
    if (PackagePlayback != playback) return LastResult;
#if WITH_EDITOR
    // Baked while it started; this component is the one that is saved.
    PointSetMeshBakes = playback->PointSetMeshBakes;
    PointSetTextureBakes = playback->PointSetTextureBakes;
#endif
    SyncPackageState();
    return LastResult = result;
}

void ULiberaEffectComponent::SyncSettings()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_SyncSettings);
    if (!PackagePlayback) return;
    PackagePlayback->TimeScale = TimeScale;
    PackagePlayback->bKeepsPreviewReport = bKeepsPreviewReport;
    PackagePlayback->DrawBoxes = DrawBoxes;
    PackagePlayback->EffectCameraOverride = EffectCameraOverride;
    PackagePlayback->FluidLight = FluidLight;
    PackagePlayback->CameraCutDistance = CameraCutDistance;
    PackagePlayback->bSkipUnseenDraws = bSkipUnseenDraws;
    LiberaSlotCopies::Copy(PackagePlayback->SplineSlots, SplineSlots);
    LiberaSlotCopies::Copy(PackagePlayback->BoneSlots, BoneSlots);
    PackagePlayback->bDetectReattach = bDetectReattach;
    PackagePlayback->TeleportDistance = TeleportDistance;
    PackagePlayback->bDetectCameraCut = bDetectCameraCut;
}

void ULiberaEffectComponent::ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind)
{
    LIBERA_GAME_THREAD_OR();
    if (Package && PackagePlayback) PackagePlayback->ReportOwnerDiscontinuity(Previous, New, Kind);
}

void ULiberaEffectComponent::ReportOwnerJump(int32 Kind)
{
    LIBERA_GAME_THREAD_OR();
    if (Package && PackagePlayback) PackagePlayback->ReportOwnerJump(Kind);
}

// #394: true when SyncPackageState would change nothing, as after almost every frame of a playing effect.
bool ULiberaEffectComponent::Mirrors(const ULiberaSpawnableComponent& playback) const
{
    return PackagePlayback == &playback && playback.bIsPlaying && !playback.IsOver() && LastResult == playback.LastResult &&
        LastError.Equals(playback.LastError) && IsComponentTickEnabled() && !playback.IsComponentTickEnabled();
}

void ULiberaEffectComponent::SyncPackageState()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_SyncState);
    if (!PackagePlayback) return;
    LastResult = PackagePlayback->LastResult;
    LastError = PackagePlayback->LastError;
    ClosePlayIfOver();
    // The public component is the only tick owner, including after callbacks.
    PackagePlayback->SetComponentTickEnabled(false);
    SetComponentTickEnabled(PackagePlayback->bIsPlaying || PackagePlayback->NeedsIdleTick() || PackagePlayback->HasPendingDebugWork() ||
        PackagePlayback->GetRenderObjectCount() > 0 || PackagePlayback->GetGpuInstanceCount() > 0);
}

int64 ULiberaEffectComponent::GetPackageDebuggerGeneration() const
{
    LIBERA_GAME_THREAD_OR(0);
    return PackagePlayback ? PackagePlayback->GetDebuggerGeneration() : 0;
}

auto ULiberaEffectComponent::AttachPackageDebugger(int64 generation, FGuid containerId,
    int64 instanceId, const FString& invitation) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!PackagePlayback) return ELiberaRuntimeResult::NotReady;
    auto result = PackagePlayback->AttachExecutionDebugger(generation, containerId, instanceId, invitation);
    SyncPackageState();
    return result;
}

auto ULiberaEffectComponent::SetNodeParameters(
    const liberafx::host::ParameterDeltaUpdate* updates, std::size_t updateCount) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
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
        playback->OnSignal.RemoveAll(this);
        playback->OnHostStarted.RemoveAll(this);
        playback->OnPropertyChanged.RemoveAll(this);
        playback->OnError.RemoveAll(this);
        playback->DestroyComponent();
    }
    SetComponentTickEnabled(false);
}

void ULiberaEffectComponent::ForwardHostEvent(const FLiberaSpawnableHostEvent& event)
{
    SyncPackageState();
    OnHostEvent.Broadcast(event);
}

void ULiberaEffectComponent::ForwardSignal(const FLiberaGameIoEvent& event)
{
    SyncPackageState();
    if (!SignalBindings.IsEmpty()) CallSignalBindings(event);
    if (IsValid(this)) OnSignal.Broadcast(event);
}

void ULiberaEffectComponent::ForwardPropertyChanged(const FLiberaGameIoEvent& event)
{
    SyncPackageState();
    OnPropertyChanged.Broadcast(event);
}

void ULiberaEffectComponent::ForwardError(ELiberaRuntimeResult result, const FString& message)
{
    SyncPackageState();
    OnError.Broadcast(result, message);
}

auto ULiberaEffectComponent::Finish(float seconds) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::Ok; // nothing plays that could finish
    auto playback = PackagePlayback;
    auto result = playback->Finish(seconds);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->ForceTerminateChild(containerId, instanceId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::NotifyEndRequest(FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->NotifyEndRequest(userSignalNodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::NotifyChildEndRequest(FGuid containerId, int64 instanceId,
    FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->NotifyChildEndRequest(containerId, instanceId, userSignalNodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::DispatchNodeSignal(FGuid nodeId) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->DispatchSignal(nodeId);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::SendSignal(FLiberaNameRef name) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    auto playback = PackagePlayback;
    auto result = playback->SendSignal(name);
    if (PackagePlayback == playback) SyncPackageState();
    return LastResult = result;
}

auto ULiberaEffectComponent::GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    generation = 0;
    return Package && PackagePlayback ? PackagePlayback->GetInstanceTarget(containerId, instanceId, generation)
        : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaNameRef name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Package && PackagePlayback ? PackagePlayback->SetInstanceProperty(generation, containerId, instanceId, name, values)
        : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaNameRef name, TArray<double>& values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    values.Reset();
    return Package && PackagePlayback ? PackagePlayback->GetInstanceProperty(generation, containerId, instanceId, name, values)
        : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId,
    FLiberaNameRef name) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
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

FString ULiberaEffectComponent::GetPreviewReport() const
{
    return Package && PackagePlayback ? PackagePlayback->GetPreviewReport() : FString{};
}

bool ULiberaEffectComponent::GetStatistics(FLiberaEffectStatistics& Statistics) const
{
    Statistics = FLiberaEffectStatistics{};
    return Package && PackagePlayback && PackagePlayback->GetStatistics(Statistics);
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
