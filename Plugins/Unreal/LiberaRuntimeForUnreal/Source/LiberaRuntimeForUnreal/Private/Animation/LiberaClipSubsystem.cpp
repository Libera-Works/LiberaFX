#include "LiberaClipSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/BlendSpace.h"
#include "Animation/LiberaEffectNotifies.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/Numbers.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaClips, Log, All);

namespace LiberaClipSubsystem_detail
{
// Seconds. The end of a montage is held a little before the end of its last section, and times are rounded.
constexpr float kLbTimeTolerance = int32(LIBERA_CLIP_TOLERANCE_US) / 1e6f;

static FAnimMontageInstance* instanceOf(USkeletalMeshComponent* mesh, int32 id, UAnimInstance** player = nullptr)
{
    FAnimMontageInstance* found = nullptr;
    if (!mesh || id == INDEX_NONE) return nullptr;
    mesh->ForEachAnimInstance([&](UAnimInstance* animation)
    {
        if (found || !animation) return;
        found = animation->GetMontageInstanceForID(id);
        if (found && player) *player = animation;
    });
    return found;
}

static bool ownerGoes(const USkeletalMeshComponent* mesh)
{
    if (!IsValid(mesh) || mesh->IsBeingDestroyed() || !mesh->IsRegistered()) return true;
    const auto* actor = mesh->GetOwner();
    const auto* world = mesh->GetWorld();
    if (!IsValid(actor) || actor->IsActorBeingDestroyed() || !world || world->bIsTearingDown) return true;
    // A level that is unloaded stops the montages while the mesh still counts as registered.
    const auto* level = actor->GetLevel();
    return level && level->bIsBeingRemoved;
}

static void release(ULiberaEffectComponent* effect)
{
    // An effect that stays where it began has an actor of its own.
    if (auto* actor = Cast<ALiberaEffectActor>(effect->GetOwner())) actor->Destroy();
    else effect->DestroyComponent();
}
}

ULiberaClipSubsystem* ULiberaClipSubsystem::Of(const USkeletalMeshComponent* Mesh)
{
    const auto* world = Mesh ? Mesh->GetWorld() : nullptr;
    return world ? world->GetSubsystem<ULiberaClipSubsystem>() : nullptr;
}

bool ULiberaClipSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE || WorldType == EWorldType::Editor ||
        WorldType == EWorldType::EditorPreview || WorldType == EWorldType::GamePreview;
}

void ULiberaClipSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ULiberaClipSubsystem::WorldGoes);
    if (auto* editor = ILiberaEditorServices::Get()) Preview = editor->MakeClipPreview(*this);
}

void ULiberaClipSubsystem::Deinitialize()
{
    Preview.Reset();
    FWorldDelegates::OnWorldBeginTearDown.RemoveAll(this);
    Super::Deinitialize();
}

// The world does not tick any more, and a branching point hears nothing of its end. The actors are still there now.
void ULiberaClipSubsystem::WorldGoes(UWorld* World)
{
    if (World != GetWorld()) return;
    while (Plays.Num() > 0)
    {
        FLiberaClipEnd end;
        end.Reason = ELiberaClipEndReason::OwnerGone;
        end.Progress = ProgressAt(Plays.Last(), Plays.Last().Last, false);
        Finish(Plays.Num() - 1, end);
    }
}

TStatId ULiberaClipSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(ULiberaClipSubsystem, STATGROUP_Tickables);
}

