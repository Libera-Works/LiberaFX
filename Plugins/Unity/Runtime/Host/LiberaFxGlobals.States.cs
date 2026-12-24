using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The State Signal of the running game (#352, docs/design/sound.md §2): the rules are Core's (LbStateSignals.h). Main thread.
    public static unsafe partial class LiberaFxGlobals
    {
        private static readonly Dictionary<ulong, LiberaFxEffect> plays = new Dictionary<ulong, LiberaFxEffect>(); // by effect ID
        private static ulong states; // the first effect makes it
        private static bool statesTold; // in this frame
        private static bool telling;    // in a handler of StateSignal

        /// <summary>What happened to an effect, without a node in its graph: its ID, the instance, what, and why it is gone. The
        /// instance is 0 for the effect with everything in it, or the one that is gone; you hear of an instance only when it had
        /// sent a Signal. In one frame Hidden, Shown, Paused and Resumed come first, then the Signals of the effects, then what is
        /// gone. It costs nothing while nobody listens.</summary>
        public static event Action<ulong, ulong, LiberaFxStateSignalType, LiberaFxGoneReason> StateSignal;

        /// <summary>The effect whose play has this ID (<see cref="LiberaFxEffect.EffectId"/>); null once that play is over.</summary>
        public static LiberaFxEffect FindEffect(ulong effectId)
        {
            if (WrongThread(nameof(FindEffect)) || states == 0) return null;
            if (NativeStateSignals.libera_state_signals_find(states, effectId, out var host) != NativeResult.Ok || host == 0) return null;
            return plays.TryGetValue(effectId, out var effect) && effect ? effect : null;
        }

        internal static void JoinStates(LiberaFxEffect effect, NativeInstance.NativeSpawnableHostBase host)
        {
            lock (gate) if (!running) return;
            if (states == 0 && NativeStateSignals.libera_state_signals_create(out states) != NativeResult.Ok) return;
            NativeStateSignals.libera_state_signals_set_heard(states, StateSignal != null ? 1u : 0u);
            if (NativeStateSignals.libera_spawnable_host_set_state_signals(host.RuntimeHandle, states) != NativeResult.Ok) return;
            plays[EffectId(host)] = effect;
            LiberaFxSharedSimulation.KeepAlive(); // its LateUpdate delivers
        }

        internal static ulong EffectId(NativeInstance.NativeSpawnableHostBase host) =>
            host != null && host.HandleOrZero != 0 &&
            NativeStateSignals.libera_spawnable_host_effect_id(host.HandleOrZero, out var id) == NativeResult.Ok ? id : 0;

        // The play is over; for this reason, if it still ran. Before its host goes.
        internal static void EndPlay(NativeInstance.NativeSpawnableHostBase host, LiberaFxGoneReason reason)
        {
            if (plays.Count == 0 || !plays.Remove(EffectId(host))) return;
            NativeStateSignals.libera_spawnable_host_end_play(host.HandleOrZero, (uint)reason);
        }

        // Before the first Signal of a frame.
        internal static void DeliverStates()
        {
            if (statesTold || telling || delivering || states == 0) return;
            statesTold = true;
            var heard = StateSignal != null;
            NativeStateSignals.libera_state_signals_set_heard(states, heard ? 1u : 0u);
            if (heard)
                foreach (var effect in plays.Values)
                    if (effect) effect.PublishOwnerState();
            NativeStateSignals.libera_state_signals_collect(states);
            while (Next(false)) { }
        }

        private static void DeliverGone()
        {
            while (Next(true)) { }
            statesTold = false;
        }

        private static bool Next(bool gone)
        {
            if (states == 0) return false; // a handler ended the game
            var signal = new NativeStateSignal { structSize = (uint)Marshal.SizeOf<NativeStateSignal>() };
            var result = gone ? NativeStateSignals.libera_state_signals_next_gone(states, ref signal, out var has)
                : NativeStateSignals.libera_state_signals_next_state(states, ref signal, out has);
            if (result != NativeResult.Ok || has == 0) return false;
            var handlers = StateSignal;
            if (handlers == null) return true;
            telling = true;
            try
            {
                foreach (Action<ulong, ulong, LiberaFxStateSignalType, LiberaFxGoneReason> handler in handlers.GetInvocationList())
                    try { handler(signal.effectId, signal.instanceNumber, (LiberaFxStateSignalType)signal.type, (LiberaFxGoneReason)signal.reason); }
                    catch (Exception error) { Debug.LogException(error, handler.Target as UnityEngine.Object); }
            }
            finally { telling = false; }
            return true;
        }

        // ---- The Finished event of each effect (#290, docs/design/game-api.md §10) ----

        private static List<(LiberaFxEffect effect, uint play, LiberaFxFinishReason reason)> ends = new(), endsToTell = new();
        private static bool tellingEnds;

        internal static void QueueEnd(LiberaFxEffect effect, uint play, LiberaFxFinishReason reason)
        {
            lock (gate) if (!running) return;
            ends.Add((effect, play, reason));
            LiberaFxSharedSimulation.KeepAlive(); // its LateUpdate delivers
        }

        // What a handler ends comes in the next frame: an effect that fails at once and is played again by its handler does not
        // hold the frame.
        private static void DeliverEnds()
        {
            if (tellingEnds || ends.Count == 0) return;
            (ends, endsToTell) = (endsToTell, ends);
            tellingEnds = true;
            try
            {
                foreach (var (effect, play, reason) in endsToTell)
                    if (effect) effect.TellEnd(play, reason);
            }
            finally
            {
                endsToTell.Clear();
                tellingEnds = false;
            }
        }

        private static void EndStates()
        {
            ends.Clear();
            if (states != 0) NativeStateSignals.libera_state_signals_release(states); // effects that still have it tell nothing more
            states = 0;
            StateSignal = null;
            plays.Clear();
            statesTold = telling = false;
        }
    }
}
