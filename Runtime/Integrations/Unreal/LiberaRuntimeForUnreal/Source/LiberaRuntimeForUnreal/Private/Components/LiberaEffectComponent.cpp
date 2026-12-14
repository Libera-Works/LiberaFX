#include "LiberaEffectComponent.h"

#include "LiberaGpuEffectRuntime.h"
#include "GameFramework/Actor.h"

ULiberaEffectComponent::ULiberaEffectComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    bAutoActivate = true;
}

ULiberaEffectComponent::~ULiberaEffectComponent() = default;

auto ULiberaEffectComponent::AttachExecutionDebugger(const FString& invitation) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (!Package || !PackagePlayback)
    {
        return ELiberaRuntimeResult::NotReady;
    }
    return AttachPackageDebugger(GetPackageDebuggerGeneration(), FGuid{}, 0, invitation);
}

void ULiberaEffectComponent::DetachExecutionDebugger()
{
    check(IsInGameThread());
    if (Package && PackagePlayback)
    {
        PackagePlayback->DetachExecutionDebugger();
        SyncPackageState();
    }
}

void ULiberaEffectComponent::AttachLocalDebugger()
{
#if WITH_EDITORONLY_DATA
    auto invitation = MoveTemp(LocalDebuggerInvitation);
    LocalDebuggerInvitation.Reset();
    LastResult = AttachExecutionDebugger(invitation.TrimStartAndEnd());
#endif
}

ULiberaEffectComponent* ULiberaEffectComponent::SpawnEffectAttached(ULiberaSpawnableAsset* EffectPackage,
    USceneComponent* AttachTo, FName SocketName, FVector Location, FRotator Rotation, bool bAutoPlayEffect)
{
    auto* actor = AttachTo ? AttachTo->GetOwner() : nullptr;
    if (!actor) return nullptr;
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    effect->bAutoPlay = bAutoPlayEffect;
    effect->Package = EffectPackage;
    effect->SetupAttachment(AttachTo, SocketName);
    effect->SetRelativeLocationAndRotation(Location, Rotation);
    actor->AddInstanceComponent(effect);
    // Registering in a world that has begun play runs BeginPlay, which plays when bAutoPlay.
    effect->RegisterComponent();
    if (bAutoPlayEffect && !effect->HasBegunPlay()) effect->Play();
    return effect;
}

void ULiberaEffectComponent::BeginPlay()
{
    Super::BeginPlay();
    if (bAutoPlay)
    {
        Play();
    }
}

void ULiberaEffectComponent::EndPlay(const EEndPlayReason::Type endPlayReason)
{
    Stop();
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::EndPlay(endPlayReason);
}

void ULiberaEffectComponent::BeginDestroy()
{
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::BeginDestroy();
}

void ULiberaEffectComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULiberaEffectComponent::Play(bool bRestart) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (bStopping)
    {
        return LastResult = ELiberaRuntimeResult::Busy;
    }
    if (!IsRegistered())
    {
        return LastResult = ELiberaRuntimeResult::NotReady;
    }
    if (Package && GpuEffect)
    {
        ReleaseGpuPlayback();
        bIsPlaying = false;
        LastError = TEXT("Assign either an LFXP package or a standalone GPU effect, not both.");
        return LastResult = ELiberaRuntimeResult::InvalidArgument;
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
            if (result != ELiberaRuntimeResult::Ok)
            {
                return LastResult = result;
            }
            PackagePlayback->Package = nullptr;
        }
        auto result = EnsureGpuPlayback();
        if (result != ELiberaRuntimeResult::Ok)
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
            return LastResult = ELiberaRuntimeResult::UnsupportedBinary;
        }
        LastError.Reset();
        bIsPlaying = true;
        TimeSeconds = LastEvaluatedTimeSeconds = GpuPlayback->GetSimulationTime();
        Activate();
        SetComponentTickEnabled(true);
        return LastResult = ELiberaRuntimeResult::Ok;
    }
    if (Package)
    {
        return PlayPackage(bRestart);
    }
    LastError = TEXT("Assign a compiled .lfxp package before playback.");
    return LastResult = ELiberaRuntimeResult::NotReady;
}

void ULiberaEffectComponent::Pause()
{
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
    SetComponentTickEnabled(false);
}

void ULiberaEffectComponent::Stop()
{
    check(IsInGameThread());
    if (bStopping)
    {
        LastResult = ELiberaRuntimeResult::Busy;
        return;
    }
    TGuardValue<bool> stopping(bStopping, true);
    if (PackagePlayback)
    {
        auto result = PackagePlayback->Stop();
        SyncPackageState();
        if (result != ELiberaRuntimeResult::Ok)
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
    LastResult = Package || GpuEffect ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::NotReady;
    SetComponentTickEnabled(false);
}

auto ULiberaEffectComponent::EvaluateAtTime(double evaluationTimeSeconds) -> ELiberaRuntimeResult
{
    if (Package || GpuEffect)
    {
        return ReportPackageError(ELiberaRuntimeResult::UnsupportedBinary,
            TEXT("Compiled packages are forward-only; use Play, Pause and Tick rather than seeking."));
    }
    return LastResult = ELiberaRuntimeResult::NotReady;
}

void ULiberaEffectComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    if (PackagePlayback && Package)
    {
        auto playback = PackagePlayback;
        playback->PlayRate = PlayRate;
        playback->EffectCameraOverride = EffectCameraOverride;
        SyncOwnerDiscontinuitySettings();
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

void ULiberaEffectComponent::OnUnregister()
{
    const auto hadGpu = GpuPlayback != nullptr;
    ReleaseGpuPlayback();
    if (hadGpu)
    {
        bIsPlaying = false;
        SetComponentTickEnabled(false);
    }
    Super::OnUnregister();
}

void ULiberaEffectComponent::Deactivate()
{
    Super::Deactivate();
}

#if WITH_EDITOR
void ULiberaEffectComponent::PostEditChangeProperty(FPropertyChangedEvent& event)
{
    Super::PostEditChangeProperty(event);
}
#endif

bool ULiberaEffectComponent::ReadComponents(FGuid nodeId, double (&values)[4], uint8 width) const
{
    check(IsInGameThread());
    if (!Package || width == 0 || width > 4)
    {
        return false;
    }
    auto value = FVector4{};
    auto actualWidth = int32{};
    if (ReadRootValue(nodeId, value, actualWidth) != ELiberaRuntimeResult::Ok || actualWidth != width)
    {
        return false;
    }
    for (auto lane = 0; lane < width; ++lane)
    {
        values[lane] = value[lane];
    }
    return true;
}

auto ULiberaEffectComponent::GetScalar(FGuid nodeId, double& value) const -> bool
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

auto ULiberaEffectComponent::GetVector2(FGuid nodeId, FVector2D& value) const -> bool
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

auto ULiberaEffectComponent::GetVector3(FGuid nodeId, FVector& value) const -> bool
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

auto ULiberaEffectComponent::GetVector4(FGuid nodeId, FVector4& value) const -> bool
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

auto ULiberaEffectComponent::GetLinearColor(FGuid nodeId, FLinearColor& value) const -> bool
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
