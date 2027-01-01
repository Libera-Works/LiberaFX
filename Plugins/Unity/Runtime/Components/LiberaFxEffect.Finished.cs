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

    /// <summary>What happens to the GameObject when the effect is over.</summary>
    public enum LiberaFxWhenFinished
    {
        None = 0,
        /// <summary>The GameObject is switched off. The next Play switches it on again.</summary>
        Disable = 1,
        Destroy = 2
    }

    // #290 (docs/design/game-api.md §10): the end of a play, as Core tells it at the end of the effects' frame, never from
    // inside a call or an advance, so a handler may destroy the object.
    public sealed partial class LiberaFxEffect
    {
        [SerializeField, Tooltip("#290: what happens to this GameObject when the effect is over: nothing, Disable (switched off until the next Play) or Destroy. Not when the effect plays again by then.")]
        private LiberaFxWhenFinished whenFinished;

        /// <summary>What happens to the GameObject when the effect is over. Nothing, unless you choose it.</summary>
        public LiberaFxWhenFinished WhenFinished { get => whenFinished; set => whenFinished = value; }

        /// <summary>Once for each play, as its last event: after its Signals, and never from inside your own call. The effect may be
        /// played again or destroyed in it. An effect that repeats for ever does not send it by itself. Restart sends Stopped for
        /// the play that it ends. An object that is destroyed or switched off sends nothing.</summary>
        public event Action<LiberaFxFinishReason> Finished;

        private bool switchedOffByEnd;

        // #647 the next Play or Restart switches the GameObject on again that When Finished has switched off.
        private void SwitchOnAgain()
        {
            if (!switchedOffByEnd) return;
            switchedOffByEnd = false;
            gameObject.SetActive(true);
        }

        internal void TellFinished(in NativePlayerEvent told)
        {
            var reason = (LiberaFxFinishReason)told.reason;
            var handlers = Finished;
            if (handlers != null)
                foreach (Action<LiberaFxFinishReason> handler in handlers.GetInvocationList())
                {
                    if (!this) return; // a handler destroyed the effect
                    try { handler(reason); }
                    catch (Exception error) { Debug.LogException(error, this); }
                }
            if (!this || PlayState.play != told.play) return; // it plays again, or was switched off
            if (whenFinished == LiberaFxWhenFinished.Disable)
            {
                gameObject.SetActive(false);
                switchedOffByEnd = true;
            }
            else if (whenFinished == LiberaFxWhenFinished.Destroy) Destroy(gameObject);
        }
    }
}
