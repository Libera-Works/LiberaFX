#include "LibraEffectComponent.h"

#include "LibraGpuEffectRuntime.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "GameFramework/Actor.h"

ULibraEffectComponent::ULibraEffectComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    bAutoActivate = true;
}

ULibraEffectComponent::~ULibraEffectComponent() = default;

auto ULibraEffectComponent::AttachExecutionDebugger(const FString& invitation) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback)
    {
        return ELibraRuntimeResult::NotReady;
    }
    return AttachPackageDebugger(GetPackageDebuggerGeneration(), FGuid{}, 0, invitation);
}

void ULibraEffectComponent::DetachExecutionDebugger()
{
    check(IsInGameThread());
    if (Package && PackagePlayback)
    {
        PackagePlayback->DetachExecutionDebugger();
        SyncPackageState();
    }
}

void ULibraEffectComponent::AttachLocalDebugger()
{
#if WITH_EDITORONLY_DATA
    auto invitation = MoveTemp(LocalDebuggerInvitation);
    LocalDebuggerInvitation.Reset();
    LastResult = AttachExecutionDebugger(invitation.TrimStartAndEnd());
#endif
}

void ULibraEffectComponent::BeginPlay()
{
    Super::BeginPlay();
    if (bAutoPlay)
    {
        Play();
    }
}

void ULibraEffectComponent::EndPlay(const EEndPlayReason::Type endPlayReason)
{
    Stop();
    if (PackagePlayback && PackagePlayback->HasPrivateCpuSpriteEventBatch())
    {
        const auto result = PackagePlayback->RetirePrivateCpuSpriteEventBatchForTeardown();
        if (result == ELibraRuntimeResult::Ok)
        {
            SyncPackageState();
        }
        else
        {
            UE_LOG(LogTemp, Warning, TEXT("CPU Sprite topology teardown could not report its pending batch before destruction."));
        }
    }
    if (PackagePlayback && PackagePlayback->PrivateCpuSpriteLossId())
    {
        DispatchPrivateCpuSpriteStatusNotice();
        if (PackagePlayback && PackagePlayback->PrivateCpuSpriteLossId() &&
            PackagePlayback->PrivateCpuSpriteLossId() != LastPrivateSpriteNotifiedLossId)
        {
            DispatchPrivateCpuSpriteStatusNotice();
        }
        if (PackagePlayback && PackagePlayback->PrivateCpuSpriteLossId() &&
            PackagePlayback->PrivateCpuSpriteLossId() != LastPrivateSpriteNotifiedLossId)
        {
            UE_LOG(LogTemp, Warning, TEXT("CPU Sprite topology teardown loss notice could not be delivered."));
        }
    }
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::EndPlay(endPlayReason);
}

void ULibraEffectComponent::BeginDestroy()
{
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::BeginDestroy();
}

void ULibraEffectComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULibraEffectComponent::Play(bool bRestart) -> ELibraRuntimeResult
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
    if (!IsRegistered())
    {
        return LastResult = ELibraRuntimeResult::NotReady;
    }
    if (Package && GpuEffect)
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
        if (PackagePlayback && (PackagePlayback->IsPrivateCpuRibbonActive() ||
            PackagePlayback->IsPrivateCpuSpriteTopologyActive()))
        {
            const auto requestedGpu = GpuEffect;
            const auto requestedPackage = Package;
            auto* playback = PackagePlayback.Get();
            const auto stopResult = playback->Stop();
            if (PackagePlayback != playback || !IsValid(playback) || GpuEffect != requestedGpu || Package != requestedPackage)
            {
                return LastResult;
            }
            SyncPackageState();
            if (stopResult != ELibraRuntimeResult::Ok)
            {
                return LastResult = stopResult;
            }
        }
        LastError = TEXT("Assign either an LFXP package or a standalone GPU effect, not both.");
        return LastResult = ELibraRuntimeResult::InvalidArgument;
    }
    if (GpuEffect)
    {
        if (PackagePlayback && PackagePlayback->Package)
        {
            ReleaseGpuPlayback();
            bIsPlaying = false;
            const auto requestedGpu = GpuEffect;
            const auto requestedPackage = Package;
            const auto playback = PackagePlayback;
            auto result = playback->Stop();
            if (PackagePlayback != playback || GpuEffect != requestedGpu || Package != requestedPackage || !IsValid(playback))
            {
                return LastResult;
            }
            if (result != ELibraRuntimeResult::Ok)
            {
                return LastResult = result;
            }
            if (playback->HasPrivateCpuSpriteEventBatch())
            {
                return LastResult = ELibraRuntimeResult::Busy;
            }
            PackagePlayback->Package = nullptr;
        }
        if (Cast<ULibraGpuRibbonCookedAsset>(GpuEffect))
        {
            return PlayCookedGpuRibbon(bRestart);
        }
        auto result = EnsureGpuPlayback();
        if (result != ELibraRuntimeResult::Ok)
        {
            return LastResult = result;
        }
        if (bRestart)
        {
            GpuPlayback->Stop();
        }
        if (!GpuPlayback->Play())
        {
            LastError = GpuPlayback->LastError;
            bIsPlaying = false;
            SetComponentTickEnabled(false);
            return LastResult = ELibraRuntimeResult::UnsupportedBinary;
        }
        LastError.Reset();
        bIsPlaying = true;
        TimeSeconds = LastEvaluatedTimeSeconds = GpuPlayback->GetSimulationTime();
        Activate();
        SetComponentTickEnabled(true);
        return LastResult = ELibraRuntimeResult::Ok;
    }
    if (Package)
    {
        return PlayPackage(bRestart);
    }
    LastError = TEXT("Assign a compiled .lfxp package before playback.");
    return LastResult = ELibraRuntimeResult::NotReady;
}

void ULibraEffectComponent::Pause()
{
    if (HasCookedGpuRibbonPlayback() && GpuPlayback)
    {
        GpuPlayback->Pause();
        bIsPlaying = false;
        SetComponentTickEnabled(true); // Validate paused scope; no simulation advancement.
        return;
    }
    if (GpuEffect && GpuPlayback)
    {
        GpuPlayback->Pause();
        bIsPlaying = false;
        TimeSeconds = LastEvaluatedTimeSeconds = GpuPlayback->GetSimulationTime();
        SetComponentTickEnabled(false);
        return;
    }
    if (PackagePlayback && Package)
    {
        PackagePlayback->Pause();
        SyncPackageState();
        return;
    }
    bIsPlaying = false;
    SetComponentTickEnabled(HasPrivateCpuSpriteEventBatch() || HasPrivateCpuSpriteStatusNotice());
}

void ULibraEffectComponent::Stop()
{
    check(IsInGameThread());
    // The pull-tick guard protects CPU Sprite topology batches. A private CPU
    // Ribbon never creates such a batch (only Sprite topology does, and Play
    // is Busy while one is pending), and its Host-event callbacks run after the
    // frame is published and re-check HostGeneration, so a callback may stop
    // it, including through Deactivate, even when a pull consumer is set.
    const auto ribbonActive = PackagePlayback && PackagePlayback->IsPrivateCpuRibbonActive();
    if (bStopping || bPrivateSpriteNoticeInProgress ||
        (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress && !ribbonActive))
    {
        LastResult = ELibraRuntimeResult::Busy;
        return;
    }
    TGuardValue<bool> stopping(bStopping, true);
    if (HasCookedGpuRibbonPlayback())
    {
        ReleaseGpuPlayback(); // Withdraw GPU before a CPU stop callback can reenter.
    }
    if (PackagePlayback)
    {
        auto result = PackagePlayback->Stop();
        SyncPackageState();
        if (result != ELibraRuntimeResult::Ok)
        {
            LastResult = result;
            return;
        }
    }
    if (GpuPlayback)
    {
        GpuPlayback->Stop();
    }
    bIsPlaying = false;
    TimeSeconds = 0;
    LastEvaluatedTimeSeconds = 0;
    bRootFinished = false;
    LastResult = Package || GpuEffect ? ELibraRuntimeResult::Ok : ELibraRuntimeResult::NotReady;
    SetComponentTickEnabled(HasPrivateCpuSpriteEventBatch() || HasPrivateCpuSpriteStatusNotice());
}

