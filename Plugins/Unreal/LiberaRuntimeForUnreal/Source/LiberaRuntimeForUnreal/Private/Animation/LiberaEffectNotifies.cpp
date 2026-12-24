#include "Animation/LiberaEffectNotifies.h"

#include "Animation/ActiveMontageInstanceScope.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimationInstanceScope.h"
#include "Components/SkeletalMeshComponent.h"
#include "LiberaClipSubsystem.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#if WITH_EDITOR
#include "Logging/MessageLog.h"
#include "Misc/UObjectToken.h"
#endif

namespace LiberaEffectNotifies_detail
{
static int32 montageInstance(const FAnimNotifyEventReference& reference)
{
    const auto* context = reference.GetContextData<UE::Anim::FAnimNotifyMontageInstanceContext>();
    return context ? context->MontageInstanceID : INDEX_NONE;
}

static FLiberaClipMoment momentOf(USkeletalMeshComponent* mesh, UAnimSequenceBase* animation, const FAnimNotifyEventReference& reference)
{
    FLiberaClipMoment moment;
    moment.Mesh = mesh;
    moment.Animation = animation;
    moment.Event = reference.GetNotify();
    moment.NotifyInstance = reference.GetNotifyInstanceID();
    moment.MontageInstance = montageInstance(reference);
    if (const auto* player = reference.GetContextData<UE::Anim::FAnimNotifyAssetPlayerInstanceContext>())
        moment.Player = player->AssetPlayerInstanceID;
    moment.Time = reference.GetCurrentAnimationTime();
    moment.bPlayerActive = reference.IsActiveContext();
    return moment;
}

static FLiberaClipMoment momentOf(const FBranchingPointNotifyPayload& payload)
{
    FLiberaClipMoment moment;
    moment.Mesh = payload.SkelMeshComponent;
    moment.Animation = payload.SequenceAsset;
    moment.Event = payload.NotifyEvent;
    moment.MontageInstance = payload.MontageInstanceID;
    moment.bBranchingPoint = true;
    moment.bLeftRange = payload.bReachedEnd;
    if (moment.Mesh)
    {
        moment.Mesh->ForEachAnimInstance([&](UAnimInstance* animation)
        {
            const auto* instance = animation ? animation->GetMontageInstanceForID(moment.MontageInstance) : nullptr;
            if (instance) moment.Time = instance->GetPosition();
        });
    }
    return moment;
}
}

ULiberaEffectNotify::ULiberaEffectNotify()
{
#if WITH_EDITORONLY_DATA
    NotifyColor = FColor(192, 255, 99);
#endif
}

void ULiberaEffectNotify::OnEffectSpawned_Implementation(ULiberaEffectComponent*, const FLiberaClipBegin&) const
{
}

FString ULiberaEffectNotify::GetNotifyName_Implementation() const
{
    return Package ? Package->GetName() : Super::GetNotifyName_Implementation();
}

#if WITH_EDITOR
void ULiberaEffectNotify::ValidateAssociatedAssets()
{
    if (!Package) return;
    const auto bytes = Package->GetPackageBytes();
    liberafx::SpawnablePackage package;
    if (bytes.Num() == 0 || liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok ||
        package.autoDestroyWhenIdle) return;
    const auto text = FText::Format(NSLOCTEXT("LiberaRuntime", "NotifyNeverEnds",
        "{0} has End automatically when idle off. Unless its own Life Time ends it, each Libera Effect notify leaves an effect that goes on. "
        "Turn it on in the effect, or use Libera Effect (Timed)."), FText::AsCultureInvariant(Package->GetName()));
    FMessageLog log(TEXT("AssetCheck"));
    log.Warning()->AddToken(FUObjectToken::Create(GetContainingAsset()))->AddToken(FTextToken::Create(text));
    if (GIsEditor) log.Notify(text, EMessageSeverity::Warning, true);
}

void ULiberaEffectNotify::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    Super::PostEditChangeProperty(Event);
    if (Event.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiberaEffectNotify, Package)) ValidateAssociatedAssets();
}
#endif

void ULiberaEffectNotify::Spawn(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, UAnimMontage* Montage) const
{
    auto* clips = ULiberaClipSubsystem::IsMovedByHand(Mesh) ? nullptr : ULiberaClipSubsystem::Of(Mesh);
    auto* effect = clips ? clips->Spawn(Mesh, Animation, Package, Place) : nullptr;
    if (!effect) return;
    FLiberaClipBegin begin;
    begin.Mesh = Mesh;
    begin.Animation = Animation;
    begin.Montage = Montage;
    OnEffectSpawned(effect, begin);
}

