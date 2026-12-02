#include "LibraEffectComponent.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "Assets/LibraGpuRibbonAuthority.h"
#include "Gpu/LibraGpuEffectRuntime.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "Gpu/LibraGpuRibbonPlacement.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

bool ULibraEffectComponent::HasCookedGpuRibbonPlayback() const
{
    return CookedGpuRibbonSource != nullptr;
}

bool ULibraEffectComponent::ValidateCookedGpuRibbonConfiguration(FString& error) const
{
    const auto owner = GetOwner();
    auto emitterPosition = FVector3f::ZeroVector;
    if (IsValid(owner) &&
        !LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition))
    {
        error = LibraGpuPrivate::worldRibbonPlacementError();
        return false;
    }
    if (Package || !IsRegistered() || !IsValid(owner) || !GetWorld() || !GetWorld()->Scene ||
        owner->IsHidden() ||
        !LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition) ||
        EffectAxes != FIntVector(1, 2, 3) || HostUnitsPerMetre != 1.0 ||
        !AssetBindings.IsEmpty() || EffectCameraOverride ||
        (HasCookedGpuRibbonPlayback() && CookedGpuEmitterSeed != GpuEmitterSeed) ||
        !FMath::IsFinite(PlayRate) || PlayRate <= 0 || PlayRate > MAX_flt)
    {
        error = TEXT("Cooked GPU Ribbon requires one registered visible finite actor with float-range translation, native coordinates EffectAxes=(1,2,3)/HostUnitsPerMetre=1, no Package/AssetBindings/camera override and finite positive PlayRate. Translation is an unconnected spawn Position default only; authored absolute Position/history and rotation/scale are not transformed. World float precision remains limited. Authored static rate replaces component GpuSpawnPerSecond; no normal transparent sorting.");
        return false;
    }
    return true;
}

ELibraRuntimeResult ULibraEffectComponent::PlayCookedGpuRibbon(bool restart)
{
    check(IsInGameThread());
    const auto source = Cast<ULibraGpuRibbonCookedAsset>(GpuEffect);
    if (restart && HasCookedGpuRibbonPlayback())
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
    }
    auto pieMaterialPreview = false;
#if WITH_EDITORONLY_DATA
    pieMaterialPreview = GIsEditor && bExperimentalGpuRibbonMaterialPreview &&
        GetWorld() && GetWorld()->WorldType == EWorldType::PIE;
#endif
    auto error = FString{};
    if (!IsValid(source) || (GIsEditor && !pieMaterialPreview) || !ValidateCookedGpuRibbonConfiguration(error))
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
        SetComponentTickEnabled(false);
        return ReportPackageError(ELibraRuntimeResult::UnsupportedBinary,
            (GIsEditor && !pieMaterialPreview)
                ? TEXT("Actual GPU Ribbon material play is cooked-only unless Experimental PIE Authored Material GPU Ribbon is enabled; Editor/PIE is denied. Vertex-color diagnostic v8 is a different purpose, not material support.")
                : error.IsEmpty() ? TEXT("Choose a registered experimental cooked GPU Ribbon .lfxp v9/v11/v13/v15 asset.") : error);
    }
    if (!restart && CookedGpuRibbonSource == source && GpuPlayback)
    {
        if (!GpuPlayback->Play())
        {
            error = GpuPlayback->LastError;
            ReleaseGpuPlayback();
            bIsPlaying = false;
            SetComponentTickEnabled(false);
            return ReportPackageError(ELibraRuntimeResult::UnsupportedBinary, error);
        }
    }
    else
    {
        ReleaseGpuPlayback(); // Close old scope before replacement, including failures.
        bIsPlaying = false;
        const auto authority = source->GetAuthority();
        auto approval = FLibraGpuRibbonMaterialApproval{};
        if (!IsValid(authority) || !source->ValidateCookedSource(error) ||
            !(pieMaterialPreview ? authority->IssueExperimentalPie(source, approval, error)
                : authority->Issue(source, approval, error)))
        {
            SetComponentTickEnabled(false);
            return ReportPackageError(ELibraRuntimeResult::UnsupportedBinary,
                error.IsEmpty() ? TEXT("Register the trusted cooked GPU artifact/material with its owner before play.") : error);
        }
        const auto runtime = NewObject<ULibraGpuEffectRuntime>(this, NAME_None, RF_Transient);
        runtime->Initialize(GetOwner());
        if (!runtime->ConfigureEmitter(0, GpuEmitterSeed) || !runtime->BeginPrivateRibbon(source, approval))
        {
            error = runtime->LastError;
            runtime->Stop();
            RevokePrivateRibbonApprovalEpoch(approval.Epoch);
            SetComponentTickEnabled(false);
            return ReportPackageError(ELibraRuntimeResult::UnsupportedBinary, error);
        }
        GpuPlayback = runtime;
        CookedGpuRibbonSource = source;
        CookedGpuEmitterSeed = GpuEmitterSeed;
        bCookedSavedTickWhenPaused = PrimaryComponentTick.bTickEvenWhenPaused;
        PrimaryComponentTick.bTickEvenWhenPaused = true;
    }
    LastError.Reset();
    LastResult = ELibraRuntimeResult::Ok; // Initialization admission, not GPU success.
    bRootFinished = false;
    bIsPlaying = true;
    TimeSeconds = LastEvaluatedTimeSeconds = GpuPlayback->GetSimulationTime();
    SetComponentTickEnabled(true);
    Activate();
    return LastResult; // Do not write after a reentrant activation callback.
}

bool ULibraEffectComponent::TickCookedGpuRibbon(float deltaTime)
{
    if (!HasCookedGpuRibbonPlayback())
    {
        return false;
    }
    auto error = FString{};
    const auto runtime = GpuPlayback;
    if (!runtime || CookedGpuRibbonSource != GpuEffect || CookedGpuEmitterSeed != GpuEmitterSeed ||
        !ValidateCookedGpuRibbonConfiguration(error) ||
        !FMath::IsFinite(deltaTime) || deltaTime < 0 ||
        !FMath::IsFinite(double(deltaTime) * PlayRate) || double(deltaTime) * PlayRate > MAX_flt)
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
        SetComponentTickEnabled(false);
        ReportPackageError(ELibraRuntimeResult::UnsupportedBinary,
            error.IsEmpty() ? TEXT("Cooked GPU source/configuration changed or frame input failed; admission closed, no old-effect fallback.") : error);
        return true;
    }
    if (bIsPlaying && !GetWorld()->IsPaused() && deltaTime > 0)
    {
        runtime->Tick(float(double(deltaTime) * PlayRate));
    }
    if (runtime->GetPrivateRibbonFailure(error))
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
        SetComponentTickEnabled(false);
        ReportPackageError(ELibraRuntimeResult::UnsupportedBinary, error);
        return true;
    }
    TimeSeconds = LastEvaluatedTimeSeconds = runtime->GetSimulationTime(); // GT recording clock only.
    return true; // Paused scopes still validate source/placement/authority.
}
