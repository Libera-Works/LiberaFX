using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>Why a play is over, with the words of <see cref="LiberaFxGlobals.StateSignal"/>. The same numbers in every engine.</summary>
    public enum LiberaFxFinishReason
    {
        /// <summary>By itself, also after Finish or a Stop with a Signal.</summary>
        Ended = 0,
        /// <summary>By Stop, or by Restart, which stops it first.</summary>
        Stopped = 1,
        /// <summary>It could not play, or not go on; <see cref="LiberaFxEffect.LastError"/> says why.</summary>
        Failed = 2
    }

    // #290 (docs/design/game-api.md §10): the end of a play. LiberaFxGlobals tells it at the end of the effects' frame, never from
    // inside a call or an advance, so a handler may destroy the object.
    public sealed partial class LiberaFxEffect
    {
        private bool playOpen; // Play was called in the game, and its end is not on its way yet

        /// <summary>Once for each play, as its last event: after its Signals, and never from inside your own call. The effect may be
        /// played again or destroyed in it. An effect that repeats for ever does not send it by itself. Restart sends Stopped for
        /// the play that it ends. An object that is destroyed or switched off sends nothing.</summary>
        public event Action<LiberaFxFinishReason> Finished;

        private void OpenPlay()
        {
            ClosePlay(LiberaFxFinishReason.Stopped); // it waited for a library
            if (!Application.isPlaying || manualPreviewTime) return;
            playOpen = true;
        }

        // Stopped after it had run out: it ended.
        private LiberaFxFinishReason EndReason => rootFinished && !effectForced ? LiberaFxFinishReason.Ended : LiberaFxFinishReason.Stopped;

        private void ClosePlay(LiberaFxFinishReason reason)
        {
            if (!playOpen) return;
            playOpen = false;
            LiberaFxGlobals.QueueEnd(this, reason);
        }

        internal void TellEnd(LiberaFxFinishReason reason)
        {
            var handlers = Finished;
            if (handlers != null)
                foreach (Action<LiberaFxFinishReason> handler in handlers.GetInvocationList())
                {
                    if (!this) return; // a handler destroyed the effect
                    try { handler(reason); }
                    catch (Exception error) { Debug.LogException(error, this); }
                }
        }
    }
}
