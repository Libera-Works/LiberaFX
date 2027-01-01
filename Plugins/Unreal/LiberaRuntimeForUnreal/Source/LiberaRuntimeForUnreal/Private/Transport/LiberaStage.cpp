#include "Transport/LiberaStage.h"

#include "Components/LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaNativeState.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

static_assert(sizeof(TWeakObjectPtr<ULiberaEffectComponent>) == sizeof(uint64), "a component is the user of its player");

uint64 FLiberaStage::User(const ULiberaEffectComponent& component)
{
    const auto weak = TWeakObjectPtr<ULiberaEffectComponent>(const_cast<ULiberaEffectComponent*>(&component));
    auto user = uint64{};
    FMemory::Memcpy(&user, &weak, sizeof(user));
    return user;
}

ULiberaEffectComponent* FLiberaStage::Component(uint64 user)
{
    auto weak = TWeakObjectPtr<ULiberaEffectComponent>{};
    FMemory::Memcpy(&weak, &user, sizeof(user));
    return weak.Get();
}

FLiberaEffectPlay* FLiberaStage::Play(uint64 user)
{
    const auto* component = Component(user);
    return component ? component->FindPlay() : nullptr;
}

TSharedPtr<FLiberaStage> FLiberaStage::Create(ULiberaGlobals* game)
{
    auto made = MakeShared<FLiberaStage>();
    auto options = liberafx::StageOptions{};
    if (game && liberafx::StateSignals::create(made->States) == liberafx::Result::Ok) options.signals = made->States;
    if (liberafx::Stage::create(options, made->Stage) != liberafx::Result::Ok) return nullptr;
    made->Game = game;
    return made;
}

void FLiberaStage::Listen()
{
    if (!States) return;
    const auto* game = Game.Get();
    States->setHeard(game && !bEnded && game->OnStateSignal.IsBound());
}

void FLiberaStage::End()
{
    bEnded = true;
    Listen();
}

void FLiberaStage::Leave(liberafx::Player* player)
{
    auto goes = TUniquePtr<liberafx::Player>(player);
    if (!bTelling) return;
    (void)goes->dropEvents();
    Leaving.Add(MoveTemp(goes));
}

void FLiberaStage::FrameIsTold()
{
    if (!bTelling) Leaving.Reset(); // else a step by hand in a handler: the frame around it goes on
}

void FLiberaStage::ApplyScopes(liberafx::Player* only)
{
    const auto* changes = static_cast<const liberafx::StageScopeChange*>(nullptr);
    auto count = std::size_t{};
    if (Stage->scopes(changes, count, only) != liberafx::Result::Ok || count == 0) return;
    // What a scope registers in the engine may call the game, and the game may end an instance: then this is called again.
    auto list = MoveTemp(Changes);
    list.Reset();
    list.Append(changes, static_cast<int32>(count));
    for (const auto& change : list)
        if (auto* play = Play(change.user)) play->ScopeChanged(change);
    Changes = MoveTemp(list);
}

// Nothing is read after a handler but this stage: it may have destroyed the component, its actor or the world, or ended the game.
void FLiberaStage::Tell()
{
    if (bTelling || bEnded) return; // inside a handler: the loop around it goes on
    const auto keep = AsShared();
    TGuardValue<bool> telling(bTelling, true);
    Listen();
    if (States && States->heard())
        for (auto item = Playing.CreateIterator(); item; ++item)
        {
            if (const auto* component = item->Get()) component->FindPlay()->PublishOwnerState();
            else item.RemoveCurrent();
        }
    auto event = liberafx::StageEvent{};
    while (!bEnded && Stage->nextEvent(event))
    {
        CurrentDelivery = ++LastDelivery;
        if (event.kind == liberafx::StageEventKind::State)
        {
            if (auto* game = Game.Get())
                game->OnStateSignal.Broadcast(static_cast<int64>(event.effect), static_cast<int64>(event.instance),
                    static_cast<ELiberaStateSignalType>(event.state), static_cast<ELiberaGoneReason>(event.gone));
        }
        else if (event.kind == liberafx::StageEventKind::GlobalSignal)
        {
            if (auto* game = Game.Get())
            {
                Basis = game->Basis();
                game->TellSignal(*event.global, event.player ? Component(event.user) : nullptr, CurrentDelivery);
            }
        }
        else if (auto* play = event.player ? Play(event.user) : nullptr)
        {
            if (event.host) Basis = event.host->coordinateBasis();
            play->Hear(event, CurrentDelivery);
        }
        CurrentDelivery = 0;
    }
}

ELiberaRuntimeResult FLiberaStage::GetEventProperty(const FLiberaGameIoEvent& event, const FString& name, TArray<double>& values) const
{
    values.Reset();
    if (event.Delivery == 0 || event.Delivery != CurrentDelivery) return ELiberaRuntimeResult::NotReady;
    double lanes[16]{};
    auto width = std::uint8_t{};
    const auto result = Stage->eventProperty(FTCHARToUTF8(*name).Get(), lanes, width);
    if (result == liberafx::Result::Ok) values.Append(lanes, width);
    return ToLiberaResult(result);
}

ELiberaRuntimeResult FLiberaStage::GetEventPropertyInWorld(const FLiberaGameIoEvent& event, const FString& name,
    ELiberaSpatialValueKind kind, TArray<double>& world) const
{
    auto values = TArray<double>{};
    world.Reset();
    const auto read = GetEventProperty(event, name, values);
    if (read != ELiberaRuntimeResult::Ok) return read;
    const auto native = static_cast<liberafx::SpatialValueKind>(kind);
    const auto width = static_cast<std::size_t>(values.Num());
    if (!liberafx::validSpatialWidth(native, width)) return ELiberaRuntimeResult::InvalidValueType;
    world.SetNumZeroed(values.Num());
    // Axes and units only: what the game sets as a place comes back as that place (docs/design/game-api.md §3.3).
    const auto result = liberafx::convertCoordinates(Basis, native, true, values.GetData(), width, world.GetData());
    if (result != liberafx::Result::Ok) world.Reset();
    return ToLiberaResult(result);
}
