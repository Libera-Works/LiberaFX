#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Components/LiberaGameThread.h"

#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Host/LbGameCall.h"
#include "LiberaGpuEffectRuntime.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"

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
    if (!newPackage || !Package)
    {
        Stop();
        if (Package && LastResult != ELiberaRuntimeResult::Ok) return LastResult;
    }
    Package = newPackage;
    LastError.Reset();
    return LastResult = newPackage ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::NotReady;
}

FLiberaEffectPlay* ULiberaEffectComponent::EnsurePackagePlayback()
{
    if (PackagePlayback || !GetOwner()) return PackagePlayback.Get();
    PackagePlayback = MakePimpl<FLiberaEffectPlay>(*this);
#if WITH_EDITOR // the engine has the event, and the preview of another renderer, only there
    FWorldDelegates::OnPreRecreateScene.AddUObject(this, &ULiberaEffectComponent::BeforeNewScene);
#endif
    return PackagePlayback.Get();
}

FLiberaEffectPlay* ULiberaEffectComponent::GetPlay() const
{
    if (!IsValid(this) || IsBeingDestroyed()) return PackagePlayback.Get();
    return const_cast<ULiberaEffectComponent*>(this)->EnsurePackagePlayback();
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
    playback->AssetBindings = AssetBindings;
    playback->bUseRealTime = bUseRealTime;
    if (bUseRealTime) SetTickableWhenPaused(true); // this component ticks the playback, also through the game's pause
    return LastResult = playback->Restart();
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
    return PackagePlayback->AttachExecutionDebugger(generation, containerId, instanceId, invitation);
}

bool ULiberaEffectComponent::IsPlayingAssetOverride() const { return PackagePlayback && PackagePlayback->IsPlayingAssetOverride(); }

void ULiberaEffectComponent::EndPlayback()
{
    if (PackagePlayback) PackagePlayback->LeaveStage();
    SetComponentTickEnabled(false);
}

void ULiberaEffectComponent::BeforeNewScene(UWorld* world) { PackagePlayback->BeforeNewScene(world); }

void ULiberaEffectComponent::HearSignal(const FLiberaGameIoEvent& event)
{
    const auto self = TWeakObjectPtr<ULiberaEffectComponent>(this);
    if (!SignalBindings.IsEmpty()) CallSignalBindings(event);
    if (self.IsValid()) OnSignal.Broadcast(event);
}

auto ULiberaEffectComponent::Finish(float seconds) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::Ok; // nothing plays that could finish
    return LastResult = PackagePlayback->Finish(seconds);
}

// What only the play can do: NotReady without one.
#define LIBERA_ASK_PLAY(...) \
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy); \
    return LastResult = Package && PackagePlayback ? PackagePlayback->__VA_ARGS__ : ELiberaRuntimeResult::NotReady

auto ULiberaEffectComponent::SetNodeParameters(const liberafx::host::ParameterDeltaUpdate* updates, std::size_t updateCount) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(SetNodeParameters(updates, updateCount));
}

auto ULiberaEffectComponent::SetOwnerMatrix(const TArray<double>& values) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(SetOwnerMatrix(values));
}

auto ULiberaEffectComponent::ForceTerminateChild(FGuid containerId, int64 instanceId) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(ForceTerminateChild(containerId, instanceId));
}

auto ULiberaEffectComponent::NotifyEndRequest(FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(NotifyEndRequest(userSignalNodeId));
}

auto ULiberaEffectComponent::NotifyChildEndRequest(FGuid containerId, int64 instanceId, FGuid userSignalNodeId) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(NotifyChildEndRequest(containerId, instanceId, userSignalNodeId));
}

auto ULiberaEffectComponent::DispatchNodeSignal(FGuid nodeId) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(DispatchSignal(nodeId));
}

auto ULiberaEffectComponent::Send(FLiberaNameRef Name, TConstArrayView<double> Values, const TOptional<ELiberaSpatialValueKind>& Kind) -> ELiberaRuntimeResult
{
    const auto result = !Package || !PackagePlayback ? ELiberaRuntimeResult::NotReady
        : Values.IsEmpty() && !Kind ? PackagePlayback->SendSignal(Name) : PackagePlayback->SendValuedSignal(Name, Values, Kind ? static_cast<int32>(*Kind) : -1);
    return AnswerCall(liberafx::GameCallKind::SendSignal, Name, Values, Kind, result);
}

auto ULiberaEffectComponent::SendSignal(FLiberaNameRef name) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Send(name, {}, {});
}

auto ULiberaEffectComponent::SendSignalValues(FLiberaNameRef name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Send(name, values, {});
}

auto ULiberaEffectComponent::SendSignalFloat(FLiberaNameRef name, double value) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Send(name, {value}, {});
}

auto ULiberaEffectComponent::SendSignalColor(FLiberaNameRef name, FLinearColor color) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Send(name, {color.R, color.G, color.B, color.A}, {});
}

auto ULiberaEffectComponent::SendSignalLocation(FLiberaNameRef name, FVector location) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Send(name, {location.X, location.Y, location.Z}, ELiberaSpatialValueKind::Position);
}

auto ULiberaEffectComponent::SendSignalTransform(FLiberaNameRef name, const FTransform& transform) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Send(name, FLiberaEffectPlay::TransformValues(transform), ELiberaSpatialValueKind::Transform);
}

auto ULiberaEffectComponent::SendSignalSpatial(FLiberaNameRef name, ELiberaSpatialValueKind kind, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Send(name, values, kind);
}

auto ULiberaEffectComponent::FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId, FLiberaNameRef name) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(FireInstanceSignal(generation, containerId, instanceId, name));
}

auto ULiberaEffectComponent::FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId, FLiberaNameRef name,
    TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(FireInstanceSignalValue(generation, containerId, instanceId, name, values, -1));
}

auto ULiberaEffectComponent::FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId, FLiberaNameRef name,
    ELiberaSpatialValueKind kind, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LIBERA_ASK_PLAY(FireInstanceSignalValue(generation, containerId, instanceId, name, values, static_cast<int32>(kind)));
}

#undef LIBERA_ASK_PLAY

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
    logicalRenderObjects = nativePrimitives = opaqueBatches = cpuParticleBatches = liveCpuParticles = allocatedInstanceCapacity = 0;
    submittedBytes = 0;
    if (PackagePlayback)
        PackagePlayback->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches, cpuParticleBatches,
            liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
}

void ULiberaEffectComponent::GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const
{
    draws.Reset();
    if (PackagePlayback) PackagePlayback->GetNativeDraws(draws);
}

void ULiberaEffectComponent::GetNativePrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const
{
    primitives.Reset();
    if (PackagePlayback) PackagePlayback->GetNativePrimitiveSortInfo(primitives);
}

int32 ULiberaEffectComponent::GetGpuInstanceCount() const
{
    return Package && PackagePlayback ? PackagePlayback->GetGpuInstanceCount() : 0;
}
