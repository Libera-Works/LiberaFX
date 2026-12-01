#include "LibraEffectComponent.h"

#include "GameFramework/Actor.h"
#include "LibraGpuEffectAsset.h"
#include "LibraGpuEffectRuntime.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"

auto ULibraEffectComponent::SetGpuEffect(ULibraGpuEffectAsset* newEffect) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (bStopping || bPrivateSpriteNoticeInProgress || bPrivateSpriteDeferredRuntimeError ||
        (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    if (PackagePlayback && (PackagePlayback->HasPrivateCpuSpriteEventBatch() || PackagePlayback->PrivateCpuSpriteLossId() ||
        PackagePlayback->IsPrivateCpuSpriteOperationInProgress()))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    if (HasCookedGpuRibbonPlayback())
    {
        ReleaseGpuPlayback(); // Failed replacement must not leave the old material drawing.
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
    if (newEffect)
    {
        FString error;
        const auto ribbon = Cast<ULibraGpuRibbonCookedAsset>(newEffect);
        if (!(ribbon ? ribbon->ValidateCookedSource(error) : newEffect->ValidateProgram(error)))
        {
            LastError = MoveTemp(error);
            return LastResult = ELibraRuntimeResult::InvalidArgument;
        }
    }
    Stop();
    if (Package && LastResult != ELibraRuntimeResult::Ok)
    {
        return LastResult;
    }
    if (PackagePlayback && (PackagePlayback->HasPrivateCpuSpriteEventBatch() || PackagePlayback->PrivateCpuSpriteLossId()))
    {
        return LastResult = ELibraRuntimeResult::Busy;
    }
    Package = nullptr;
    if (PackagePlayback)
    {
        PackagePlayback->Package = nullptr;
    }
    ReleaseGpuPlayback();
    GpuEffect = newEffect;
    LastError.Reset();
    return LastResult = newEffect ? ELibraRuntimeResult::Ok : ELibraRuntimeResult::NotReady;
}

auto ULibraEffectComponent::EnsureGpuPlayback() -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!GpuEffect || Package)
    {
        return ELibraRuntimeResult::InvalidArgument;
    }
    auto actor = GetOwner();
    if (!actor)
    {
        return ELibraRuntimeResult::NotReady;
    }
    if (HasCookedGpuRibbonPlayback())
    {
        ReleaseGpuPlayback();
    }
    if (!GpuPlayback)
    {
        auto playback = NewObject<ULibraGpuEffectRuntime>(actor, NAME_None, RF_Transient);
        playback->Initialize(actor);
        GpuPlayback = playback;
    }
    if (GpuPlayback->Effect != GpuEffect && !GpuPlayback->SetEffect(GpuEffect))
    {
        LastError = GpuPlayback->LastError;
        ReleaseGpuPlayback();
        return ELibraRuntimeResult::InvalidArgument;
    }
    if (!GpuPlayback->ConfigureEmitter(GpuSpawnPerSecond, GpuEmitterSeed))
    {
        LastError = GpuPlayback->LastError;
        ReleaseGpuPlayback();
        return ELibraRuntimeResult::InvalidArgument;
    }
    return ELibraRuntimeResult::Ok;
}

void ULibraEffectComponent::ReleaseGpuPlayback()
{
    auto playback = GpuPlayback;
    GpuPlayback = nullptr;
    if (CookedGpuRibbonSource)
    {
        PrimaryComponentTick.bTickEvenWhenPaused = bCookedSavedTickWhenPaused;
    }
    CookedGpuRibbonSource = nullptr;
    if (playback)
    {
        playback->Stop();
    }
}
