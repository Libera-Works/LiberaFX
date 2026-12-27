// #290 (docs/design/game-api.md §2.2, §2.3): the state of an effect and the calls that change it: play, restart, pause,
// stop, and waiting for a soft Point Set library to be bound or loaded. CreateHost is in LiberaSpawnableComponent.cpp.
#include "Transport/LiberaSharedEffectWorld.h"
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

auto ULiberaSpawnableComponent::GetState() const -> ELiberaEffectState
{
    if (bFailed) return ELiberaEffectState::Failed;
    if (bLoading) return ELiberaEffectState::Loading;
    if (!NativeHost) return ELiberaEffectState::Idle;
    // Over, but its last Signals come with the next frame: Ending until they are delivered, also for their handlers.
    if (bRootFinished && !bForceTerminated && (bGameIoWaiting || EventDrainDepth > 0)) return ELiberaEffectState::Ending;
    if (bRootFinished || bForceTerminated) return ELiberaEffectState::Finished;
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // The debugger's job owns the host while it runs. A handler in the last frame runs before bRootFinished is set.
    return !DebugJobPending() && (NativeHost->rootEnding() || NativeHost->rootFinished()) ? ELiberaEffectState::Ending : ELiberaEffectState::Playing;
}

// The first rows of GetState, which need no host.
bool ULiberaSpawnableComponent::IsOver() const
{
    if (bFailed) return true;
    if (bLoading) return false;
    if (!NativeHost || bForceTerminated) return true;
    return bRootFinished && !bGameIoWaiting && EventDrainDepth == 0;
}

auto ULiberaSpawnableComponent::Play() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!IsRegistered()) return Report(ELiberaRuntimeResult::NotReady);
    if (bStopping) return Report(ELiberaRuntimeResult::Busy);
    const auto state = GetState();
    if (state == ELiberaEffectState::Loading || state == ELiberaEffectState::Playing || state == ELiberaEffectState::Ending) return SetPaused(false);
    return Restart();
}

auto ULiberaSpawnableComponent::Restart() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!IsRegistered()) return Report(ELiberaRuntimeResult::NotReady);
    if (bStopping) return Report(ELiberaRuntimeResult::Busy);
    const auto stopped = Stop();
    if (stopped != ELiberaRuntimeResult::Ok) return stopped;
    ChooseSeed();
    return StartHost();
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
    if (bLoading) bPaused = bPause; // FinishLoading applies it
    if (!NativeHost || bRootFinished || bForceTerminated) return LastResult = ELiberaRuntimeResult::Ok;
    // #290: the global Signals of the pause pass by unheard, also for an effect that advances on its own.
    if (bPaused && !bPause)
    {
#if PLATFORM_WINDOWS
        if (DebugJobPending()) DebugState->skipSignals = true; // #440: the worker has the host; TickDebugger does it after the job
        else
#endif
            NativeHost->skipGlobalSignals();
    }
    bPaused = bPause;
    bIsPlaying = !bPause;
    SetComponentTickEnabled(bIsPlaying || DebugJobPending());
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::StartHost() -> ELiberaRuntimeResult
{
    bLoading = bFailed = false;
    LastError.Reset();
    ReportedError.Reset();
    bStarting = true; // Report sets bFailed; a handler inside CreateHost may stop the effect or play it again
    const auto result = CreateHost();
    bStarting = false;
    if (bLoading) SetComponentTickEnabled(true);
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
            OnSharedFrameCompleted.Broadcast();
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
    const auto paused = bPaused;
    SoftLibraryLoad.Reset();
    bPaused = false;
    if (Package != AwaitedPackage.Get()) ChooseSeed(); // the seed it waited with is the other effect's
    (void)StartHost();
    if (paused) SetPaused(true);
    OnSharedFrameCompleted.Broadcast(); // the effect component mirrors the state and takes the ticking over
}

auto ULiberaSpawnableComponent::Fail(ELiberaRuntimeResult result) -> ELiberaRuntimeResult
{
    EndStates(static_cast<uint8>(liberafx::GoneReason::Failed));
    ReleaseHost(result);
    bFailed = true;
    return Report(result);
}

auto ULiberaSpawnableComponent::Stop(FLiberaAnyName SignalName) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (bStopping) return ELiberaRuntimeResult::Busy;
    bStarting = false;
    BeginAgain = EBeginAgain::No;
    if (!SignalName.IsEmpty() && NativeHost) // while Loading it is a plain Stop
    {
        if (bRootFinished || bForceTerminated) return LastResult = ELiberaRuntimeResult::Ok;
        if (DebugState) return ELiberaRuntimeResult::Busy; // as every Signal that has a value
        const auto generation = HostGeneration;
        auto outcome = liberafx::StopOutcome::Killed;
        const auto result = NativeHost->stopWithSignal(liberafx::NameId::of(SignalName.Id), outcome);
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
        if (outcome != liberafx::StopOutcome::Killed)
        {
            DrainEvents(false);
            if (generation != HostGeneration || !RefreshRendering()) return LastResult;
            return Report(ELiberaRuntimeResult::Ok);
        }
        ReleaseHost(); // it has no such Signal: stopped, its render data and GPU buffers released
    }
    if (SoftLibraryLoad) SoftLibraryLoad->CancelHandle(); // its completion, also one already due, does not run
    SoftLibraryLoad.Reset();
    TGuardValue<bool> stopping(bStopping, true);
    if (NativeHost)
    {
        ReleaseDebugger();
        auto* current = NativeHost.Get();
        const auto generation = HostGeneration;
        auto result = bForceTerminated ? liberafx::Result::Ok : liberafx::Result::QueueRejected;
        for (auto attempt = 0; result == liberafx::Result::QueueRejected && attempt < 16; ++attempt)
        {
            result = current->stop(); // drops the Output Signals that wait
            DrainEvents(false);
            if (HostGeneration != generation) return LastResult;
        }
        if (result != liberafx::Result::Ok) return Report(ToLiberaResult(result));
        ReleaseHost();
    }
    bLoading = bFailed = bForceTerminated = bRootFinished = bPaused = bIsPlaying = false;
    TimeSeconds = 0;
    RealTimeSeconds = 0;
    SetComponentTickEnabled(false);
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableComponent::GetPropertyValues(FLiberaAnyName name, TArray<double>& values) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    values.Reset();
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    double lanes[16]{};
    auto width = std::uint8_t{};
    const auto result = NativeHost->gameProperty(liberafx::NameId::of(name.Id), lanes, width);
    if (result == liberafx::Result::Ok) values.Append(lanes, width);
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::ClearProperty(FLiberaAnyName name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost->clearGameProperty(liberafx::NameId::of(name.Id))));
}