ULiberaEffectComponent* ULiberaClipSubsystem::Spawn(USkeletalMeshComponent* Mesh, const UAnimSequenceBase* Animation,
    ULiberaSpawnableAsset* Package, const FLiberaClipPlace& Place)
{
    auto* owner = Mesh ? Mesh->GetOwner() : nullptr;
    if (!owner || !Package) return nullptr;
    if (!Place.Socket.IsNone() && !Mesh->DoesSocketExist(Place.Socket))
    {
        auto told = false;
        ToldSockets.Add({FName(*GetPathNameSafe(Animation)), Place.Socket}, &told);
        if (!told)
        {
            UE_LOG(LogLiberaClips, Warning, TEXT("LIBERA FX: %s plays an effect at the socket %s, which %s does not have. The effect does not play."),
                *GetNameSafe(Animation), *Place.Socket.ToString(), *GetNameSafe(Mesh->GetSkinnedAsset()));
        }
        return nullptr;
    }
    const FTransform offset(Place.Rotation, Place.Location, Place.Scale);
    ULiberaEffectComponent* effect = nullptr;
    if (Place.bAttached)
    {
        effect = NewObject<ULiberaEffectComponent>(owner, NAME_None, RF_Transient);
        effect->bAutoPlay = false;
        effect->Package = Package;
        effect->SetupAttachment(Mesh, Place.Socket);
        effect->SetRelativeTransform(offset);
        effect->RegisterComponent();
    }
    else
    {
        // The owner of an effect is its actor's root unless the effect itself is the root: an actor of its own.
        const auto place = offset * Mesh->GetSocketTransform(Place.Socket);
        FActorSpawnParameters parameters;
        parameters.ObjectFlags |= RF_Transient;
        parameters.bDeferConstruction = true;
        parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* actor = GetWorld()->SpawnActor<ALiberaEffectActor>(ALiberaEffectActor::StaticClass(), place, parameters);
        if (!actor) return nullptr;
        effect = actor->EffectComponent;
        effect->bAutoPlay = false;
        effect->Package = Package;
        actor->FinishSpawning(place);
    }
    Spawned.Add(effect);
    if (effect->Play() != ELiberaRuntimeResult::Ok)
    {
        // Nobody else sees it: the effect is removed again in this frame.
        auto told = false;
        ToldStarts.Add({FName(*GetPathNameSafe(Animation)), FName(*Package->GetPathName())}, &told);
        if (!told) UE_LOG(LogLiberaClips, Warning, TEXT("LIBERA FX: the effect %s on %s does not start: %s"), *Package->GetName(), *GetNameSafe(Animation), *effect->LastError);
    }
    return effect;
}

void ULiberaClipSubsystem::Begin(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment, float Duration)
{
    using namespace LiberaClipSubsystem_detail;
    if (IsMovedByHand(Moment.Mesh) || TakeUp(State, Moment)) return;
    auto* shown = Preview ? Preview->Take(State, Moment.Mesh) : nullptr; // it goes on from the picture that the editor showed
    auto* effect = shown ? shown : Spawn(Moment.Mesh, Moment.Animation, State.Package, State.Place);
    if (!effect) return;
    FPlay play;
    play.State = &State;
    play.Mesh = Moment.Mesh;
    play.Effect = effect;
    play.NotifyInstance = Moment.NotifyInstance;
    play.MontageInstance = Moment.MontageInstance;
    play.AnimationPlayer = Moment.Player;
    play.Animation = Moment.Animation;
    play.bBranchingPoint = Moment.bBranchingPoint;
    play.From = Moment.Event ? Moment.Event->GetTriggerTime() : 0;
    play.To = Moment.Event ? Moment.Event->GetEndTriggerTime() : Duration;
    play.Weight = Moment.Event ? Moment.Event->TriggerWeightThreshold : 0;
    play.First = play.Last = Moment.Time;
    play.Length = Moment.MontageInstance == INDEX_NONE && Moment.Animation ? Moment.Animation->GetPlayLength() : 0;
    play.bShare = play.Length > 0;
    if (auto* single = Moment.Mesh->GetSingleNodeInstance(); single && Moment.MontageInstance == INDEX_NONE)
    {
        play.bShare = Cast<UBlendSpace>(single->GetCurrentAsset()) != nullptr;
        play.bSeconds = !play.bShare;
    }
    Observe(play, Moment.Time);
    UAnimInstance* player = nullptr;
    if (const auto* instance = instanceOf(Moment.Mesh, Moment.MontageInstance, &player))
    {
        play.Montage = instance->Montage;
        play.Player = player;
        // An interrupted montage sends nothing any more, so one that is stopped already fades in its normal way.
        play.bBlendingOut = instance->IsStopped();
        player->OnMontageBlendingOut.AddUniqueDynamic(this, &ULiberaClipSubsystem::MontageBlendsOut);
    }
    Plays.Add(play);
    if (shown) return; // the project's function has seen it

    FLiberaClipBegin begin;
    begin.Mesh = Moment.Mesh;
    begin.Animation = Moment.Animation;
    begin.Montage = play.Montage.Get();
    begin.Duration = Duration;
    begin.Offset = FMath::Clamp(SecondsOf(play, Moment.Time) - play.From, 0.0f, Duration);
    State.OnEffectSpawned(effect, begin);
}

