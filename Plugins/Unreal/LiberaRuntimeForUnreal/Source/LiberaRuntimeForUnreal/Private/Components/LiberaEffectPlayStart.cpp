// #290 (docs/design/game-api.md §2.2, §2.3): the state of an effect and the calls that change it: play, restart, pause,
// stop, and waiting for a soft Point Set library to be bound or loaded. CreateHost is in LiberaEffectPlay.cpp.
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaStage.h"
#include "LiberaEffectPlay.h"
#include "LiberaEffectPlayPrivate.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaRandom.h"
#include "LiberaAssetOverride.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

static ELiberaEffectState ToState(liberafx::PlayState state)
{
    switch (state)
    {
    case liberafx::PlayState::Idle: return ELiberaEffectState::Idle;
    case liberafx::PlayState::Loading: return ELiberaEffectState::Loading;
    case liberafx::PlayState::Playing: return ELiberaEffectState::Playing;
    case liberafx::PlayState::Ending: return ELiberaEffectState::Ending;
    case liberafx::PlayState::Finished: return ELiberaEffectState::Finished;
    case liberafx::PlayState::Failed: return ELiberaEffectState::Failed;
    }
    return ELiberaEffectState::Idle;
}

auto FLiberaEffectPlay::GetState() const -> ELiberaEffectState
{
    if (!Player) return ELiberaEffectState::Idle;
    if (DebugJobPending()) return ELiberaEffectState::Playing; // the debugger's job owns the host while it runs
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return ToState(Player->state());
}

bool FLiberaEffectPlay::IsOver() const
{
    if (!Player) return true;
    if (DebugJobPending() || LiberaSharedEffects::IsAdvancing(GetWorld())) return false; // what advances plays
    const auto state = Player->state();
    return state == liberafx::PlayState::Idle || state == liberafx::PlayState::Finished || state == liberafx::PlayState::Failed;
}

auto FLiberaEffectPlay::Play() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!Effect().IsRegistered() || !EnsurePlayer()) return Report(ELiberaRuntimeResult::NotReady);
    if (ULiberaRandom::IsAsking()) return Report(ELiberaRuntimeResult::Busy); // #416: a generator that plays would ask itself again
    if (!IsOver()) return SetPaused(false);
    auto needsHost = false;
    if (const auto result = Player->play(needsHost); result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    ChooseSeed();
    return StartHost();
}

auto FLiberaEffectPlay::Restart() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!Effect().IsRegistered() || !EnsurePlayer()) return Report(ELiberaRuntimeResult::NotReady);
    if (ULiberaRandom::IsAsking()) return Report(ELiberaRuntimeResult::Busy); // before anything stops
    const auto stopped = Stop();
    return stopped == ELiberaRuntimeResult::Ok ? Play() : stopped;
}

auto FLiberaEffectPlay::PlayWithoutPackage() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!Effect().IsRegistered() || !EnsurePlayer()) return Effect().LastResult = ELiberaRuntimeResult::NotReady;
    if (const auto stopped = Stop(); stopped != ELiberaRuntimeResult::Ok) return stopped;
    Effect().LastError.Reset();
    ReportedError.Reset();
    auto needsHost = false;
    return Effect().LastResult = ToLiberaResult(Player->play(needsHost));
}

void FLiberaEffectPlay::LetGoOfAssets()
{
    Package = nullptr;
    AssetBindings.Reset();
}

// #416 (docs/design/game-seed.md §4): the order of the Play calls decides who gets which seed, not how long each one loads.
void FLiberaEffectPlay::ChooseSeed()
{
    PlaySeed.Reset();
    PlayTrulyRandom.Reset();
    PlayShared.Reset();
    if (Effect().bOverrideSeed)
    {
        PlaySeed = static_cast<uint32>(FMath::Clamp<int64>(Effect().Seed, 0, 0xffffffffll));
        return;
    }
    if (!Package) return;
    const auto played = LiberaPlayedPackage(*Package);
    auto setting = liberafx::PackageSeedSource{};
    if (!liberafx::readPackageSeedSource(played.Bytes.GetData(), played.Bytes.Num(), setting)) return; // CreateHost says why
    if (setting.takesShared)
    {
        PlayShared = ULiberaRandom::NextShared(&Effect());
        if (setting.source == liberafx::SeedSource::Shared) PlaySeed = PlayShared;
    }
    if (setting.takesTrulyRandom) PlayTrulyRandom = ULiberaRandom::NextTrulyRandom(&Effect());
    if (setting.source == liberafx::SeedSource::TrulyRandom) PlaySeed = PlayTrulyRandom;
}

