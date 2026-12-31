#include "LiberaClipSubsystem.h"

// #370 (docs/design/clips.md §3, "Preview in the animation editor"): while the time of an animation is moved by hand, its effects
// show the picture of that time. Forwards they go on by the difference, backwards they start again. On the way the mesh takes the
// pose of each step, so that a sword's trail has the path of the sword.
#if WITH_EDITOR
#include "Animation/AnimComposite.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/LiberaEffectNotifies.h"
#include "Animation/LiberaClipStep.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"

namespace LiberaClipPreview_detail
{
// Seconds: times of notifies are rounded.
constexpr double kLbShownTolerance = 1e-4;

// The effects step with the poses, so the mesh is put to each time without telling its notifies.
static void pose(USkeletalMeshComponent& mesh, UAnimSingleNodeInstance& player, double at)
{
    player.SetPosition(static_cast<float>(at), false);
    mesh.TickAnimation(0, false); // a montage takes its position over only here
    mesh.RefreshBoneTransforms();
}

static const FAnimTrack* onlyTrack(const UAnimSequenceBase& animation)
{
    const auto* composite = Cast<UAnimComposite>(&animation);
    return composite ? &composite->AnimationTrack : nullptr;
}
}

void ULiberaClipSubsystem::Collect(const UAnimSequenceBase& Animation, float Now, TArray<FShown>& Out)
{
    using namespace LiberaClipPreview_detail;
    const auto add = [&](const UAnimSequenceBase& source, TFunctionRef<float(float)> timeOf, float first, float last)
    {
        for (const auto& event : source.Notifies)
        {
            const auto* moment = Cast<ULiberaEffectNotify>(event.Notify);
            const auto* timed = Cast<ULiberaTimedEffectNotifyState>(event.NotifyStateClass);
            const auto from = event.GetTriggerTime(), to = timed ? event.GetEndTriggerTime() : from;
            if ((!moment && !timed) || from < first || from > last) continue;
            FShown item;
            item.Notify = moment ? static_cast<UObject*>(event.Notify) : static_cast<UObject*>(event.NotifyStateClass);
            item.Package = moment ? moment->Package : timed->Package;
            item.Place = moment ? moment->Place : timed->Place;
            item.From = timeOf(from);
            item.To = timeOf(FMath::Min(to, last));
            item.bTimed = timed != nullptr;
            if (item.Package.IsValid() && item.From <= Now + kLbShownTolerance) Out.Add(item);
        }
    };
    add(Animation, [](float time) { return time; }, 0, Animation.GetPlayLength());
    // The notifies of the sequences inside a montage or a composite.
    const auto addTrack = [&](const FAnimTrack& track)
    {
        for (const auto& segment : track.AnimSegments)
        {
            const auto* sequence = Cast<UAnimSequence>(segment.GetAnimReference());
            const auto rate = segment.GetValidPlayRate();
            if (!sequence || rate <= 0) continue; // backwards it is not shown
            for (auto round = 0; round < segment.LoopingCount; ++round)
            {
                const auto start = segment.StartPos + round * (segment.AnimEndTime - segment.AnimStartTime) / rate;
                add(*sequence, [&](float time) { return start + (time - segment.AnimStartTime) / rate; }, segment.AnimStartTime, segment.AnimEndTime);
            }
        }
    };
    if (const auto* montage = Cast<UAnimMontage>(&Animation))
        for (const auto& slot : montage->SlotAnimTracks) addTrack(slot.AnimTrack);
    if (const auto* track = onlyTrack(Animation)) addTrack(*track);
}

