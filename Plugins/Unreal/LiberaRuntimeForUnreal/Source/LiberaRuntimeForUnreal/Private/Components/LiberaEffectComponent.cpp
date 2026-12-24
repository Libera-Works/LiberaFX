#include "LiberaEffectComponent.h"
#include "Components/LiberaGameThread.h"

#include "LiberaGpuEffectRuntime.h"
#include "GameFramework/Actor.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

ULiberaEffectComponent::ULiberaEffectComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    bAutoActivate = true;
}

ULiberaEffectComponent::~ULiberaEffectComponent() = default;

auto ULiberaEffectComponent::AttachExecutionDebugger(const FString& invitation) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback)
    {
        return ELiberaRuntimeResult::NotReady;
    }
    return AttachPackageDebugger(GetPackageDebuggerGeneration(), FGuid{}, 0, invitation);
}

void ULiberaEffectComponent::DetachExecutionDebugger()
{
    LIBERA_GAME_THREAD_OR();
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
    LIBERA_GAME_THREAD_OR(nullptr);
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
    bPlayOpen = false; // #290: nobody is told
    if (PackagePlayback) PackagePlayback->EndForOwner(); // #352: no Stop of the game
    Stop();
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::EndPlay(endPlayReason);
}

void ULiberaEffectComponent::BeginDestroy()
{
    bPlayOpen = false;
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::BeginDestroy();
}

void ULiberaEffectComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    bPlayOpen = false;
    ReleasePackagePlayback();
    ReleaseGpuPlayback();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

auto ULiberaEffectComponent::GetState() const -> ELiberaEffectState
{
    LIBERA_GAME_THREAD_OR(ELiberaEffectState::Idle);
    if (bStartFailed) return ELiberaEffectState::Failed;
    if (Package) return PackagePlayback ? PackagePlayback->GetState() : ELiberaEffectState::Idle;
    return bGpuStarted ? ELiberaEffectState::Playing : ELiberaEffectState::Idle;
}

bool ULiberaEffectComponent::IsOver() const
{
    LIBERA_GAME_THREAD_OR(true);
    if (bStartFailed) return true;
    return Package ? !PackagePlayback || PackagePlayback->IsOver() : !bGpuStarted;
}

int64 ULiberaEffectComponent::GetEffectId() const { return Package && PackagePlayback ? PackagePlayback->GetEffectId() : 0; }

bool ULiberaEffectComponent::IsPlaying() const
{
    const auto state = GetState();
    return state == ELiberaEffectState::Playing || state == ELiberaEffectState::Ending;
}

bool ULiberaEffectComponent::IsPaused() const
{
    return Package ? PackagePlayback && PackagePlayback->IsPaused() : bGpuPaused;
}

double ULiberaEffectComponent::GetEffectTime() const
{
    if (GetState() == ELiberaEffectState::Idle) return 0;
    if (Package) return PackagePlayback ? PackagePlayback->TimeSeconds : 0;
    return GpuPlayback ? GpuPlayback->GetSimulationTime() : 0;
}

double ULiberaEffectComponent::GetSteppedSeconds() const
{
    if (Package) return PackagePlayback ? PackagePlayback->RealTimeSeconds : 0;
    return GpuPlayback ? GpuPlayback->GetSimulationTime() : 0;
}

double ULiberaEffectComponent::GetPreviewTime() const
{
    const auto* host = Package && PackagePlayback ? PackagePlayback->RenderHost() : nullptr;
    return FMath::Max(0.0, GetEffectTime() - (host ? host->package().warmupTime : 0.0));
}

auto ULiberaEffectComponent::Play() -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (bStopping) return LastResult = ELiberaRuntimeResult::Busy;
    if (!IsRegistered()) return LastResult = ELiberaRuntimeResult::NotReady;
    // C++ may have assigned another effect without SetPackage: that one starts.
    const auto same = Package ? !GpuEffect && PackagePlayback && PackagePlayback->Package == Package
                              : GpuEffect && GpuPlayback && GpuPlayback->Effect == GpuEffect;
    if (same && (IsPlaying() || GetState() == ELiberaEffectState::Loading)) return SetPaused(false);
    return Start();
}

auto ULiberaEffectComponent::Restart() -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (bStopping) return LastResult = ELiberaRuntimeResult::Busy;
    if (!IsRegistered()) return LastResult = ELiberaRuntimeResult::NotReady;
    return Start();
}

