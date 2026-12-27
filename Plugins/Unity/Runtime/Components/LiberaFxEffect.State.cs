using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>What an effect does now (docs/design/game-api.md §2.2). The numbers are the same in every engine.</summary>
    public enum LiberaFxEffectState
    {
        /// <summary>Never played, or stopped.</summary>
        Idle = 0,
        /// <summary>Play was called and something it needs is not there yet; <see cref="LiberaFxEffect.LastError"/> names a missing library.</summary>
        Loading = 1,
        Playing = 2,
        /// <summary>Nothing new is emitted; what is alive finishes.</summary>
        Ending = 3,
        /// <summary>Ended by itself; its last values can still be read.</summary>
        Finished = 4,
        /// <summary>Ended by an error; <see cref="LiberaFxEffect.LastError"/> says why.</summary>
        Failed = 5
    }

    // #290: what the game asks of an effect and what it answers: state, play, pause, stop. Doing what is already done is Ok.
    public sealed partial class LiberaFxEffect
    {
        private const uint GameStateEnding = 16, GameStateFinished = 32; // LIBERA_GAME_STATE_*
        private bool failed;
        private bool inGame; // not a preview of the editor
        // Play was called, but a soft library the package declares is not bound yet (Loading without a host).
        private bool waitingForLibraries;
        private uint waitedSlots;
        private LiberaFxEffectAsset waitedPackage;
        // #370: a clip's effect for one start. Never in the saved field, so no scene can be saved with it.
        [NonSerialized] private LiberaFxEffectAsset clipPackage;
        private LiberaFxEffectAsset StartPackage => clipPackage ? clipPackage : package;
        private HashSet<string> toldCalls;

        /// <summary>The effect to play. A change counts from the next start.</summary>
        public LiberaFxEffectAsset Package { get => package; set => package = value; }

        public LiberaFxEffectState State
        {
            get
            {
                var current = host;
                if (current == null)
                    return waitingForLibraries ? LiberaFxEffectState.Loading : failed ? LiberaFxEffectState.Failed : LiberaFxEffectState.Idle;
                if (rootFinished || effectForced) return LiberaFxEffectState.Finished;
                // Over in Core but not seen by a frame yet: still Ending, its last picture is up.
                return (LiberaFxGameTags.GameState(current) & (GameStateEnding | GameStateFinished)) != 0
                    ? LiberaFxEffectState.Ending : LiberaFxEffectState.Playing;
            }
        }

        /// <summary>Playing or Ending, paused or not.</summary>
        public bool IsPlaying => State is LiberaFxEffectState.Playing or LiberaFxEffectState.Ending;

        public bool IsPaused => paused && CanPause;

        /// <summary>#352: the ID of what plays now, as in its Signals and in <see cref="LiberaFxGlobals.StateSignal"/>. Each play has
        /// a new one. 0 when nothing plays.</summary>
        public ulong EffectId => host != null && !rootFinished && !effectForced ? LiberaFxGlobals.EffectId(host) : 0;

        // What only the engine knows. A component has no state "hidden" of its own here: see GameHidden for what the game hides.
        internal void PublishOwnerState()
        {
            if (host != null && host.HandleOrZero != 0)
                NativeStateSignals.libera_spawnable_host_set_owner_state(host.HandleOrZero, 0, IsPaused ? 1u : 0u);
        }

        // While waiting for a library too: the effect then starts paused.
        private bool CanPause => host != null ? !rootFinished && !effectForced : waitingForLibraries;

        /// <summary>Loading because of an unbound soft library, which only the game or the author can bind.</summary>
        internal bool WaitsForLibraries => waitingForLibraries;

        /// <summary>Plays from 0. A paused effect goes on; one that plays already is left alone (see <see cref="Restart"/>).</summary>
        public NativeResult Play()
        {
            if (WrongThread(nameof(Play))) return NativeResult.Busy;
            if (host != null && !rootFinished && !effectForced) return Resume();
            return StartAnew(null, waitingForLibraries && package == waitedPackage); // it waits with the seed it has
        }

        /// <summary>Stops what plays and plays from 0.</summary>
        public NativeResult Restart() => RestartWith(null);

        /// <summary>#370: plays this effect once in place of <see cref="Package"/>, also when it waits for a library first.
        /// Null plays the component's own.</summary>
        internal NativeResult RestartWith(LiberaFxEffectAsset clip) =>
            WrongThread(nameof(Restart)) ? NativeResult.Busy : StartAnew(clip, false);

        private NativeResult StartAnew(LiberaFxEffectAsset clip, bool keepSeed)
        {
            paused = false;
            if (host != null)
            {
                var stopped = StopPlayback();
                if (stopped != NativeResult.Ok) return stopped;
                if (host != null)
                    return Report(NativeResult.Busy, "A reentrant callback started another playback; refusing to replace it.");
            }
            failed = false;
            waitingForLibraries = false;
            clipPackage = clip;
            if (!keepSeed)
            {
                OpenPlay();
                ChooseSeed();
            }
            return StartPlayback();
        }

        // #416 (docs/design/game-seed.md §4): the order of the Play calls decides who gets which seed, not how long each one loads.
        // A preview takes none from the game.
        private void ChooseSeed()
        {
            var package = StartPackage; // a Timeline clip's effect chooses by its own setting
            playSeed = overrideSeed ? seed : null;
            playTrulyRandom = null;
            if (overrideSeed || !package || package.PackageBytes == null || package.PackageBytes.Length == 0) return;
            if (!LiberaFxPackage.ReadSeedSource(LiberaFxAssetOverride.PlayedPackage(package.PackageBytes), out var source, out var takesShared, out var takesTrulyRandom)) return; // StartPlayback says why
            if (takesShared)
            {
                var shared = Application.isPlaying && !manualPreviewTime ? LiberaFxRandom.NextShared() : 0;
                if (source == LiberaFxPackage.SeedShared) playSeed = shared;
            }
            if (takesTrulyRandom) playTrulyRandom = LiberaFxRandom.NextTrulyRandom();
            if (source == LiberaFxPackage.SeedTrulyRandom) playSeed = playTrulyRandom;
        }

        public NativeResult Pause()
        {
            if (WrongThread(nameof(Pause))) return NativeResult.Busy;
            if (CanPause) paused = true;
            return NativeResult.Ok;
        }

        public NativeResult Resume()
        {
            if (WrongThread(nameof(Resume))) return NativeResult.Busy;
            // The worker of the debugger has the host: UpdateDebugger does it when the job is back.
            if (IsPaused && debugPending) skipSignalsAfterDebug = true;
            else if (IsPaused) LiberaFxGlobals.Resumed(host);
            paused = false;
            return NativeResult.Ok;
        }

        /// <summary>Ends the effect in this call and releases everything it has, GPU buffers too.</summary>
        public NativeResult Stop()
        {
            if (WrongThread(nameof(Stop))) return NativeResult.Busy;
            failed = false;
            waitingForLibraries = false;
            var stopped = StopPlayback();
            if (host == null) ClosePlay(LiberaFxFinishReason.Stopped); // it waited for a library
            return stopped;
        }

        /// <summary>Sends the effect's Input Signal of this name once and lets the effect end itself. An effect without
        /// such a Signal, or an empty name, stops at once. A finished one stays Finished: nobody is there to take it.</summary>
        public NativeResult Stop(string signal) => Stop(new LiberaFxName(signal));

        public NativeResult Stop(LiberaFxName signal)
        {
            if (WrongThread(nameof(Stop))) return NativeResult.Busy;
            var current = host;
            if (signal == default || current == null) return Stop();
            if (rootFinished || effectForced) return NativeResult.Ok;
            var result = LiberaFxGameTags.StopOne(current, signal, out var outcome);
            if (result != NativeResult.Ok) return Report(result, "Stop with the Signal '" + signal + "' failed: " + result + ".");
            DrainEvents(current);
            if (outcome == 0 && host == current) ReleasePlayback(current);
            return NativeResult.Ok;
        }

        private NativeResult FailStart(NativeResult result, string message)
        {
            failed = true;
            ClosePlay(LiberaFxFinishReason.Failed); // before the Error event, whose handler may play it again
            return Report(result, message);
        }

        private NativeResult WaitForLibraries(uint slots, string message)
        {
            waitingForLibraries = true;
            waitedSlots = slots;
            waitedPackage = StartPackage;
            if (LastError != message) Debug.LogWarning("LiberaFx: " + message + " The effect starts once it is bound.", this);
            LastError = message;
            return NativeResult.Ok;
        }

        private void StartWhenLibrariesAreBound()
        {
            var next = StartPackage;
            if (!waitingForLibraries || next == waitedPackage && next && !next.HasSoftLibraries(waitedSlots)) return;
            waitingForLibraries = false;
            if (next != waitedPackage) ChooseSeed(); // the seed it waited with is the other effect's
            StartPlayback();
        }

        // From another thread a call does nothing and says so once per call name; Unity's objects are not touched.
        private bool WrongThread(string call)
        {
            if (UnityInstanceSession.OnMainThread) return false;
            lock (renderStatistics)
                if (!(toldCalls ??= new HashSet<string>(StringComparer.Ordinal)).Add(call)) return true;
            Debug.LogWarning("LiberaFx: " + call + " was called from another thread and did nothing. Call it on Unity's main thread.");
            return true;
        }
    }
}