// The engine begins a range again that it ended only for the moment: at rate 0, in a pause, and in every frame for a sequence
// that PlayAnimation plays, whose player has no id.
bool ULiberaClipSubsystem::TakeUp(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment)
{
    using namespace LiberaClipSubsystem_detail;
    const auto* instance = instanceOf(Moment.Mesh, Moment.MontageInstance);
    for (auto& play : Plays)
    {
        if (!play.bHeld || play.State != &State || play.Mesh != Moment.Mesh || play.MontageInstance != Moment.MontageInstance ||
            play.AnimationPlayer != Moment.Player || play.bBranchingPoint != Moment.bBranchingPoint) continue;
        play.bHeld = false;
        play.NotifyInstance = Moment.NotifyInstance;
        Observe(play, play.Last);
        play.Last = Moment.Time;
        return true;
    }
    // Backwards, a branching point begins the range once more at its start, where it has just ended.
    return Moment.bBranchingPoint && instance && instance->GetPlayRate() < 0 && Moment.Event &&
        Moment.Time <= Moment.Event->GetTriggerTime() + kLbTimeTolerance;
}

// A blend space gives the time as a share of the length, and the engine does not say so. The range goes on only while the
// time is inside it, so the unit that puts a time outside is the wrong one.
void ULiberaClipSubsystem::Observe(FPlay& Play, float Time) const
{
    using namespace LiberaClipSubsystem_detail;
    if (!Play.bSeconds || !Play.bShare) return;
    const auto inside = [&](float seconds) { return seconds >= Play.From - kLbTimeTolerance && seconds <= Play.To + kLbTimeTolerance; };
    const auto seconds = inside(Time), share = Time <= 1 + kLbTimeTolerance && inside(Time * Play.Length);
    if (seconds == share) return;
    Play.bSeconds = seconds;
    Play.bShare = share;
}

float ULiberaClipSubsystem::SecondsOf(const FPlay& Play, float Time) const
{
    return Play.bSeconds ? Time : Time * Play.Length;
}

float ULiberaClipSubsystem::ProgressAt(const FPlay& Play, float Time, bool bBackwards) const
{
    const auto length = Play.To - Play.From;
    const auto seconds = SecondsOf(Play, Time);
    return length > 0 ? FMath::Clamp((bBackwards ? Play.To - seconds : seconds - Play.From) / length, 0.0f, 1.0f) : 0.0f;
}

int32 ULiberaClipSubsystem::Find(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment) const
{
    return Plays.IndexOfByPredicate([&](const FPlay& play)
    {
        return !play.bHeld && play.State == &State && play.Mesh == Moment.Mesh && play.NotifyInstance == Moment.NotifyInstance &&
            (!Moment.bBranchingPoint || play.MontageInstance == Moment.MontageInstance);
    });
}

