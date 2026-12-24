// #352 (docs/design/sound.md §2): the State Signal of a running game, and the effect that belongs to an id.
#include "LiberaGlobalGameIo.h"

#include "Components/LiberaGameThread.h"
#include "Components/LiberaSpawnableComponentPrivate.h"
#include "Engine/GameInstance.h"
#include "LiberaEffectComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "liberafx/engine/Host/LbStateSignals.h"

ULiberaEffectComponent* ULiberaGlobals::FindEffect(int64 EffectId) const
{
    LIBERA_GAME_THREAD_OR(nullptr);
    if (!States || !States->find(static_cast<uint64>(EffectId))) return nullptr;
    const auto* player = Players.Find(static_cast<uint64>(EffectId));
    const auto* component = player ? player->Get() : nullptr;
    return component ? component->PublicEffect() : nullptr;
}

void ULiberaGlobals::JoinStates(ULiberaSpawnableComponent& component, liberafx::SpawnableHost& host)
{
    if (bEnded || (!States && liberafx::StateSignals::create(States) != liberafx::Result::Ok)) return;
    States->setHeard(OnStateSignal.IsBound());
    if (host.setStateSignals(States) == liberafx::Result::Ok) Players.Add(host.effectId(), &component);
}

void ULiberaGlobals::LeaveStates(uint64 effect)
{
    if (States) States->setHeard(OnStateSignal.IsBound());
    Players.Remove(effect);
}

void ULiberaGlobals::Tell(const liberafx::StateSignal& native)
{
    TGuardValue<bool> telling(bTelling, true);
    OnStateSignal.Broadcast(static_cast<int64>(native.effect), static_cast<int64>(native.instance), static_cast<ELiberaStateSignalType>(native.type),
        static_cast<ELiberaGoneReason>(native.reason));
}

void ULiberaGlobals::DeliverStates()
{
    if (bStatesTold || bTelling || Delivering || !States) return;
    bStatesTold = true;
    const auto states = States;
    states->setHeard(OnStateSignal.IsBound());
    if (states->heard())
    {
        LiberaSharedEffects::JoinAdvance(GetGameInstance()->GetWorld()); // it reads the hosts
        for (const auto& player : Players)
            if (const auto* component = player.Value.Get()) component->PublishOwnerState();
    }
    (void)states->collect();
    auto signal = liberafx::StateSignal{};
    while (!bEnded && states->nextState(signal)) Tell(signal);
}

void ULiberaGlobals::DeliverGone()
{
    if (bTelling || Delivering) return;
    const auto states = States;
    auto signal = liberafx::StateSignal{};
    while (states && !bEnded && states->nextGone(signal)) Tell(signal);
}

void ULiberaGlobals::Deliver()
{
    DeliverGlobals();
    DeliverGone();
    DeliverEnds(); // #290: last, as a handler may destroy any effect
}

void ULiberaGlobals::EndFrame()
{
    DeliverStates();
    Deliver();
    bStatesTold = false;
}

// ---- The effect's side ----

void ULiberaSpawnableComponent::JoinStates()
{
    States = ULiberaGlobals::Get(this);
    if (auto* states = States.Get()) states->JoinStates(*this, *NativeHost);
}

// The Play is over; for this reason, if it still ran.
void ULiberaSpawnableComponent::EndStates(uint8 reason)
{
    if (!NativeHost) return;
    NativeHost->endPlay(static_cast<liberafx::GoneReason>(reason));
    if (auto* states = States.Get()) states->LeaveStates(NativeHost->effectId());
    States = nullptr;
}

// What only the engine knows: is the actor or its root hidden, and does the game hold this effect?
void ULiberaSpawnableComponent::PublishOwnerState() const
{
    if (!NativeHost) return;
    const auto* actor = GetOwner();
    const auto* root = actor ? actor->GetRootComponent() : nullptr;
    NativeHost->setOwnerHidden(actor && (actor->IsHidden() || (root && !root->IsVisible())));
    NativeHost->setPaused(bPaused);
}

int64 ULiberaSpawnableComponent::GetEffectId() const { return NativeHost ? static_cast<int64>(NativeHost->effectId()) : 0; }
