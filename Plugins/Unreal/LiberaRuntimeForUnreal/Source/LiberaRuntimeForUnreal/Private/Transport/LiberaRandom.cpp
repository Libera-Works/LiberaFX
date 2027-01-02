// #416 (docs/design/game-seed.md §4, §7): the seeds of plays. The rule itself is Core's liberafx::math::GameSeed.
#include "LiberaRandom.h"

#include "Components/LiberaGameThread.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "liberafx/engine/Math/LbSeeds.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRandom, Log, All);

namespace LiberaRandomDetail
{
bool IsWord(int64 value) { return value >= 0 && value <= 0xffffffffll; }
bool bAsking = false; // game thread

// The truly random source of this process: it needs no game, so a preview is truly random too.
liberafx::math::GameSeed& TrulyRandom()
{
    static auto source = []
    {
        auto made = liberafx::math::GameSeed{};
        const auto id = FGuid::NewGuid();
        made.trulyRandomStart = id.A ^ id.B ^ id.C ^ id.D;
        UE_LOG(LogLiberaRandom, Log, TEXT("LIBERA FX: Truly Random starts from %u."), made.trulyRandomStart);
        return made;
    }();
    return source;
}
}

ULiberaRandom::ULiberaRandom() : GameSeed(liberafx::math::kLbInitialGameSeed) {}

ULiberaRandom* ULiberaRandom::Get(const UObject* WorldContext)
{
    const auto* world = GEngine && WorldContext ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
    const auto* game = world ? world->GetGameInstance() : nullptr;
    return game ? game->GetSubsystem<ULiberaRandom>() : nullptr;
}

ELiberaRuntimeResult ULiberaRandom::SetGameSeed(int64 Seed)
{
    return SetState({Seed, 0, 0});
}

FLiberaRandomState ULiberaRandom::GetState() const
{
    LIBERA_GAME_THREAD_OR({});
    return {GameSeed, Counter, RepeatedCounter};
}

ELiberaRuntimeResult ULiberaRandom::SetState(FLiberaRandomState State)
{
    using namespace LiberaRandomDetail;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!IsWord(State.GameSeed) || !IsWord(State.Counter) || !IsWord(State.RepeatedCounter)) return ELiberaRuntimeResult::InvalidArgument;
    GameSeed = static_cast<uint32>(State.GameSeed);
    Counter = static_cast<uint32>(State.Counter);
    RepeatedCounter = static_cast<uint32>(State.RepeatedCounter);
    return ELiberaRuntimeResult::Ok;
}

void ULiberaRandom::SetRepeatEverything(bool bRepeat)
{
    LIBERA_GAME_THREAD_OR();
    bRepeatEverything = bRepeat;
}

void ULiberaRandom::SetSource(FLiberaSeedSource NewSource)
{
    LIBERA_GAME_THREAD_OR();
    Source = NewSource;
    bHasSource = true;
    bToldSource = false;
}

void ULiberaRandom::ClearSource()
{
    LIBERA_GAME_THREAD_OR();
    Source.Unbind();
    bHasSource = false;
}

bool ULiberaRandom::IsAsking() { return LiberaRandomDetail::bAsking; }

uint32 ULiberaRandom::NextShared(const UObject* WorldContext)
{
    auto* game = Get(WorldContext);
    if (!game) return 0;
    if (game->bHasSource)
    {
        const auto ask = game->Source; // the call may set another one
        const auto asking = TGuardValue<bool>(LiberaRandomDetail::bAsking, true);
        const auto given = ask.IsBound() ? ask.Execute() : int64{-1};
        if (LiberaRandomDetail::IsWord(given)) return static_cast<uint32>(given);
        if (!game->bToldSource)
            UE_LOG(LogLiberaRandom, Warning, TEXT("LIBERA FX: the generator given to Libera Random Set Source gave no seed (0 to 4294967295). The shared source gives the seeds that it does not."));
        game->bToldSource = true;
    }
    auto source = liberafx::math::GameSeed{game->GameSeed, game->Counter};
    const auto seed = source.next();
    game->Counter = source.counter;
    return seed;
}

uint32 ULiberaRandom::NextTrulyRandom(const UObject* WorldContext)
{
    auto* game = Get(WorldContext);
    if (!game || !game->bRepeatEverything) return LiberaRandomDetail::TrulyRandom().nextTrulyRandom(false);
    auto source = liberafx::math::GameSeed{game->GameSeed, game->Counter, game->RepeatedCounter};
    const auto seed = source.nextTrulyRandom(true);
    game->RepeatedCounter = source.repeatedCounter;
    return seed;
}