auto ULibraEffectComponent::EvaluateAtTime(double evaluationTimeSeconds) -> ELibraRuntimeResult
{
    if (Package || GpuEffect)
    {
        return ReportPackageError(ELibraRuntimeResult::UnsupportedBinary,
            TEXT("Compiled packages are forward-only; use Play, Pause and Tick rather than seeking."));
    }
    return LastResult = ELibraRuntimeResult::NotReady;
}

void ULibraEffectComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    if (bPrivateSpriteNoticeInProgress || (bPrivateSpritePullEvents && bPrivateSpriteTickInProgress))
    {
        LastResult = ELibraRuntimeResult::Busy;
        return;
    }
    if (PackagePlayback && PackagePlayback->IsPrivateCpuSpriteOperationInProgress())
    {
        LastResult = ELibraRuntimeResult::Busy;
        return;
    }
    TGuardValue<bool> privateSpriteTick(bPrivateSpriteTickInProgress, true);
    if (PackagePlayback && PackagePlayback->HasPrivateCpuSpriteEventBatch() &&
        bPrivateSpritePullEvents && !PrivateSpriteEventConsumer.IsValid() &&
        !PackagePlayback->IsPrivateCpuSpriteBatchQuarantined())
    {
        PackagePlayback->InvalidatePrivateCpuSpritePlayback();
        SyncPackageState();
        LastError = TEXT("CPU Sprite topology batch quarantined because its consumer was lost.");
        LastResult = ELibraRuntimeResult::NotReady;
    }
    if (DispatchPrivateCpuSpriteStatusNotice())
    {
        return;
    }
    Super::TickComponent(deltaTime, tickType, tickFunction);
    if (TickCookedGpuRibbon(deltaTime))
    {
        return;
    }
    if (PackagePlayback && (Package || PackagePlayback->IsPrivateCpuRibbonActive() ||
        PackagePlayback->IsPrivateCpuSpriteTopologyActive()))
    {
        auto playback = PackagePlayback;
        if ((playback->IsPrivateCpuRibbonActive() || playback->IsPrivateCpuSpriteTopologyActive()) && GpuEffect)
        {
            if (playback->IsPrivateCpuSpriteTopologyActive() && playback->HasPrivateCpuSpriteEventBatch())
            {
                playback->InvalidatePrivateCpuSpritePlayback();
                SyncPackageState();
                LastError = TEXT("CPU Sprite topology batch quarantined because a GPU effect was assigned.");
                LastResult = ELibraRuntimeResult::NotReady;
                OnRuntimeError.Broadcast(LastResult);
                return;
            }
            const auto stopResult = playback->Stop();
            if (PackagePlayback != playback || !IsValid(playback))
            {
                return;
            }
            SyncPackageState();
            LastError = TEXT("Private CPU playback stopped because a GPU effect was also assigned.");
            LastResult = stopResult == ELibraRuntimeResult::Ok ? ELibraRuntimeResult::InvalidArgument : stopResult;
            OnRuntimeError.Broadcast(LastResult);
            return;
        }
        playback->PlayRate = PlayRate;
        playback->EffectCameraOverride = EffectCameraOverride;
        if (playback->IsPrivateCpuRibbonActive() || playback->IsPrivateCpuSpriteTopologyActive())
        {
            playback->Package = Package;
            playback->PrivateRibbonProjectAuthority = PrivateRibbonProjectAuthority;
#if WITH_EDITOR
            playback->bExperimentalCpuRibbonColorPreview = bExperimentalCpuRibbonColorPreview;
            playback->bExperimentalCpuRibbonMaterialPreview = bExperimentalCpuRibbonMaterialPreview;
#endif
            playback->EffectAxes = EffectAxes;
            playback->HostUnitsPerMetre = HostUnitsPerMetre;
            playback->AssetBindings = AssetBindings;
        }
        playback->UpdateOwnerPresentation();
        if (PackagePlayback != playback || !IsValid(playback))
        {
            return;
        }
        playback->TickComponent(deltaTime, tickType, nullptr);
        if (PackagePlayback == playback)
        {
            SyncPackageState();
            OnEvaluationCompleted.Broadcast(LastResult, LastEvaluatedTimeSeconds);
        }
        return;
    }
    if (GpuEffect && GpuPlayback)
    {
        GpuPlayback->Tick(deltaTime);
        bIsPlaying = GpuPlayback->bIsPlaying;
        TimeSeconds = LastEvaluatedTimeSeconds = GpuPlayback->GetSimulationTime();
        if (!bIsPlaying)
        {
            SetComponentTickEnabled(false);
        }
    }
}