void ULiberaClipSubsystem::ShowStanding()
{
    const auto* world = GetWorld();
    if (!world || world->WorldType != EWorldType::EditorPreview) return;
    for (auto index = Shown.Num() - 1; index >= 0; index = FMath::Min(index, Shown.Num()) - 1)
    {
        const auto item = Shown[index];
        const auto* mesh = item.Mesh.Get();
        if (IsMovedByHand(mesh) && mesh->GetSingleNodeInstance()->GetCurrentAsset() == item.Animation.Get()) continue;
        Shown.RemoveAt(index);
        LeaveShown(item);
    }
    TArray<USkeletalMeshComponent*> standing;
    for (TActorIterator<AActor> actor(world); actor; ++actor)
        actor->ForEachComponent<USkeletalMeshComponent>(false, [&](USkeletalMeshComponent* mesh) { if (IsMovedByHand(mesh)) standing.Add(mesh); });
    for (auto* mesh : standing)
        if (auto* player = IsMovedByHand(mesh) ? mesh->GetSingleNodeInstance() : nullptr)
            Show(*mesh, *player, *CastChecked<UAnimSequenceBase>(player->GetCurrentAsset()));
}

void ULiberaClipSubsystem::Show(USkeletalMeshComponent& Mesh, UAnimSingleNodeInstance& Player, UAnimSequenceBase& Animation)
{
    using namespace LiberaClipPreview_detail;
    const auto now = static_cast<double>(Player.GetCurrentTime());
    // What played until the user took the time over is made again.
    for (auto index = Plays.Num() - 1; index >= 0; --index)
    {
        if (Plays[index].Mesh != &Mesh) continue;
        const auto play = Plays[index];
        Plays.RemoveAt(index);
        StopListening(play.Player.Get());
    }
    for (const auto& effect : TArray<TWeakObjectPtr<ULiberaEffectComponent>>(Spawned))
        if (effect.IsValid() && !Shown.ContainsByPredicate([&](const FShown& item) { return item.Effect == effect; })) effect->Stop();

    TArray<FShown> wanted;
    Collect(Animation, static_cast<float>(now), wanted);
    const auto same = [](const FShown& left, const FShown& right)
    {
        return left.Notify == right.Notify && left.Package == right.Package && left.From == right.From && left.To == right.To &&
            FLiberaClipPlace::StaticStruct()->CompareScriptStruct(&left.Place, &right.Place, PPF_None);
    };
    // The time went back, or somebody has moved or changed the notify: that effect goes, and a new one starts.
    for (auto index = Shown.Num() - 1; index >= 0; --index)
    {
        const auto item = Shown[index];
        if (item.Mesh != &Mesh || (item.At <= now + kLbShownTolerance && wanted.ContainsByPredicate([&](const FShown& other) { return same(item, other); }))) continue;
        Shown.RemoveAt(index);
        if (auto* effect = item.Effect.Get()) effect->Stop();
    }
    auto start = now;
    auto behind = false;
    for (auto& item : wanted)
    {
        if (Shown.ContainsByPredicate([&](const FShown& other) { return other.Mesh == &Mesh && same(item, other); })) continue;
        item.Mesh = &Mesh;
        item.Animation = &Animation;
        item.At = item.From;
        Shown.Add(item);
    }
    for (auto& item : Shown)
    {
        if (item.Mesh != &Mesh) continue;
        auto* effect = item.Effect.Get();
        if (effect && effect->GetState() == ELiberaEffectState::Loading)
        {
            effect->TickComponent(0, LEVELTICK_All, nullptr); // it looks for its library; the time is made up for afterwards
            continue;
        }
        if (item.bBegun && !effect) item.At = now; // it is over
        if (item.bBegun && item.At >= now - kLbShownTolerance) continue;
        start = FMath::Min(start, item.At);
        behind = true;
    }
    if (!behind) return;
    for (auto at = start;;)
    {
        pose(Mesh, Player, at);
        auto next = FMath::Min(now, at + LiberaClipStep::kLbLongest);
        for (auto index = 0; index < Shown.Num(); ++index) // by index: the project's functions run here
        {
            if (Shown[index].Mesh != &Mesh) continue;
            if (Shown[index].At <= at + kLbShownTolerance) StepShown(Shown[index], at);
            if (!Shown.IsValidIndex(index)) break;
            for (const double edge : {static_cast<double>(Shown[index].From), static_cast<double>(Shown[index].To)})
                if (edge > at + kLbShownTolerance) next = FMath::Min(next, edge);
        }
        if (at >= now) break;
        at = next;
    }
}

