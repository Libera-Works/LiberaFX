using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // One handler for one Signal of this effect (docs/design/game-api.md §9.1), and how long an event's properties can be read.
    public sealed partial class LiberaFxEffect
    {
        private Dictionary<LiberaFxName, List<Action<LiberaFxGameIoEvent>>> signalBindings; // null until the first
        private int deliveryDepth;
        private NativeInstance.NativeSpawnableHostBase deliveringHost; // its events are with handlers now
        private NativeInstance.NativeSpawnableHostBase heldHost;       // released by a handler: its events are still read

        /// <summary>Calls the handler for each Output Signal of this name, of the effect or of an instance of its Spawnable
        /// Groups, before <see cref="SignalReceived"/>. It stays bound over Stop and Restart. Binding the same handler twice is Ok
        /// and binds it once. While the effect plays, a name that it does not have is NodeNotFound; before that the name is
        /// checked when the effect starts, with a warning.</summary>
        public NativeResult BindSignal(string name, Action<LiberaFxGameIoEvent> handler)
        {
            if (WrongThread(nameof(BindSignal))) return NativeResult.Busy;
            if (string.IsNullOrEmpty(name) || handler == null) return NativeResult.InvalidArgument;
            if (host != null && !HasOutputSignal(host, name, out var names))
                return Report(NativeResult.NodeNotFound, "The effect has no Output Signal '" + name + "'. It has: " + names + ".");
            signalBindings ??= new Dictionary<LiberaFxName, List<Action<LiberaFxGameIoEvent>>>();
            if (signalBindings.TryGetValue(new LiberaFxName(name), out var bound))
            {
                if (bound.Contains(handler)) return NativeResult.Ok;
                bound = new List<Action<LiberaFxGameIoEvent>>(bound) { handler }; // a delivery goes on with the list it began with
            }
            else bound = new List<Action<LiberaFxGameIoEvent>> { handler };
            signalBindings[new LiberaFxName(name)] = bound;
            return NativeResult.Ok;
        }

        /// <summary>Ends a binding from the next event on. NodeNotFound: this handler is not bound to the name.</summary>
        public NativeResult UnbindSignal(string name, Action<LiberaFxGameIoEvent> handler)
        {
            if (WrongThread(nameof(UnbindSignal))) return NativeResult.Busy;
            if (string.IsNullOrEmpty(name) || handler == null) return NativeResult.InvalidArgument;
            if (signalBindings == null || !signalBindings.TryGetValue(new LiberaFxName(name), out var bound) || !bound.Contains(handler))
                return NativeResult.NodeNotFound;
            if (bound.Count == 1) signalBindings.Remove(new LiberaFxName(name));
            else
            {
                bound = new List<Action<LiberaFxGameIoEvent>>(bound);
                bound.Remove(handler);
                signalBindings[new LiberaFxName(name)] = bound;
            }
            return NativeResult.Ok;
        }

        private void InvokeSignalBindings(LiberaFxGameIoEvent item)
        {
            if (signalBindings == null || item.Kind != OutputSignalKind || !signalBindings.TryGetValue(item.NameId, out var bound)) return;
            foreach (var handler in bound)
            {
                if (!this) return; // a handler destroyed the effect
                try { handler(item); }
                catch (Exception error) { Debug.LogException(error, this); }
            }
        }

        // At a start: the names that were bound before the package was known.
        private void CheckSignalBindings(NativeInstance.NativeSpawnableHostBase current)
        {
            if (signalBindings == null) return;
            foreach (var name in signalBindings.Keys)
                if (!HasOutputSignal(current, name.Text, out var names))
                    Debug.LogWarning("LiberaFx: a handler is bound to the Signal '" + name + "', which " + playedPackage.name + " does not have. It has: " + names + ".", this);
        }

        private static bool HasOutputSignal(NativeInstance.NativeSpawnableHostBase current, string name, out string names)
        {
            names = null;
            if (current.GetOutputSignalNames(out var all) != NativeResult.Ok) return true; // not a reason to refuse
            if (Array.IndexOf(all, name) >= 0) return true;
            names = all.Length == 0 ? "none" : string.Join(", ", all);
            return false;
        }

        // While its events are with handlers, a host that is let go stays readable: Stop in a handler, then a getter.
        private void ReleaseHost(NativeInstance.NativeSpawnableHostBase current)
        {
            if (current == null) return;
            LiberaFxGlobals.Leave(current);
            LiberaFxGlobals.EndPlay(current, LiberaFxGoneReason.Stopped); // #352: unless it is told already
            if (current == deliveringHost) heldHost = current;
            else current.Dispose();
        }

        // Also before a new start: an event of the play before has nothing to read then.
        private void DropHeldHost()
        {
            var held = heldHost;
            heldHost = null;
            held?.Dispose();
        }
    }
}
