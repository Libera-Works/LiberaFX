#include "LiberaEffectComponent.h"

#include "GameFramework/Actor.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuEffectRuntime.h"

auto ULiberaEffectComponent::SetGpuEffect(ULiberaGpuEffectAsset* newEffect) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (bStopping)
    {
        return LastResult = ELiberaRuntimeResult::Busy;
    }
    if (newEffect)
    {
        FString error;
        if (!newEffect->ValidateProgram(error))
        {
            LastError = MoveTemp(error);
            return LastResult = ELiberaRuntimeResult::InvalidArgument;
        }
    }
    Stop();
    if (Package && LastResult != ELiberaRuntimeResult::Ok)
    {
        return LastResult;
    }
    Package = nullptr;
    if (PackagePlayback)
    {
        PackagePlayback->Package = nullptr;
    }
    ReleaseGpuPlayback();
    GpuEffect = newEffect;
    LastError.Reset();
    return LastResult = newEffect ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::EnsureGpuPlayback() -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!GpuEffect || Package)
    {
        return ELiberaRuntimeResult::InvalidArgument;
    }
    auto actor = GetOwner();
    if (!actor)
    {
        return ELiberaRuntimeResult::NotReady;
    }
    if (!GpuPlayback)
    {
        auto playback = NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient);
        playback->Initialize(actor);
        GpuPlayback = playback;
    }
    if (GpuPlayback->Effect != GpuEffect && !GpuPlayback->SetEffect(GpuEffect))
    {
        LastError = GpuPlayback->LastError;
        ReleaseGpuPlayback();
        return ELiberaRuntimeResult::InvalidArgument;
    }
    if (!GpuPlayback->ConfigureEmitter(GpuSpawnPerSecond, GpuEmitterSeed))
    {
        LastError = GpuPlayback->LastError;
        ReleaseGpuPlayback();
        return ELiberaRuntimeResult::InvalidArgument;
    }
    return ELiberaRuntimeResult::Ok;
}

void ULiberaEffectComponent::ReleaseGpuPlayback()
{
    auto playback = GpuPlayback;
    GpuPlayback = nullptr;
    if (playback)
    {
        playback->Stop();
    }
}
