// #290 (docs/design/game-api.md §10): the end of a play. ULiberaGlobals tells it at the end of the effects' frame, never from
// inside a call or an advance, so a handler may destroy the component, its actor or its world.
#include "LiberaEffectComponent.h"

#include "Engine/World.h"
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
    const auto* world = GetWorld();
    if (!world || !world->IsGameWorld()) return;
    bPlayOpen = true;
}

void ULiberaEffectComponent::ClosePlay(ELiberaFinishReason reason)
{
    if (!bPlayOpen) return;
    bPlayOpen = false;
    if (auto* globals = ULiberaGlobals::Get(this)) globals->QueueEnd(*this, reason);
}

void ULiberaEffectComponent::ClosePlayIfOver()
{
    if (!bPlayOpen || !Package || !PackagePlayback || !PackagePlayback->IsOver()) return;
    const auto state = PackagePlayback->GetState();
    ClosePlay(state == ELiberaEffectState::Failed ? ELiberaFinishReason::Failed
        : state == ELiberaEffectState::Finished && !PackagePlayback->WasForced() ? ELiberaFinishReason::Ended : ELiberaFinishReason::Stopped);
}

void ULiberaEffectComponent::TellEnd(ELiberaFinishReason reason)
{
    // A handler may destroy this component and collect the garbage: nothing of it is read from here on.
    const auto handlers = OnFinished;
    handlers.Broadcast(reason);
}

void ULiberaGlobals::QueueEnd(ULiberaEffectComponent& effect, ELiberaFinishReason reason)
{
    if (!bEnded) Ends.Add({&effect, reason});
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
        if (auto* effect = end.Effect.Get()) effect->TellEnd(end.Reason);
    }
}
