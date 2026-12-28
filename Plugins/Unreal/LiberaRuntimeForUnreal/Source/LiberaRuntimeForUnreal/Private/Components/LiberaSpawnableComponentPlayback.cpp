// #290 (docs/design/game-api.md §2.2, §2.3): the state of an effect and the calls that change it: play, restart, pause,
// stop, and waiting for a soft Point Set library to be bound or loaded. CreateHost is in LiberaSpawnableComponent.cpp.
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaStage.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableComponentPrivate.h"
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

auto ULiberaSpawnableComponent::GetState() const -> ELiberaEffectState
{
    if (!Player) return ELiberaEffectState::Idle;
    if (DebugJobPending()) return ELiberaEffectState::Playing; // the debugger's job owns the host while it runs
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return ToState(Player->state());
}

bool ULiberaSpawnableComponent::IsOver() const
{
    if (!Player) return true;
    if (DebugJobPending() || LiberaSharedEffects::IsAdvancing(GetWorld())) return false; // what advances plays
    const auto state = Player->state();
    return state == liberafx::PlayState::Idle || state == liberafx::PlayState::Finished || state == liberafx::PlayState::Failed;
}

auto ULiberaSpawnableComponent::Play() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!IsRegistered() || !EnsurePlayer()) return Report(ELiberaRuntimeResult::NotReady);
    if (!IsOver()) return SetPaused(false);
    auto needsHost = false;
    if (const auto result = Player->play(needsHost); result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
    ChooseSeed();
    return StartHost();
}

auto ULiberaSpawnableComponent::Restart() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!IsRegistered() || !EnsurePlayer()) return Report(ELiberaRuntimeResult::NotReady);
    const auto stopped = Stop();
    return stopped == ELiberaRuntimeResult::Ok ? Play() : stopped;
}

auto ULiberaSpawnableComponent::PlayWithoutPackage() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!IsRegistered() || !EnsurePlayer()) return LastResult = ELiberaRuntimeResult::NotReady;
    if (const auto stopped = Stop(); stopped != ELiberaRuntimeResult::Ok) return stopped;
    LastError.Reset();
    ReportedError.Reset();
    auto needsHost = false;
    return LastResult = ToLiberaResult(Player->play(needsHost));
}

// #416 (docs/design/game-seed.md §4): the order of the Play calls decides who gets which seed, not how long each one loads.
void ULiberaSpawnableComponent::ChooseSeed()
{
    PlaySeed.Reset();
    PlayTrulyRandom.Reset();
    if (bOverrideSeed)
    {
        PlaySeed = static_cast<uint32>(FMath::Clamp<int64>(Seed, 0, 0xffffffffll));
        return;
    }
    if (!Package) return;
    const auto played = LiberaPlayedPackage(*Package);
    auto setting = liberafx::PackageSeedSource{};
    if (!liberafx::readPackageSeedSource(played.Bytes.GetData(), played.Bytes.Num(), setting)) return; // CreateHost says why
    if (setting.takesShared)
    {
        const auto shared = ULiberaRandom::NextShared(this);
        if (setting.source == liberafx::SeedSource::Shared) PlaySeed = shared;
    }
    if (setting.takesTrulyRandom) PlayTrulyRandom = ULiberaRandom::NextTrulyRandom(this);
    if (setting.source == liberafx::SeedSource::TrulyRandom) PlaySeed = PlayTrulyRandom;
}

auto ULiberaSpawnableComponent::SetPaused(bool bPause) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!Player) return LastResult = ELiberaRuntimeResult::Ok;
#if PLATFORM_WINDOWS
    // #440, #290: the global Signals of the pause pass by unheard. While the worker has the host, TickDebugger sees to it after the job.
    if (DebugJobPending())
    {
        DebugState->skipSignals |= bPaused && !bPause;
        bPaused = bPause;
        bIsPlaying = !bPause;
        return LastResult = ELiberaRuntimeResult::Ok;
    }
#endif
    const auto result = Player->setPaused(bPause);
    Follow();
    return LastResult = ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::StartHost() -> ELiberaRuntimeResult
{
    bLoading = false;
    LastError.Reset();
    ReportedError.Reset();
    const auto result = CreateHost();
    if (bLoading) Follow(); // it ticks, to see what the game binds
    return result;
}