auto FLiberaEffectPlay::SetPaused(bool bPause) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!Player) return Effect().LastResult = ELiberaRuntimeResult::Ok;
    // #440, #290: the global Signals of the pause pass by unheard. While the worker has the host, TickDebugger sees to it after the job.
    if (DebugJobPending())
    {
        DebugState->bSkipSignals |= bPaused && !bPause;
        bPaused = bPause;
        bIsPlaying = !bPause;
        return Effect().LastResult = ELiberaRuntimeResult::Ok;
    }
    const auto result = Player->setPaused(bPause);
    Follow();
    return Effect().LastResult = ToLiberaResult(result);
}

auto FLiberaEffectPlay::StartHost() -> ELiberaRuntimeResult
{
    bLoading = false;
    Effect().LastError.Reset();
    ReportedError.Reset();
    const auto result = CreateHost();
    if (bLoading) Follow(); // it ticks, to see what the game binds
    return result;
}

ELiberaRuntimeResult FLiberaEffectPlay::BindSoftLibraries(const std::shared_ptr<const liberafx::host::EffectPlan>& own,
    std::shared_ptr<const liberafx::host::EffectPlan>& bound)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto paths = TArray<FSoftObjectPath>{};
    auto error = FString{};
    const auto result = LiberaBindSoftLibraries(*Package, own, bound, paths, error, bWithoutMissingLibraries);
    if (result == ELiberaRuntimeResult::Ok)
    {
        // #581: it plays without a library that cannot be loaded. One warning for an effect, not for each Play.
        static auto told = TSet<FString>{};
        if (!error.IsEmpty() && !told.Contains(error))
        {
            told.Add(error);
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), *error);
        }
        return result;
    }
    if (paths.IsEmpty())
    {
        // Not bound (NotReady: the game may still do it) or not fitting (InvalidArgument: it never will). The message names
        // the library, its id and the output.
        if (Effect().LastError != error) UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), *error);
        Effect().LastError = error;
        bLoading = result == ELiberaRuntimeResult::NotReady;
        AwaitedLibraries = Package->SoftLibraries;
        return result;
    }
    bLoading = true;
    AwaitedLibraries = Package->SoftLibraries;
    Effect().LastError = TEXT("Loading the effect's soft Point Set libraries; it plays once they are loaded.");
    SoftLibraryLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(paths, FStreamableDelegate::CreateWeakLambda(&Effect(), [this]()
    {
        if (!Package || !bLoading) return;
        bWithoutMissingLibraries = Package->SoftLibraries == AwaitedLibraries; // else the game bound another one meanwhile
        for (const auto& library : Package->SoftLibraries)
        {
            if (auto* loaded = library.Get()) LoadedLibraries.AddUnique(loaded);
        }
        FinishLoading();
    }));
    if (!SoftLibraryLoad) // the streamable manager took none of the paths
    {
        bLoading = false;
        bWithoutMissingLibraries = true;
        const auto without = BindSoftLibraries(own, bound);
        bWithoutMissingLibraries = false;
        return without;
    }
    return ELiberaRuntimeResult::NotReady;
}

void FLiberaEffectPlay::FinishLoading()
{
    SoftLibraryLoad.Reset();
    (void)StartHost(); // a pause since then holds: the player has it
    bWithoutMissingLibraries = false;
}

auto FLiberaEffectPlay::Stop(FLiberaAnyName SignalName) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!Player) return Effect().LastResult = ELiberaRuntimeResult::Ok;
    BeginAgain = EBeginAgain::No;
    if (!SignalName.IsEmpty() && !bLoading && Player->state() != liberafx::PlayState::Idle) // while Loading it is a plain Stop
    {
        if (DebugState && Player->host()) return ELiberaRuntimeResult::Busy; // as every Signal that has a value
        KeepReport(NativeHost(), ELiberaRuntimeResult::Ok);
        TellLastLosses();
        const auto result = Player->stop(liberafx::NameId::of(SignalName.Id));
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
        if (Player->host()) return Settle(static_cast<uint8>(result)); // it got the Signal and ends itself
        Follow();
        return Effect().LastResult = ELiberaRuntimeResult::Ok;
    }
    bLoading = false;
    if (SoftLibraryLoad) SoftLibraryLoad->CancelHandle(); // its completion, also one already due, does not run
    SoftLibraryLoad.Reset();
    KeepReport(NativeHost(), ELiberaRuntimeResult::Ok);
    TellLastLosses();
    ReleaseDebugger();
    const auto result = Player->stop(); // drops the Output Signals that wait
    Follow();
    return Effect().LastResult = ToLiberaResult(result);
}

auto FLiberaEffectPlay::GetPropertyValues(FLiberaAnyName name, TArray<double>& values) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    values.Reset();
    if (!NativeHost()) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    double lanes[16]{};
    auto width = std::uint8_t{};
    const auto result = NativeHost()->gameProperty(liberafx::NameId::of(name.Id), lanes, width);
    if (result == liberafx::Result::Ok) values.Append(lanes, width);
    return ToLiberaResult(result);
}

auto FLiberaEffectPlay::ClearProperty(FLiberaAnyName name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost()->clearGameProperty(liberafx::NameId::of(name.Id))));
}