void ULiberaClipSubsystem::Move(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment)
{
    const auto index = Find(State, Moment);
    if (index == INDEX_NONE)
    {
        if (Preview && Moment.Event && Preview->Shows(State, Moment.Mesh)) Begin(State, Moment, Moment.Event->GetDuration());
        return;
    }
    // After a jump the time is outside the range. How far the effect came stays as it was.
    auto& play = Plays[index];
    if (play.MontageInstance == INDEX_NONE) Observe(play, play.Last); // the range went on after it, so it was inside
    if (play.MontageInstance == INDEX_NONE || (Moment.Time >= play.From && Moment.Time <= play.To)) play.Last = Moment.Time;
    // The engine still ticks a queued range in the frame that passes its end, and ends it in the next one. The effect ends here, or
    // it would make one more frame outside. A range within one frame keeps its frame.
    if (Moment.bBranchingPoint || play.bSeconds == play.bShare || Moment.Time <= play.First ||
        SecondsOf(play, Moment.Time) <= play.To + LiberaClipSubsystem_detail::kLbTimeTolerance) return;
    const auto end = Describe(play, Moment);
    if (end.Reason == ELiberaClipEndReason::ReachedEnd) Finish(index, end);
}

void ULiberaClipSubsystem::MontageBlendsOut(UAnimMontage* Montage, bool bInterrupted)
{
    // An animation that is torn down stops its montages first. A branching point hears nothing after that.
    for (auto index = Plays.Num() - 1; index >= 0; --index)
    {
        if (Plays[index].Montage != Montage || !LiberaClipSubsystem_detail::ownerGoes(Plays[index].Mesh.Get())) continue;
        FLiberaClipEnd end;
        end.Reason = ELiberaClipEndReason::OwnerGone;
        end.Progress = ProgressAt(Plays[index], Plays[index].Last, false);
        Finish(index, end);
        index = FMath::Min(index, Plays.Num()); // the project's function may have ended others
    }
    // The event names the montage, not its play. The play it is about is the one that is stopped now.
    for (auto& play : Plays)
    {
        if (play.Montage != Montage || play.bBlendingOut || !play.Player.IsValid()) continue;
        const auto* instance = play.Player->GetMontageInstanceForID(play.MontageInstance);
        if (instance && !instance->IsStopped()) continue;
        play.bBlendingOut = true;
        play.bInterrupted = bInterrupted;
    }
}

// The table of docs/design/clips.md §3: the first row that holds.
ELiberaClipEndReason ULiberaClipSubsystem::Reason(const FPlay& Play, const FLiberaClipMoment& Moment, bool& bBackwards) const
{
    using namespace LiberaClipSubsystem_detail;
    auto* mesh = Play.Mesh.Get();
    const auto* instance = instanceOf(mesh, Play.MontageInstance);
    const auto fromMontage = Play.MontageInstance != INDEX_NONE;
    const auto time = SecondsOf(Play, Moment.Time);
    bBackwards = instance ? instance->GetPlayRate() * (instance->Montage ? instance->Montage->RateScale : 1) < 0 : Moment.Time < Play.First;
    if (ownerGoes(mesh)) return ELiberaClipEndReason::OwnerGone;

    if (Moment.bBranchingPoint)
    {
        // The engine stops exactly at the end of the range. Another time outside it was reached by a jump.
        const auto end = bBackwards ? Play.From : Play.To;
        if (Moment.bLeftRange && FMath::Abs(time - end) <= kLbTimeTolerance) return ELiberaClipEndReason::ReachedEnd;
    }
    // A looped sequence is evaluated on the other side of the range when it has played over its own end.
    else if (bBackwards ? time <= Play.From + kLbTimeTolerance || (!fromMontage && time > Play.To)
                        : time >= Play.To - kLbTimeTolerance || (!fromMontage && time < Play.From))
    {
        return ELiberaClipEndReason::ReachedEnd;
    }
    if (Play.bBlendingOut && Play.bInterrupted) return ELiberaClipEndReason::Interrupted;
    if (Play.bBlendingOut && (!instance || instance->GetWeight() <= Play.Weight)) return ELiberaClipEndReason::BlendingOut;
    if (instance && instance->IsActive() && (instance->GetPosition() < Play.From || instance->GetPosition() > Play.To))
    {
        return ELiberaClipEndReason::Jumped;
    }
    if (!fromMontage && !Moment.bPlayerActive) return ELiberaClipEndReason::BlendingOut;
    return ELiberaClipEndReason::Unknown;
}

