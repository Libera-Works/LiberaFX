// #290 (docs/design/game-api.md §2.2, §2.3): the state of an effect and the calls that change it: play, restart, pause,
// stop, and waiting for a soft Point Set library to be bound or loaded. CreateHost is in LiberaSpawnableComponent.cpp.
#include "Transport/LiberaSharedEffectWorld.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "Engine/StreamableManager.h"

auto ULiberaSpawnableComponent::GetState() const -> ELiberaEffectState
{
    if (bFailed) return ELiberaEffectState::Failed;
    if (bLoading) return ELiberaEffectState::Loading;
    if (!NativeHost) return ELiberaEffectState::Idle;
    if (bRootFinished || bForceTerminated) return ELiberaEffectState::Finished;
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // The debugger's job owns the host while it runs.
    return !DebugJobPending() && NativeHost->rootEnding() ? ELiberaEffectState::Ending : ELiberaEffectState::Playing;
}

auto ULiberaSpawnableComponent::Play() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!IsRegistered()) return Report(ELiberaRuntimeResult::NotReady);
    if (bStopping) return Report(ELiberaRuntimeResult::Busy);
    if (bLoading || (NativeHost && !bRootFinished && !bForceTerminated)) return SetPaused(false);
    return Restart();
}

auto ULiberaSpawnableComponent::Restart() -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!IsRegistered()) return Report(ELiberaRuntimeResult::NotReady);
    if (bStopping) return Report(ELiberaRuntimeResult::Busy);
    const auto stopped = Stop();
    return stopped == ELiberaRuntimeResult::Ok ? StartHost() : stopped;
}

auto ULiberaSpawnableComponent::SetPaused(bool bPause) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (bLoading) bPaused = bPause; // FinishLoading applies it
    if (!NativeHost || bRootFinished || bForceTerminated) return LastResult = ELiberaRuntimeResult::Ok;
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
    const auto result = CreateHost();
    if (bLoading) SetComponentTickEnabled(true);
    // A handler inside CreateHost may have stopped the effect, which is no failure.
    else bFailed = result != ELiberaRuntimeResult::Ok && !NativeHost;
    return result;
}

void ULiberaSpawnableComponent::FinishLoading()
{
    const auto paused = bPaused;
    SoftLibraryLoad.Reset();
    bPaused = false;
    (void)StartHost();
    if (paused) SetPaused(true);
    OnSharedFrameCompleted.Broadcast(); // the effect component mirrors the state and takes the ticking over
}

auto ULiberaSpawnableComponent::Fail(ELiberaRuntimeResult result) -> ELiberaRuntimeResult
{
    ReleaseHost();
    bFailed = true;
    return Report(result);
}

auto ULiberaSpawnableComponent::Stop(const FString& SignalName) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (bStopping) return ELiberaRuntimeResult::Busy;
    if (!SignalName.IsEmpty() && NativeHost)
    {
        if (bRootFinished || bForceTerminated) return LastResult = ELiberaRuntimeResult::Ok;
        if (DebugState) return ELiberaRuntimeResult::Busy; // as every Signal that has a value
        const auto generation = HostGeneration;
        auto outcome = liberafx::StopOutcome::Killed;
        const auto result = NativeHost->stopWithSignal(FTCHARToUTF8(*SignalName).Get(), outcome);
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

auto ULiberaSpawnableComponent::GetPropertyValues(const FString& name, TArray<double>& values) const -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    values.Reset();
    if (!NativeHost) return ELiberaRuntimeResult::NotReady;
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    double lanes[16]{};
    auto width = std::uint8_t{};
    const auto result = NativeHost->gameProperty(FTCHARToUTF8(*name).Get(), lanes, width);
    if (result == liberafx::Result::Ok) values.Append(lanes, width);
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::ClearProperty(const FString& name) -> ELiberaRuntimeResult
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!NativeHost) return Report(ELiberaRuntimeResult::NotReady);
    if (DebugJobPending()) return ELiberaRuntimeResult::Busy;
    return Report(ToLiberaResult(NativeHost->clearGameProperty(FTCHARToUTF8(*name).Get())));
}