void ULibraEffectComponent::OnUnregister()
{
    if (PackagePlayback && (PackagePlayback->IsPrivateCpuRibbonMaterialPreviewActive() ||
        PackagePlayback->IsPrivateCpuRibbonSharedSpriteActive()))
    {
        // Unregistering removes the public tick that validates these scopes.
        // Destroy the playback without events, like the material preview;
        // a later Play after re-registration creates a new playback and epoch.
        ReleasePackagePlayback();
    }
    const auto hadGpu = GpuPlayback != nullptr;
    ReleaseGpuPlayback();
    if (hadGpu)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
    Super::OnUnregister();
}

void ULibraEffectComponent::Deactivate()
{
    if (PackagePlayback && (PackagePlayback->IsPrivateCpuRibbonMaterialPreviewActive() ||
        PackagePlayback->IsPrivateCpuRibbonSharedSpriteActive()))
    {
        // The public component owns the playback tick. Leaving the preview or
        // the shared Ribbon/Sprite alive after Super disables that tick would
        // leave stale draws visible without checking their material, project
        // mapping or presentation. Like cooked GPU Ribbon, Activate does not
        // restart them; an explicit Play does.
        Stop();
    }
    if (HasCookedGpuRibbonPlayback())
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
    Super::Deactivate();
}

#if WITH_EDITOR
void ULibraEffectComponent::PostEditChangeProperty(FPropertyChangedEvent& event)
{
    if (HasCookedGpuRibbonPlayback())
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
    Super::PostEditChangeProperty(event);
}
#endif

bool ULibraEffectComponent::ReadComponents(FGuid nodeId, double (&values)[4], uint8 width) const
{
    check(IsInGameThread());
    if (!Package || width == 0 || width > 4)
    {
        return false;
    }
    auto value = FVector4{};
    auto actualWidth = int32{};
    if (ReadRootValue(nodeId, value, actualWidth) != ELibraRuntimeResult::Ok || actualWidth != width)
    {
        return false;
    }
    for (auto lane = 0; lane < width; ++lane)
    {
        values[lane] = value[lane];
    }
    return true;
}

auto ULibraEffectComponent::GetScalar(FGuid nodeId, double& value) const -> bool
{
    value = 0;
    double values[4]{};
    if (!ReadComponents(nodeId, values, 1))
    {
        return false;
    }
    value = values[0];
    return true;
}

auto ULibraEffectComponent::GetVector2(FGuid nodeId, FVector2D& value) const -> bool
{
    value = FVector2D::ZeroVector;
    double values[4]{};
    if (!ReadComponents(nodeId, values, 2))
    {
        return false;
    }
    value = FVector2D(values[0], values[1]);
    return true;
}

auto ULibraEffectComponent::GetVector3(FGuid nodeId, FVector& value) const -> bool
{
    value = FVector::ZeroVector;
    double values[4]{};
    if (!ReadComponents(nodeId, values, 3))
    {
        return false;
    }
    value = FVector(values[0], values[1], values[2]);
    return true;
}

auto ULibraEffectComponent::GetVector4(FGuid nodeId, FVector4& value) const -> bool
{
    value = FVector4(0, 0, 0, 0);
    double values[4]{};
    if (!ReadComponents(nodeId, values, 4))
    {
        return false;
    }
    value = FVector4(values[0], values[1], values[2], values[3]);
    return true;
}

auto ULibraEffectComponent::GetLinearColor(FGuid nodeId, FLinearColor& value) const -> bool
{
    value = FLinearColor::Transparent;
    double values[4]{};
    if (!ReadComponents(nodeId, values, 4))
    {
        return false;
    }
    for (auto component : values)
    {
        if (FMath::Abs(component) > TNumericLimits<float>::Max())
        {
            return false;
        }
    }
    value = FLinearColor(static_cast<float>(values[0]), static_cast<float>(values[1]),
        static_cast<float>(values[2]), static_cast<float>(values[3]));
    return true;
}