ELiberaRuntimeResult ULiberaSpawnableComponent::BindSoftLibraries(TConstArrayView<uint8> bytes, const liberafx::SpawnablePackage& package,
    TArray<uint8>& bound)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto paths = TArray<FSoftObjectPath>{};
    auto error = FString{};
    const auto result = LiberaBindSoftLibraries(*Package, bytes, package, bound, paths, error);
    if (result == ELiberaRuntimeResult::Ok) return result;
    if (paths.IsEmpty())
    {
        // Not bound (NotReady: the game may still do it) or not fitting (InvalidArgument: it never will). The message names
        // the library, its id and the output.
        if (LastError != error) UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), *error);
        LastError = error;
        bLoading = result == ELiberaRuntimeResult::NotReady;
        AwaitedLibraries = Package->SoftLibraries;
        AwaitedPackage = Package.Get();
        return result;
    }
    const auto cannotLoad = [this](int32 slot)
    {
        bLoading = false;
        LastError = FString::Printf(TEXT("%s: the soft Point Set library %s cannot be loaded. Check Soft Libraries[%d] and that the build has it, then play again."),
            *Package->GetName(), *Package->SoftLibraries[slot].ToString(), slot);
    };
    bLoading = true;
    AwaitedLibraries = Package->SoftLibraries;
    AwaitedPackage = Package.Get();
    LastError = TEXT("Loading the effect's soft Point Set libraries; it plays once they are loaded.");
    SoftLibraryLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(paths, FStreamableDelegate::CreateWeakLambda(this, [this, cannotLoad]()
    {
        if (!Package || !bLoading) return;
        const auto missing = Package->SoftLibraries.IndexOfByPredicate([](const auto& library) { return !library.IsNull() && !library.Get(); });
        if (missing != INDEX_NONE && Package->SoftLibraries == AwaitedLibraries) // else the game bound another one meanwhile
        {
            cannotLoad(missing);
            SoftLibraryLoad.Reset();
            Fail(ELiberaRuntimeResult::InvalidArgument);
            return;
        }
        for (const auto& library : Package->SoftLibraries)
        {
            if (auto* loaded = library.Get()) LoadedLibraries.AddUnique(loaded);
        }
        FinishLoading();
    }));
    if (!SoftLibraryLoad) // the streamable manager took none of the paths
    {
        cannotLoad(Package->SoftLibraries.IndexOfByPredicate([](const auto& library) { return !library.IsNull() && !library.Get(); }));
        return ELiberaRuntimeResult::InvalidArgument;
    }
    return ELiberaRuntimeResult::NotReady;
}

void ULiberaSpawnableComponent::FinishLoading()
{
    SoftLibraryLoad.Reset();
    if (Package != AwaitedPackage.Get()) ChooseSeed(); // the seed it waited with is the other effect's
    (void)StartHost(); // a pause since then holds: the player has it
}

auto ULiberaSpawnableComponent::Stop(FLiberaAnyName SignalName) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!Player) return LastResult = ELiberaRuntimeResult::Ok;
    BeginAgain = EBeginAgain::No;
    if (!SignalName.IsEmpty() && !bLoading && Player->state() != liberafx::PlayState::Idle) // while Loading it is a plain Stop
    {
        if (DebugState && Player->host()) return ELiberaRuntimeResult::Busy; // as every Signal that has a value
        KeepReport(NativeHost(), ELiberaRuntimeResult::Ok);
        const auto result = Player->stop(liberafx::NameId::of(SignalName.Id));
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
        if (Player->host()) return Settle(static_cast<uint8>(result)); // it got the Signal and ends itself
        Follow();
        return LastResult = ELiberaRuntimeResult::Ok;
    }
    bLoading = false;
    if (SoftLibraryLoad) SoftLibraryLoad->CancelHandle(); // its completion, also one already due, does not run
    SoftLibraryLoad.Reset();
    KeepReport(NativeHost(), ELiberaRuntimeResult::Ok);
    ReleaseDebugger();
    const auto result = Player->stop(); // drops the Output Signals that wait
    Follow();
    return LastResult = ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::GetPropertyValues(FLiberaAnyName name, TArray<double>& values) const -> ELiberaRuntimeResult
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

auto ULiberaSpawnableComponent::ClearProperty(FLiberaAnyName name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost()) return Report(ELiberaRuntimeResult::NotReady);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost()->clearGameProperty(liberafx::NameId::of(name.Id))));
}
