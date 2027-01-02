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
        private LiberaFxStage stage;
        private ulong player; // Core's: its state, its plays and its host (docs/design/playback-object.md); from the first Play until the object is switched off
        private uint playerNumber, heard;
        private bool inGame; // not a preview of the editor
        private bool failedWhenOff; // switched off after an error: it stays Failed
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
                var state = PlayState.state;
                return player == 0 && failedWhenOff ? LiberaFxEffectState.Failed : (LiberaFxEffectState)state;
            }
        }

        internal ulong Player => player;

        private NativePlayerState PlayState
        {
            get
            {
                var state = new NativePlayerState { structSize = 64 };
                return player != 0 && LiberaNative.libera_player_state(player, ref state) == NativeResult.Ok ? state : default;
            }
        }

        /// <summary>Playing or Ending, paused or not.</summary>
        public bool IsPlaying => State is LiberaFxEffectState.Playing or LiberaFxEffectState.Ending;

        public bool IsPaused => pauseAfterDebug ?? PlayState.paused != 0;

        /// <summary>#352: the ID of what plays now, as in its Signals and in <see cref="LiberaFxGlobals.StateSignal"/>. Each play has
        /// a new one. 0 when nothing plays.</summary>
        public ulong EffectId
        {
            get
            {
                var state = PlayState;
                return state.state is (uint)LiberaFxEffectState.Playing or (uint)LiberaFxEffectState.Ending ? state.effectId : 0;
            }
        }

        /// <summary>Loading because of an unbound soft library, which only the game or the author can bind.</summary>
        internal bool WaitsForLibraries => waitingForLibraries;

        // #647 switched off: no frame would come.
        private bool OutOfTheGame => Application.isPlaying && !manualPreviewTime && !isActiveAndEnabled;

        /// <summary>Plays from 0. A paused effect goes on; one that plays already is left alone (see <see cref="Restart"/>).
        /// NotReady while the object or the component is switched off.</summary>
        public NativeResult Play()
        {
            if (WrongThread(nameof(Play))) return NativeResult.Busy;
            SwitchOnAgain();
            return OutOfTheGame ? NativeResult.NotReady : StartAnew(null);
        }

        /// <summary>The Live Game link plays an effect before it shows it: one that does not start never replaces the one that is seen.</summary>
        internal NativeResult PlayBeforeShown() => WrongThread(nameof(Play)) ? NativeResult.Busy : StartAnew(null);

        /// <summary>Stops what plays and plays from 0.</summary>
        public NativeResult Restart() => RestartWith(null);

        /// <summary>#370: plays this effect once in place of <see cref="Package"/>, also when it waits for a library first.
        /// Null plays the component's own.</summary>
        internal NativeResult RestartWith(LiberaFxEffectAsset clip)
        {
            if (WrongThread(nameof(Restart))) return NativeResult.Busy;
            SwitchOnAgain();
            if (OutOfTheGame) return NativeResult.NotReady;
            if (LiberaFxRandom.Asking) return NativeResult.Busy; // before anything stops
            var stopped = StopPlayback();
            return stopped == NativeResult.Ok ? StartAnew(clip) : stopped;
        }

        private NativeResult StartAnew(LiberaFxEffectAsset clip)
        {
            if (LiberaFxRandom.Asking) return NativeResult.Busy; // #416: a generator that plays would ask itself again
            var result = HavePlayer();
            var needsHost = 0u;
            if (result == NativeResult.Ok) result = LiberaNative.libera_player_play(player, out needsHost);
            if (result != NativeResult.Ok) return result;
            pauseAfterDebug = null;
            if (needsHost == 0)
            {
                // What plays goes on. One that waits for a library looks again, with the seed it has.
                if (!waitingForLibraries) return result;
                waitingForLibraries = false;
                clipPackage = clip;
                if (package != waitedPackage) ChooseSeed();
                return StartPlayback();
            }
            DropPlayback(); // of the last play, which was over
            clipPackage = clip;
            ChooseSeed();
            return StartPlayback();
        }

        // Of the running game, or of the previews.
        private NativeResult HavePlayer()
        {
            var game = Application.isPlaying && !manualPreviewTime;
            if (player != 0 && (game != inGame || !stage.IsUsable)) ReleasePlayer();
            failedWhenOff = false;
            if (player != 0) return NativeResult.Ok;
            inGame = game;
            if (!Application.isPlaying) LiberaFxEditor.Current?.PlaysInEditMode(this);
            stage = game ? LiberaFxStage.Game : LiberaFxStage.Preview;
            heard = 0;
            if (game) LiberaFxSharedSimulation.KeepAlive(); // its frame tells the end, also of a play that cannot begin
            var made = stage.CreatePlayer(this, out player, out playerNumber);
            if (made == NativeResult.Ok) UpdateHeard(); // a play that cannot begin has no frame of its own before its error is told
            return made;
        }

        // The object is switched off or destroyed: Gone is told, and nothing else.
        private void ReleasePlayer()
        {
            if (player == 0) return;
            var failed = State == LiberaFxEffectState.Failed;
            LeaveDebugger();
            KeepPreviewReport(host, NativeResult.Ok);
            var (old, number) = (player, playerNumber);
            player = 0;
            waitingForLibraries = false;
            DropPlayback();
            failedWhenOff = failed;
            stage.ReleasePlayer(old, number);
        }

        // Whom the game listens to; the rest is not made. A Signal can be a script action that nobody has bound, which is said.
        private void UpdateHeard()
        {
            var kinds = 1u << (int)LiberaNative.LIBERA_PLAYER_EVENT_SIGNAL | 1u << (int)LiberaNative.LIBERA_PLAYER_EVENT_ERROR;
            if (inGame) kinds |= 1u << (int)LiberaNative.LIBERA_PLAYER_EVENT_FINISHED;
            if (PropertyChanged != null) kinds |= 1u << (int)LiberaNative.LIBERA_PLAYER_EVENT_PROPERTY;
            if (HostEventReceived != null) kinds |= 1u << (int)LiberaNative.LIBERA_PLAYER_EVENT_INSTANCE;
            if (kinds != heard && LiberaNative.libera_player_set_heard(player, kinds) == NativeResult.Ok) heard = kinds;
        }

        // #416 (docs/design/game-seed.md §4): the order of the Play calls decides who gets which seed, not how long each one loads.
        // A preview takes none from the game.
        private void ChooseSeed()
        {
            var package = StartPackage; // a Timeline clip's effect chooses by its own setting
            playSeed = overrideSeed ? seed : null;
            playTrulyRandom = playShared = null;
            if (overrideSeed || !package || package.PackageBytes == null || package.PackageBytes.Length == 0) return;
            if (!LiberaFxPackage.ReadSeedSource(LiberaFxDevelopment.PlayedPackage(package.PackageBytes), out var source, out var takesShared, out var takesTrulyRandom)) return; // StartPlayback says why
            if (takesShared)
            {
                playShared = Application.isPlaying && !manualPreviewTime ? LiberaFxRandom.NextShared() : 0;
                if (source == LiberaNative.LIBERA_SEED_SHARED) playSeed = playShared;
            }
            if (takesTrulyRandom) playTrulyRandom = LiberaFxRandom.NextTrulyRandom();
            if (source == LiberaNative.LIBERA_SEED_TRULY_RANDOM) playSeed = playTrulyRandom;
        }

        public NativeResult Pause()
        {
            if (WrongThread(nameof(Pause))) return NativeResult.Busy;
            return SetPaused(true);
        }

        public NativeResult Resume()
        {
            if (WrongThread(nameof(Resume))) return NativeResult.Busy;
            return SetPaused(false);
        }

        private NativeResult SetPaused(bool on)
        {
            if (player == 0) return NativeResult.Ok;
            // The worker of the debugger has the host: UpdateDebugger does it when the job is back.
            if (!debugPending) return LiberaNative.libera_player_set_paused(player, on ? 1u : 0u);
            pauseAfterDebug = on;
            pausedInDebug |= on;
            return NativeResult.Ok;
        }

        /// <summary>Ends the effect in this call and releases everything it has, GPU buffers too.</summary>
        public NativeResult Stop()
        {
            if (WrongThread(nameof(Stop))) return NativeResult.Busy;
            return StopPlayback();
        }

        private unsafe NativeResult StopPlayback()
        {
            if (debugging)
            {
                var detached = DetachExecutionDebugger();
                if (detached != NativeResult.Ok) return detached;
            }
            waitingForLibraries = false;
            failedWhenOff = false;
            if (player == 0) return NativeResult.Ok;
            KeepPreviewReport(host, NativeResult.Ok);
            if (host != null) TellLosses(host);
            var result = LiberaNative.libera_player_stop(player, null);
            DropPlayback();
            return result;
        }

        /// <summary>Sends the effect's Input Signal of this name once and lets the effect end itself. An effect without
        /// such a Signal, or an empty name, stops at once. A finished one stays Finished: nobody is there to take it.</summary>
        public NativeResult Stop(string signal) => Stop(new LiberaFxName(signal));

        public unsafe NativeResult Stop(LiberaFxName signal)
        {
            if (WrongThread(nameof(Stop))) return NativeResult.Busy;
            if (signal == default || host == null) return Stop();
            if (debugPending) return NativeResult.Busy;
            NativeResult result;
            fixed (byte* text = LiberaFxPackageNames.Text(signal.Text, stackalloc byte[LiberaFxPackageNames.TextRoom], System.Text.Encoding.UTF8))
                result = LiberaNative.libera_player_stop(player, text);
            if (result != NativeResult.Ok) return Report(result, "Stop with the Signal '" + signal + "' failed: " + result + ".");
            if (PlayState.host == 0)
            {
                KeepPreviewReport(host, NativeResult.Ok);
                DropPlayback();
            }
            return NativeResult.Ok;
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
