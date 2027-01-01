#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Components/LiberaGameThread.h"

#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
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
    if (Package && PackagePlayback) PackagePlayback->DetachExecutionDebugger();
}

void ULiberaEffectComponent::AttachLocalDebugger()
{
#if WITH_EDITORONLY_DATA
    auto invitation = MoveTemp(LocalDebuggerInvitation);
    LocalDebuggerInvitation.Reset();
    LastResult = AttachExecutionDebugger(invitation.TrimStartAndEnd());
#endif
}

namespace LiberaEffectSpawn
{
// place: sets where the component stands, before it registers.
static ULiberaEffectComponent* Spawn(AActor* actor, ULiberaSpawnableAsset* package, bool play, EObjectFlags flags,
    TFunctionRef<void(ULiberaEffectComponent&)> place)
{
    if (!actor) return nullptr;
    auto* effect = NewObject<ULiberaEffectComponent>(actor, NAME_None, flags);
    effect->bAutoPlay = play;
    effect->Package = package;
    place(*effect);
    actor->AddInstanceComponent(effect);
    // Registering in a world that has begun play runs BeginPlay, which plays when bAutoPlay.
    effect->RegisterComponent();
    if (play && !effect->HasBegunPlay()) effect->Play();
    return effect;
}
}

ULiberaEffectComponent* ULiberaEffectComponent::SpawnEffectAttached(ULiberaSpawnableAsset* EffectPackage,
    USceneComponent* AttachTo, FName SocketName, FVector Location, FRotator Rotation, bool bAutoPlayEffect)
{
    LIBERA_GAME_THREAD_OR(nullptr);
    return LiberaEffectSpawn::Spawn(AttachTo ? AttachTo->GetOwner() : nullptr, EffectPackage, bAutoPlayEffect, RF_NoFlags, [&](auto& effect)
    {
        effect.SetupAttachment(AttachTo, SocketName);
        effect.SetRelativeLocationAndRotation(Location, Rotation);
    });
}

ULiberaEffectComponent* ULiberaEffectComponent::SpawnEffectAtLocation(const UObject* WorldContextObject,
    ULiberaSpawnableAsset* EffectPackage, FVector Location, FRotator Rotation, bool bAutoPlayEffect, AActor* OwnerActor)
{
    LIBERA_GAME_THREAD_OR(nullptr);
    auto* owner = OwnerActor;
    if (!owner)
    {
        // The actor that every level has, as the engine's own effects do it. It is not hidden, and its EndPlay ends the effect with the level.
        const auto* world = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
        owner = world ? world->GetWorldSettings() : nullptr;
    }
    // Transient without an owner: an editor tool must not save it with the level.
    return LiberaEffectSpawn::Spawn(owner, EffectPackage, bAutoPlayEffect, OwnerActor ? RF_NoFlags : RF_Transient, [&](auto& effect)
    {
        effect.SetAbsolute(true, true, true); // it stands at its own place (FLiberaEffectPlay::OwnerPlacement)
        effect.SetRelativeLocationAndRotation(Location, Rotation);
    });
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
    EndPlayback(); // first: no Stop of the game (#352)
    Stop();
    Super::EndPlay(endPlayReason);
}

void ULiberaEffectComponent::AddReferencedObjects(UObject* self, FReferenceCollector& collector)
{
    Super::AddReferencedObjects(self, collector);
    if (auto& play = CastChecked<ULiberaEffectComponent>(self)->PackagePlayback) play->AddReferencedObjects(collector);
}

void ULiberaEffectComponent::BeginDestroy()
{
    bPlayOpen = false;
    EndPlayback();
    Super::BeginDestroy();
}

void ULiberaEffectComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    bPlayOpen = false;
    EndPlayback();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void ULiberaEffectComponent::OnUnregister()
{
    // #274: a world that is cleaned up or torn down (level unload, world destroyed) takes the effect's GPU buffers and
    // render work with it now, not when garbage collection later reaches the component. An effect that the editor registers again, as at every
    // change in the Details, goes on.
    const auto* world = GetWorld();
    const auto* owner = GetOwner();
    if ((world && (world->IsBeingCleanedUp() || world->bIsTearingDown)) || (owner && owner->IsActorBeingDestroyed())) EndPlayback();
    Super::OnUnregister();
}