FLiberaClipEnd ULiberaClipSubsystem::Describe(const FPlay& Known, const FLiberaClipMoment& Moment) const
{
    FLiberaClipEnd end;
    auto backwards = false;
    auto Play = Known;
    end.Reason = Reason(Play, Moment, backwards);
    if (Play.bSeconds && Play.bShare && end.Reason != ELiberaClipEndReason::ReachedEnd && end.Reason != ELiberaClipEndReason::OwnerGone)
    {
        // Both units are possible until now. In seconds nothing explains the end; as a share it may be the end of the range.
        Play.bSeconds = false;
        if (const auto share = Reason(Play, Moment, backwards); share == ELiberaClipEndReason::ReachedEnd) end.Reason = share;
        else Play.bSeconds = true;
    }
    // A branching point gives the time after a jump, and an animation that is torn down gives none.
    const auto keeps = end.Reason != ELiberaClipEndReason::ReachedEnd && (Moment.bBranchingPoint || end.Reason == ELiberaClipEndReason::OwnerGone);
    const auto last = keeps ? Play.Last : Moment.Time;
    end.Progress = ProgressAt(Play, last, backwards);
    return end;
}

// The montage waits inside the range: its rate is 0, or it is paused.
bool ULiberaClipSubsystem::Stands(const FPlay& Play) const
{
    using namespace LiberaClipSubsystem_detail;
    auto* mesh = Play.Mesh.Get();
    if (ownerGoes(mesh)) return false;
    const auto* instance = instanceOf(mesh, Play.MontageInstance);
    return instance && instance->IsActive() && (!instance->IsPlaying() || FMath::IsNearlyZero(instance->GetPlayRate())) &&
        instance->GetPosition() >= Play.From && instance->GetPosition() <= Play.To;
}

void ULiberaClipSubsystem::End(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment)
{
    const auto index = Find(State, Moment);
    if (index == INDEX_NONE) return;
    auto& play = Plays[index];
    const auto end = Describe(play, Moment);
    // Where a branching point has just begun the range, the engine can end it once more, and begins it again in the next step:
    // always when it plays backwards, else when an update stops exactly at the start.
    const auto* instance = LiberaClipSubsystem_detail::instanceOf(Moment.Mesh, Moment.MontageInstance);
    const auto falseEnd = Moment.bBranchingPoint && Moment.bLeftRange && instance &&
        FMath::Abs(Moment.Time - (instance->GetPlayRate() < 0 ? play.To : play.From)) <= LiberaClipSubsystem_detail::kLbTimeTolerance;
    // A player without an id ends the range in every frame, also in the last one that is still inside.
    const auto everyFrame = Moment.MontageInstance == INDEX_NONE && Moment.Player == 0 && end.Reason != ELiberaClipEndReason::OwnerGone;
    if (falseEnd || everyFrame || (end.Reason == ELiberaClipEndReason::Unknown && (Stands(play) || Moment.MontageInstance == INDEX_NONE)))
    {
        play.bHeld = true;
        play.HeldEnd = end;
        play.Last = Moment.Time;
        return;
    }
    Finish(index, end);
}

