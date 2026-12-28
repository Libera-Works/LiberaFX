using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The State Signal of the running game (#352, docs/design/sound.md §2): the rules are Core's (LbStateSignals.h). Main thread.
    public static unsafe partial class LiberaFxGlobals
    {
        private static ulong states; // the first effect makes it
        private static bool statesHeard;

        /// <summary>What happened to an effect, without a node in its graph: its ID, the instance, what, and why it is gone. The
        /// instance is 0 for the effect with everything in it, or the one that is gone; you hear of an instance only when it had
        /// sent a Signal. In one frame Hidden, Shown, Paused and Resumed come first, then the Signals of the effects, then what is
        /// gone. It costs nothing while nobody listens.</summary>
        public static event Action<ulong, ulong, LiberaFxStateSignalType, LiberaFxGoneReason> StateSignal;

        /// <summary>The effect whose play has this ID (<see cref="LiberaFxEffect.EffectId"/>); null once that play is over.</summary>
        public static LiberaFxEffect FindEffect(ulong effectId)
        {
            if (WrongThread(nameof(FindEffect))) return null;
            var effect = LiberaFxStage.GameInUse?.Find(effectId);
            return effect ? effect : null;
        }

        // For the stage of the game. 0: no game runs.
        internal static ulong States()
        {
            lock (gate) if (!running) return 0;
            if (states == 0 && NativeStateSignals.libera_state_signals_create(out states) != NativeResult.Ok) return 0;
            statesHeard = false;
            Listen();
            return states;
        }

        // Before each frame, and at a start: what nobody hears is not made.
        internal static void Listen()
        {
            var heard = StateSignal != null;
            if (states == 0 || heard == statesHeard) return;
            statesHeard = heard;
            NativeStateSignals.libera_state_signals_set_heard(states, heard ? 1u : 0u);
        }

        internal static ulong EffectId(NativeInstance.NativeSpawnableHostBase host) =>
            host != null && host.HandleOrZero != 0 &&
            NativeStateSignals.libera_spawnable_host_effect_id(host.HandleOrZero, out var id) == NativeResult.Ok ? id : 0;

        internal static void TellState(in NativePlayerEvent item)
        {
            var handlers = StateSignal;
            if (handlers == null) return;
            foreach (Action<ulong, ulong, LiberaFxStateSignalType, LiberaFxGoneReason> handler in handlers.GetInvocationList())
                try { handler(item.effectId, item.instanceNumber, (LiberaFxStateSignalType)item.state, (LiberaFxGoneReason)item.reason); }
                catch (Exception error) { Debug.LogException(error, handler.Target as UnityEngine.Object); }
        }

        private static void EndStates()
        {
            LiberaFxStage.EndGame();
            if (states != 0) NativeStateSignals.libera_state_signals_release(states); // the stage keeps it until its last effect is gone
            states = 0;
            statesHeard = false;
            StateSignal = null;
        }
    }
}