void ULiberaClipSubsystem::StepShown(FShown& Item, double At)
{
    using namespace LiberaClipPreview_detail;
    if (!Item.bBegun) StartShown(Item);
    auto* effect = Item.Effect.Get();
    if (effect && At - Item.At > kLbShownTolerance && LiberaClipStep::Step(*effect, At - Item.At) <= 0 && !effect->IsOver()) return; // it waits
    Item.At = At;
    if (!Item.bTimed || Item.bEnded || At < Item.To - kLbShownTolerance) return;
    Item.bEnded = true;
    const auto* state = Cast<ULiberaTimedEffectNotifyState>(Item.Notify.Get());
    effect = Item.Effect.Get();
    if (!effect || !state) return;
    FLiberaClipEnd end;
    end.Reason = ELiberaClipEndReason::ReachedEnd;
    end.Progress = 1;
    end.Animation = Item.Animation.Get();
    end.Montage = Cast<UAnimMontage>(end.Animation);
    if (state->OnEffectEnding(effect, end) || !IsValid(effect)) return;
    if (state->bRemoveAtOnceAtTheEnd) effect->Stop();
    else effect->Finish();
}

void ULiberaClipSubsystem::StartShown(FShown& Item)
{
    Item.bBegun = true;
    auto* effect = Spawn(Item.Mesh.Get(), Item.Animation.Get(), Item.Package.Get(), Item.Place);
    Item.Effect = effect;
    if (!effect) return;
    // The preview world goes on while the time stands. This effect goes only with the time.
    if (effect->PrimaryComponentTick.IsTickFunctionRegistered()) effect->PrimaryComponentTick.UnRegisterTickFunction();
    FLiberaClipBegin begin;
    begin.Mesh = Item.Mesh.Get();
    begin.Animation = Item.Animation.Get();
    begin.Montage = Cast<UAnimMontage>(begin.Animation);
    begin.Duration = Item.To - Item.From;
    if (const auto* state = Cast<ULiberaTimedEffectNotifyState>(Item.Notify.Get())) state->OnEffectSpawned(effect, begin);
    else if (const auto* notify = Cast<ULiberaEffectNotify>(Item.Notify.Get())) notify->OnEffectSpawned(effect, begin);
}

// The animation plays, or the editor shows another one. What the notify has no more to say about plays on by itself.
void ULiberaClipSubsystem::LeaveShown(const FShown& Item)
{
    auto* effect = Item.Effect.Get();
    if (!effect) return;
    auto* mesh = Item.Mesh.Get();
    auto* player = mesh ? mesh->GetSingleNodeInstance() : nullptr;
    const auto plays = player && player->IsPlaying() && player->GetCurrentAsset() == Item.Animation.Get();
    if (plays && (!Item.bTimed || Item.bEnded)) effect->SetupActorComponentTickFunction(&effect->PrimaryComponentTick);
    else effect->Stop();
}

ULiberaEffectComponent* ULiberaClipSubsystem::TakeShown(const ULiberaTimedEffectNotifyState& State, const USkeletalMeshComponent* Mesh)
{
    const auto index = Shown.IndexOfByPredicate([&](const FShown& item) { return item.Notify == &State && item.Mesh == Mesh && !item.bEnded; });
    if (index == INDEX_NONE) return nullptr;
    auto* effect = Shown[index].Effect.Get();
    Shown.RemoveAt(index);
    if (effect) effect->SetupActorComponentTickFunction(&effect->PrimaryComponentTick);
    return effect;
}
#endif
