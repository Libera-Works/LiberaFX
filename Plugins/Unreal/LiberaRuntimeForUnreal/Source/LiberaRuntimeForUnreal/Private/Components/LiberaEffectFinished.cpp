// #290 (docs/design/game-api.md §10): the end of a play. The stage tells it in the frame of the effects (#574), never from inside a
// call or an advance, so a handler may destroy the component, its actor or its world.
#include "LiberaEffectComponent.h"

#include "Engine/World.h"
#include "LiberaEffectActor.h"
#include "LiberaSpawnableComponent.h"

auto ULiberaEffectComponent::Start() -> ELiberaRuntimeResult
{
    if (bHiddenByEnd) SetHiddenInGame(false, true);
    bHiddenByEnd = false;
    const auto* world = GetWorld();
    bPlayOpen = world && world->IsGameWorld();
    return StartChosen();
}

void ULiberaEffectComponent::HearFinished(ELiberaFinishReason reason, uint32 play, bool playsAgain)
{
    if (!playsAgain) bPlayOpen = false;
    const auto* world = GetWorld();
    if (!world || !world->IsGameWorld()) return;
    // A handler may destroy this component and collect the garbage: from here nothing of it is read before the weak pointer.
    const auto self = TWeakObjectPtr<ULiberaEffectComponent>(this);
    const auto handlers = OnFinished;
    handlers.Broadcast(reason);
    if (!self.IsValid() || !IsRegistered() || !PackagePlayback || PackagePlayback->GetPlayNumber() != play) return; // destroyed, or it plays again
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