auto ULiberaEffectComponent::StartChosen() -> ELiberaRuntimeResult
{
    bStartFailed = false;
    if (Package && GpuEffect)
    {
        ReleaseGpuPlayback();
        LastError = TEXT("Assign either an LFXP package or a standalone GPU effect, not both.");
        bStartFailed = true;
        return LastResult = ELiberaRuntimeResult::InvalidArgument;
    }
    if (Package) return StartPackage();
    if (GpuEffect) return StartGpuEffect();
    LastError = TEXT("Assign a compiled .lfxp package before playback.");
    bStartFailed = true;
    return LastResult = ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::StartGpuEffect() -> ELiberaRuntimeResult
{
    if (PackagePlayback && PackagePlayback->Package)
    {
        ReleaseGpuPlayback();
        const auto requestedGpu = GpuEffect;
        const auto playback = PackagePlayback;
        const auto result = playback->Stop();
        if (PackagePlayback != playback || GpuEffect != requestedGpu || Package || !IsValid(playback)) return LastResult;
        if (result != ELiberaRuntimeResult::Ok) return LastResult = result;
        PackagePlayback->Package = nullptr;
    }
    const auto result = EnsureGpuPlayback();
    if (result != ELiberaRuntimeResult::Ok)
    {
        bStartFailed = true;
        return LastResult = result;
    }
    GpuPlayback->Stop();
    bGpuPaused = false;
    bGpuStarted = GpuPlayback->Play();
    if (!bGpuStarted)
    {
        LastError = GpuPlayback->LastError;
        bStartFailed = true;
        SetComponentTickEnabled(false);
        return LastResult = ELiberaRuntimeResult::UnsupportedBinary;
    }
    LastError.Reset();
    Activate();
    SetComponentTickEnabled(true);
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::SetPaused(bool bPause) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (Package && PackagePlayback)
    {
        const auto result = PackagePlayback->SetPaused(bPause);
        SyncPackageState();
        return LastResult = result;
    }
    if (bGpuStarted && GpuPlayback && bGpuPaused != bPause)
    {
        if (bPause) GpuPlayback->Pause();
        else GpuPlayback->Play();
        bGpuPaused = bPause;
        SetComponentTickEnabled(!bPause);
    }
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::Stop(const FString& SignalName) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (bStopping) return LastResult = ELiberaRuntimeResult::Busy;
    TGuardValue<bool> stopping(bStopping, true);
    bStartFailed = false;
    if (PackagePlayback)
    {
        const auto result = PackagePlayback->Stop(SignalName);
        SyncPackageState();
        if (result != ELiberaRuntimeResult::Ok) return LastResult = result;
        if (Package && PackagePlayback && PackagePlayback->GetState() != ELiberaEffectState::Idle)
            return LastResult = ELiberaRuntimeResult::Ok; // it got the Signal and ends itself
    }
    if (GpuPlayback) GpuPlayback->Stop();
    bGpuStarted = bGpuPaused = false;
    SetComponentTickEnabled(false);
    ClosePlay(ELiberaFinishReason::Stopped);
    return LastResult = ELiberaRuntimeResult::Ok;
}

void ULiberaEffectComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    if (PackagePlayback && Package)
    {
        auto playback = PackagePlayback;
        SyncSettings();
        playback->UpdateOwnerPresentation();
        if (PackagePlayback != playback || !IsValid(playback))
        {
            return;
        }
        playback->TickComponent(deltaTime, tickType, nullptr);
        if (PackagePlayback == playback) SyncPackageState();
        return;
    }
    if (GpuEffect && GpuPlayback)
    {
        GpuPlayback->Tick(deltaTime);
        if (bGpuStarted && !bGpuPaused && !GpuPlayback->bIsPlaying)
        {
            bGpuStarted = false; // it stops by itself only when it cannot go on
            bStartFailed = true;
            LastError = GpuPlayback->LastError;
            SetComponentTickEnabled(false);
            ClosePlay(ELiberaFinishReason::Failed);
        }
    }
}

void ULiberaEffectComponent::OnUnregister()
{
    const auto hadGpu = GpuPlayback != nullptr;
    ReleaseGpuPlayback();
    if (hadGpu)
    {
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
    if (PackagePlayback) PackagePlayback->SetInitialProperties(InitialProperties); // #424: a playing effect follows
}
#endif
