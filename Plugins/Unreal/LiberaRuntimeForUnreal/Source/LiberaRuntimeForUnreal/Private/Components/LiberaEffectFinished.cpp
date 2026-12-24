// #290 (docs/design/game-api.md §10): the end of a play. ULiberaGlobals tells it at the end of the effects' frame, never from
// inside a call or an advance, so a handler may destroy the component, its actor or its world.
#include "LiberaEffectComponent.h"

#include "Engine/World.h"
#include "LiberaEffectActor.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaSpawnableComponent.h"

auto ULiberaEffectComponent::Start() -> ELiberaRuntimeResult
{
    OpenPlay();
    const auto result = StartChosen();
    if (bStartFailed) ClosePlay(ELiberaFinishReason::Failed);
    return result;
}

void ULiberaEffectComponent::OpenPlay()
{
    ClosePlay(ELiberaFinishReason::Stopped); // Restart, or another effect
    if (bHiddenByEnd) SetHiddenInGame(false, true);
    bHiddenByEnd = false;
    const auto* world = GetWorld();
    if (!world || !world->IsGameWorld()) return;
    bPlayOpen = true;
    ++PlayNumber;
}

void ULiberaEffectComponent::ClosePlay(ELiberaFinishReason reason)
{
    if (!bPlayOpen) return;
    bPlayOpen = false;
    if (auto* globals = ULiberaGlobals::Get(this)) globals->QueueEnd(*this, PlayNumber, reason);
}

void ULiberaEffectComponent::ClosePlayIfOver()
{
    if (!bPlayOpen || !Package || !PackagePlayback || !PackagePlayback->IsOver()) return;
    const auto state = PackagePlayback->GetState();
    ClosePlay(state == ELiberaEffectState::Failed ? ELiberaFinishReason::Failed
        : state == ELiberaEffectState::Finished && !PackagePlayback->WasForced() ? ELiberaFinishReason::Ended : ELiberaFinishReason::Stopped);
}

void ULiberaEffectComponent::TellEnd(uint32 play, ELiberaFinishReason reason)
{
    // A handler may destroy this component and collect the garbage: from here nothing of it is read before the weak pointer.
    const auto self = TWeakObjectPtr<ULiberaEffectComponent>(this);
    const auto handlers = OnFinished;
    handlers.Broadcast(reason);
    if (!self.IsValid() || !IsRegistered() || play != PlayNumber) return; // destroyed, or it plays again
    if (WhenFinished == ELiberaWhenFinished::Hide)
    {
        SetHiddenInGame(true, true);
        bHiddenByEnd = true;
    }
    else if (WhenFinished == ELiberaWhenFinished::Destroy)
    {
        if (auto* placed = Cast<ALiberaEffectActor>(GetOwner())) placed->Destroy();
        else DestroyComponent();
    }
}

void ULiberaGlobals::QueueEnd(ULiberaEffectComponent& effect, uint32 play, ELiberaFinishReason reason)
{
    if (!bEnded) Ends.Add({&effect, play, reason});
}

// What a handler ends comes in the next frame: an effect that fails at once and is played again by its handler does not hold
// the frame.
void ULiberaGlobals::DeliverEnds()
{
    if (bTellingEnds || bTelling || Delivering || Ends.IsEmpty()) return;
    TGuardValue<bool> telling(bTellingEnds, true);
    const auto ends = MoveTemp(Ends);
    Ends.Reset();
    for (const auto& end : ends)
    {
        if (bEnded) return;
        if (auto* effect = end.Effect.Get()) effect->TellEnd(end.Play, end.Reason);
    }
}