void ULiberaEffectNotify::Notify(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Reference)
{
    Spawn(Mesh, Animation, Cast<UAnimMontage>(Animation));
    Super::Notify(Mesh, Animation, Reference);
}

ULiberaTimedEffectNotifyState::ULiberaTimedEffectNotifyState(const FObjectInitializer& Initializer) : Super(Initializer)
{
    // Playing the same montage again ends the old range and begins a new one, instead of one that goes on.
    NotifyStateBehaviorFlags |= static_cast<uint8>(EAnimNotifyStateBehaviorFlags::NoMergeOnConcurrentPlay);
#if WITH_EDITORONLY_DATA
    NotifyColor = FColor(192, 255, 99);
#endif
}

void ULiberaTimedEffectNotifyState::OnEffectSpawned_Implementation(ULiberaEffectComponent*, const FLiberaClipBegin&) const
{
}

bool ULiberaTimedEffectNotifyState::OnEffectEnding_Implementation(ULiberaEffectComponent*, const FLiberaClipEnd&) const
{
    return false;
}

FString ULiberaTimedEffectNotifyState::GetNotifyName_Implementation() const
{
    return Package ? Package->GetName() : Super::GetNotifyName_Implementation();
}

void ULiberaTimedEffectNotifyState::NotifyBegin(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, float Duration,
    const FAnimNotifyEventReference& Reference)
{
    if (auto* clips = ULiberaClipSubsystem::Of(Mesh)) clips->Begin(*this, LiberaEffectNotifies_detail::momentOf(Mesh, Animation, Reference), Duration);
    Super::NotifyBegin(Mesh, Animation, Duration, Reference);
}

void ULiberaTimedEffectNotifyState::NotifyTick(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, float DeltaTime,
    const FAnimNotifyEventReference& Reference)
{
    if (auto* clips = ULiberaClipSubsystem::Of(Mesh)) clips->Move(*this, LiberaEffectNotifies_detail::momentOf(Mesh, Animation, Reference));
    Super::NotifyTick(Mesh, Animation, DeltaTime, Reference);
}

void ULiberaTimedEffectNotifyState::NotifyEnd(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Reference)
{
    if (auto* clips = ULiberaClipSubsystem::Of(Mesh)) clips->End(*this, LiberaEffectNotifies_detail::momentOf(Mesh, Animation, Reference));
    Super::NotifyEnd(Mesh, Animation, Reference);
}

// A branching point passes an empty reference on to NotifyBegin and NotifyEnd. What it knows itself is used here; a subclass
// still gets the engine's events.
void ULiberaTimedEffectNotifyState::BranchingPointNotifyBegin(FBranchingPointNotifyPayload& Payload)
{
    const auto duration = Payload.NotifyEvent ? Payload.NotifyEvent->GetDuration() : 0.0f;
    if (auto* clips = ULiberaClipSubsystem::Of(Payload.SkelMeshComponent)) clips->Begin(*this, LiberaEffectNotifies_detail::momentOf(Payload), duration);
    UAnimNotifyState::NotifyBegin(Payload.SkelMeshComponent, Payload.SequenceAsset, duration, FAnimNotifyEventReference());
}

void ULiberaTimedEffectNotifyState::BranchingPointNotifyTick(FBranchingPointNotifyPayload& Payload, float DeltaTime)
{
    if (auto* clips = ULiberaClipSubsystem::Of(Payload.SkelMeshComponent)) clips->Move(*this, LiberaEffectNotifies_detail::momentOf(Payload));
    UAnimNotifyState::NotifyTick(Payload.SkelMeshComponent, Payload.SequenceAsset, DeltaTime, FAnimNotifyEventReference());
}

void ULiberaTimedEffectNotifyState::BranchingPointNotifyEnd(FBranchingPointNotifyPayload& Payload)
{
    if (auto* clips = ULiberaClipSubsystem::Of(Payload.SkelMeshComponent)) clips->End(*this, LiberaEffectNotifies_detail::momentOf(Payload));
    UAnimNotifyState::NotifyEnd(Payload.SkelMeshComponent, Payload.SequenceAsset, FAnimNotifyEventReference());
}
