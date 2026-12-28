// #352 (docs/design/sound.md §2): the effect that belongs to the id of a State Signal, and what only the engine knows of it.
#include "LiberaGlobalGameIo.h"

#include "Components/LiberaGameThread.h"
#include "Components/LiberaSpawnableComponentPrivate.h"
#include "Engine/GameInstance.h"
#include "LiberaEffectComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaStage.h"

ULiberaEffectComponent* ULiberaGlobals::FindEffect(int64 EffectId) const
{
    LIBERA_GAME_THREAD_OR(nullptr);
    if (!Playback) return nullptr;
    LiberaSharedEffects::JoinAdvance(GetGameInstance()->GetWorld()); // an effect may end in it
    const auto* player = Playback->Native()->find(static_cast<uint64>(EffectId));
    const auto* component = player ? FLiberaStage::Component(player->user()) : nullptr;
    return component ? component->PublicEffect() : nullptr;
}

// Is the actor or its root hidden?
void ULiberaSpawnableComponent::PublishOwnerState() const
{
    if (!Player || !Player->host() || DebugJobPending()) return;
    const auto* actor = GetOwner();
    const auto* root = actor ? actor->GetRootComponent() : nullptr;
    Player->host()->setOwnerHidden(actor && (actor->IsHidden() || (root && !root->IsVisible())));
}

int64 ULiberaSpawnableComponent::GetEffectId() const { return Player && Player->valueHost() ? static_cast<int64>(Player->effectId()) : 0; }