void ULiberaClipSubsystem::Finish(int32 Index, FLiberaClipEnd End)
{
    const auto play = Plays[Index];
    Plays.RemoveAtSwap(Index);
    End.Animation = play.Animation.Get();
    End.Montage = play.Montage.Get();
    if (End.Reason == ELiberaClipEndReason::ReachedEnd) End.Progress = 1;
    if (auto* player = play.Player.Get(); player && End.Montage)
    {
        for (const auto* other : player->MontageInstances)
        {
            if (!other || !other->IsActive() || !other->Montage || other->GetInstanceID() == play.MontageInstance ||
                other->Montage->GetGroupName() != End.Montage->GetGroupName()) continue;
            End.bReplaced = true;
            End.ReplacedBy = other->Montage;
        }
    }
    StopListening(play.Player.Get());
    auto* effect = play.Effect.Get();
    const auto* state = play.State.Get();
    if (!IsValid(effect)) return;
    if (state && (state->OnEffectEnding(effect, End) || !IsValid(effect))) return;
    if (!state || state->bRemoveAtOnceAtTheEnd) effect->Stop();
    else effect->Finish();
}

void ULiberaClipSubsystem::StopListening(UAnimInstance* Player)
{
    if (!Player || Plays.ContainsByPredicate([&](const FPlay& play) { return play.Player == Player; })) return;
    Player->OnMontageBlendingOut.RemoveDynamic(this, &ULiberaClipSubsystem::MontageBlendsOut);
}

void ULiberaClipSubsystem::StopPlaying(const USkeletalMeshComponent& Mesh, TFunctionRef<bool(const ULiberaEffectComponent*)> IsShown)
{
    for (auto index = Plays.Num() - 1; index >= 0; --index)
    {
        if (Plays[index].Mesh != &Mesh) continue;
        const auto play = Plays[index];
        Plays.RemoveAt(index);
        StopListening(play.Player.Get());
    }
    for (const auto& effect : TArray<TWeakObjectPtr<ULiberaEffectComponent>>(Spawned))
        if (effect.IsValid() && !IsShown(effect.Get())) effect->Stop();
}

bool ULiberaClipSubsystem::IsMovedByHand(const USkeletalMeshComponent* Mesh)
{
    auto* editor = ILiberaEditorServices::Get();
    return editor && editor->IsMovedByHand(Mesh);
}

bool ULiberaClipSubsystem::IsTickable() const
{
    return Preview || Spawned.Num() > 0 || Plays.Num() > 0;
}

void ULiberaClipSubsystem::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    if (Preview) Preview->Show();
    // Ends that the engine did not send, or that waited for a Begin that did not come.
    for (auto index = Plays.Num() - 1; index >= 0; index = FMath::Min(index, Plays.Num()) - 1)
    {
        using namespace LiberaClipSubsystem_detail;
        auto& play = Plays[index];
        FLiberaClipMoment now;
        now.Mesh = play.Mesh.Get();
        now.MontageInstance = play.MontageInstance;
        now.Time = play.Last;
        if (ownerGoes(now.Mesh))
        {
            FLiberaClipEnd end;
            end.Reason = ELiberaClipEndReason::OwnerGone;
            end.Progress = ProgressAt(play, play.Last, false);
            Finish(index, end);
        }
        else if (play.MontageInstance == INDEX_NONE)
        {
            if (play.bHeld) Finish(index, play.HeldEnd);
        }
        else if (const auto* instance = instanceOf(now.Mesh, play.MontageInstance);
            play.bHeld ? !instance || !instance->IsActive() || (!Stands(play) && (!instance->IsPlaying() ||
                             instance->GetPosition() < play.From - kLbTimeTolerance || instance->GetPosition() > play.To + kLbTimeTolerance))
                       : play.bBranchingPoint && (!instance || (!instance->IsPlaying() && !Stands(play))))
        {
            Finish(index, Describe(play, now)); // stopped, or moved while it stood
        }
    }
    for (auto index = Spawned.Num() - 1; index >= 0; --index)
    {
        auto* effect = Spawned[index].Get();
        if (effect && !effect->IsOver()) continue;
        Spawned.RemoveAtSwap(index);
        if (effect) LiberaClipSubsystem_detail::release(effect);
    }
}