auto ULiberaEffectComponent::GetState() const -> ELiberaEffectState
{
    LIBERA_GAME_THREAD_OR(ELiberaEffectState::Idle);
    if (bStartFailed) return ELiberaEffectState::Failed;
    return Package && PackagePlayback ? PackagePlayback->GetState() : ELiberaEffectState::Idle;
}

bool ULiberaEffectComponent::IsOver() const
{
    LIBERA_GAME_THREAD_OR(true);
    if (bStartFailed) return true;
    return !Package || !PackagePlayback || PackagePlayback->IsOver();
}

int64 ULiberaEffectComponent::GetEffectId() const { return Package && PackagePlayback ? PackagePlayback->GetEffectId() : 0; }

bool ULiberaEffectComponent::IsPlaying() const
{
    const auto state = GetState();
    return state == ELiberaEffectState::Playing || state == ELiberaEffectState::Ending;
}

bool ULiberaEffectComponent::IsPaused() const
{
    return Package && PackagePlayback && PackagePlayback->IsPaused();
}

double ULiberaEffectComponent::GetEffectTime() const
{
    if (GetState() == ELiberaEffectState::Idle) return 0;
    return Package && PackagePlayback ? PackagePlayback->TimeSeconds : 0;
}

double ULiberaEffectComponent::GetSteppedSeconds() const
{
    return Package && PackagePlayback ? PackagePlayback->RealTimeSeconds : 0;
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
    // A package that was assigned since waits for Restart.
    if (Package && PackagePlayback && PackagePlayback->Package && (IsPlaying() || GetState() == ELiberaEffectState::Loading)) return SetPaused(false);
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
    if (Package) return StartPackage();
    LastError = TEXT("Assign a compiled .lfxp package before playback.");
    return RefuseStart(ELiberaRuntimeResult::NotReady);
}

auto ULiberaEffectComponent::RefuseStart(ELiberaRuntimeResult result) -> ELiberaRuntimeResult
{
    const auto message = LastError;
    bStartFailed = true;
    auto* playback = EnsurePackagePlayback();
    if (!playback) bPlayOpen = false;
    else if (playback->PlayWithoutPackage() == ELiberaRuntimeResult::Ok)
    {
        LastError = message;
        (void)playback->Fail(result);
    }
    LastError = message;
    return LastResult = result;
}

auto ULiberaEffectComponent::SetPaused(bool bPause) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return LastResult = Package && PackagePlayback ? PackagePlayback->SetPaused(bPause) : ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::Stop(FLiberaNameRef SignalName) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (bStopping) return LastResult = ELiberaRuntimeResult::Busy;
    TGuardValue<bool> stopping(bStopping, true);
    bStartFailed = false;
    if (PackagePlayback)
    {
        const auto result = PackagePlayback->Stop(SignalName);
        if (result != ELiberaRuntimeResult::Ok) return LastResult = result;
        if (Package && PackagePlayback && PackagePlayback->GetState() != ELiberaEffectState::Idle)
            return LastResult = ELiberaRuntimeResult::Ok; // it got the Signal and ends itself
    }
    SetComponentTickEnabled(false);
    return LastResult = ELiberaRuntimeResult::Ok;
}

void ULiberaEffectComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    if (PackagePlayback && Package)
    {
        const auto self = TWeakObjectPtr<ULiberaEffectComponent>(this);
        PackagePlayback->UpdateOwnerPresentation();
        if (self.IsValid()) PackagePlayback->Tick(deltaTime);
    }
}

#if WITH_EDITOR
void ULiberaEffectComponent::PostEditChangeProperty(FPropertyChangedEvent& event)
{
    Super::PostEditChangeProperty(event);
    if (PackagePlayback) PackagePlayback->FollowInitialProperties(); // #424: a playing effect follows
}
#endif
