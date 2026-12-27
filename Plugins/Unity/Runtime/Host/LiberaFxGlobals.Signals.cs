using System;
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // What the effects send to the game, and how an effect and the game's globals find each other. Main thread.
    public static unsafe partial class LiberaFxGlobals
    {
        private static readonly Dictionary<LiberaFxGlobalId, List<Action<LiberaFxGameIoEvent>>> bindings =
            new Dictionary<LiberaFxGlobalId, List<Action<LiberaFxGameIoEvent>>>();
        private static readonly Dictionary<ulong, LiberaFxEffect> players = new Dictionary<ulong, LiberaFxEffect>(); // by their host
        private static readonly byte[] noContainer = new byte[16];
        private static CoordinateBasis effectBasis; // of the first effect with a global (#162)
        private static bool hasBasis, basisWarned, delivering;

        /// <summary>Every global Signal an effect sends, once in each frame, after the effects have had their own events. The
        /// event's TryGetProperty reads the Output Properties of the effect that sent it, also when that effect is gone.</summary>
        public static event Action<LiberaFxGameIoEvent> SignalReceived;

        /// <summary>Calls the handler for each global Signal with this id, before <see cref="SignalReceived"/>. It stays bound over
        /// a scene change, but not when it belongs to an object that is destroyed. Binding the same handler twice is Ok and binds
        /// it once. NodeNotFound: the project's list has no such Output Signal.</summary>
        public static NativeResult BindSignal(LiberaFxGlobalId id, Action<LiberaFxGameIoEvent> handler)
        {
            if (WrongThread(nameof(BindSignal))) return NativeResult.Busy;
            if (!id.IsValid || handler == null) return NativeResult.InvalidArgument;
            var globals = Store();
            if (globals == 0) return NativeResult.NotReady;
            var bytes = stackalloc byte[16];
            id.CopyTo(bytes);
            var known = Describe(globals, bytes, out var kind, out _, out _);
            // Without the project's list an effect that starts later may bring it.
            if (known ? kind != NativeGlobals.OutputSignal : hasList) return Say(id, NativeResult.NodeNotFound, "Output Signal");
            // A delivery goes on with the list it began with.
            var bound = bindings.TryGetValue(id, out var old) ? new List<Action<LiberaFxGameIoEvent>>(old) : new List<Action<LiberaFxGameIoEvent>>();
            bound.RemoveAll(IsGone);
            if (!bound.Contains(handler)) bound.Add(handler);
            bindings[id] = bound;
            return NativeResult.Ok;
        }

        /// <summary>Ends a binding from the next event on. NodeNotFound: this handler is not bound to the id.</summary>
        public static NativeResult UnbindSignal(LiberaFxGlobalId id, Action<LiberaFxGameIoEvent> handler)
        {
            if (WrongThread(nameof(UnbindSignal))) return NativeResult.Busy;
            if (handler == null) return NativeResult.InvalidArgument;
            if (!bindings.TryGetValue(id, out var bound) || !bound.Contains(handler)) return NativeResult.NodeNotFound;
            bound = new List<Action<LiberaFxGameIoEvent>>(bound);
            bound.Remove(handler);
            if (bound.Count == 0) bindings.Remove(id);
            else bindings[id] = bound;
            return NativeResult.Ok;
        }

        private static bool IsGone(Action<LiberaFxGameIoEvent> handler) => handler.Target is UnityEngine.Object owner && !owner;

        private static bool WrongThread(string call)
        {
            if (UnityInstanceSession.OnMainThread) return false;
            Debug.LogWarning("LIBERA FX: LiberaFxGlobals." + call + " was called from another thread and did nothing. Call it on the main thread.");
            return true;
        }

        private static bool Describe(ulong globals, byte* id, out uint kind, out uint type, out string name)
        {
            var text = stackalloc byte[256];
            var result = NativeGlobals.libera_global_io_describe(globals, id, out kind, out type, out _, text, 256, out var length);
            name = result == NativeResult.Ok ? NameOf(id, new ReadOnlySpan<byte>(text, (int)length)) : "";
            return result == NativeResult.Ok || result == NativeResult.InsufficientWork;
        }

        // #593: a global's id and name as the game gets them, made once and again when Core has another name for it.
        private sealed class Known { public LiberaFxGlobalId Id; public byte[] Utf8; public string Name; }
        private static readonly Dictionary<(ulong, ulong), Known> knownGlobals = new Dictionary<(ulong, ulong), Known>();

        private static Known KnownOf(byte* id)
        {
            var key = (((ulong*)id)[0], ((ulong*)id)[1]);
            if (!knownGlobals.TryGetValue(key, out var found)) knownGlobals.Add(key, found = new Known { Id = LiberaFxGlobalId.From(id) });
            return found;
        }

        private static string NameOf(byte* id, ReadOnlySpan<byte> utf8)
        {
            var found = KnownOf(id);
            if (found.Name == null || !utf8.SequenceEqual(found.Utf8))
            {
                found.Utf8 = utf8.ToArray();
                found.Name = Encoding.UTF8.GetString(utf8);
            }
            return found.Name;
        }

        // Before the effect's first step. That step is made alone, before the world's next advance: the effect has the store
        // itself until then.
        internal static void Join(LiberaFxEffect effect, NativeInstance.NativeSpawnableHostBase host)
        {
            var handle = host.RuntimeHandle;
            if (NativeGlobals.libera_spawnable_host_uses_global_io(handle, out var uses) != NativeResult.Ok || uses == 0) return;
            var globals = Store();
            if (globals == 0) return;
            var basis = host.CoordinateBasis;
            if (!hasBasis)
            {
                hasBasis = true;
                effectBasis = basis;
                NativeGlobals.libera_global_io_set_coordinate_basis(globals, ref basis);
            }
            else if (!basisWarned && !effectBasis.Equals(basis))
            {
                basisWarned = true;
                Debug.LogWarning("LIBERA FX: effects with different coordinate bases share the game's globals; places and transforms are " +
                    "converted with the first effect's. Give them the same basis.", effect);
            }
            players[handle] = effect;
            NativeInstance.Check(NativeGlobals.libera_spawnable_host_set_global_io(handle, globals));
            LiberaFxSharedSimulation.UseGlobals(globals);
            if (NativeGlobals.libera_spawnable_host_global_io_mismatches(handle, out var mismatches) == NativeResult.Ok && mismatches != 0)
                Debug.LogWarning("LIBERA FX: " + effect.name + " was exported when " + mismatches + " of its globals had another type. They keep " +
                    "their initial values and hear nothing. Export the effect again.", effect);
        }

        internal static void Leave(NativeInstance.NativeSpawnableHostBase host)
        {
            if (players.Count != 0 && host != null && host.HandleOrZero != 0) players.Remove(host.HandleOrZero);
        }

        internal static void HandOver(NativeInstance.NativeSpawnableHostBase host)
        {
            if (players.ContainsKey(host.RuntimeHandle)) NativeGlobals.libera_spawnable_host_hand_over_global_signals(host.RuntimeHandle);
        }

        // The end of a pause: an effect that advances on its own does not hear what was sent meanwhile.
        internal static void Resumed(NativeInstance.NativeSpawnableHostBase host)
        {
            if (players.Count != 0 && host != null && host.HandleOrZero != 0 && players.ContainsKey(host.HandleOrZero))
                NativeGlobals.libera_spawnable_host_skip_global_signals(host.HandleOrZero);
        }

        // At the end of the effects' frame. One at a time: those that wait keep their Output Properties.
        internal static void Deliver()
        {
            if (delivering || telling) return; // in a handler: the delivery around it goes on with the rest
            DeliverStates(); // #352
            DeliverGlobals();
            DeliverGone();
            DeliverEnds(); // #290: last, as a handler may destroy any effect
        }

        private static void DeliverGlobals()
        {
            ulong globals;
            lock (gate) globals = store;
            if (globals == 0) return;
            delivering = true;
            try
            {
                while (running)
                {
                    var signal = new NativeGlobalSignal { structSize = (uint)sizeof(NativeGlobalSignal) };
                    if (NativeGlobals.libera_global_io_next_signal(globals, ref signal, out var has) != NativeResult.Ok || has == 0) return;
                    Describe(globals, signal.id, out _, out var type, out var name);
                    var values = new double[16];
                    for (var index = 0; index < 16; ++index) values[index] = signal.values[index];
                    var position = new[] { signal.position[0], signal.position[1], signal.position[2] };
                    if (hasBasis) position = effectBasis.Convert(SpatialValueKind.Position, true, position);
                    players.TryGetValue(signal.host, out var effect);
                    var item = new LiberaFxGameIoEvent(noContainer, 0, uint.MaxValue, LiberaFxEffect.OutputSignalKind, (byte)signal.width,
                        type == NativeGlobals.TypeColor, values, new LiberaFxName(name), position, default)
                    {
                        Effect = effect ? effect : null, GlobalId = KnownOf(signal.id).Id, Global = signal, FromGlobals = globals,
                        EffectId = signal.effectId, InstanceNumber = signal.instanceNumber
                    };
                    try { Call(item); }
                    finally { item.FromGlobals = 0; }
                }
            }
            finally { delivering = false; }
        }

        private static void Call(LiberaFxGameIoEvent item)
        {
            if (bindings.TryGetValue(item.GlobalId, out var bound))
                foreach (var handler in bound)
                    if (!IsGone(handler)) Call(handler, item);
            var handlers = SignalReceived;
            if (handlers == null) return;
            foreach (Action<LiberaFxGameIoEvent> handler in handlers.GetInvocationList()) Call(handler, item);
        }

        private static void Call(Action<LiberaFxGameIoEvent> handler, LiberaFxGameIoEvent item)
        {
            try { handler(item); }
            catch (Exception error) { Debug.LogException(error, handler.Target as UnityEngine.Object); }
        }

        internal static NativeResult GetEventProperty(ulong globals, NativeGlobalSignal signal, string name, out double[] values)
        {
            values = null;
            if (name == null) return NativeResult.InvalidArgument;
            var numbers = stackalloc double[16];
            uint width;
            NativeResult result;
            fixed (byte* text = LiberaFxPackageNames.Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                result = NativeGlobals.libera_global_io_signal_property(globals, ref signal, text, numbers, out width);
            if (result != NativeResult.Ok) return result;
            values = new double[Math.Min(width, 16u)];
            for (var index = 0; index < values.Length; ++index) values[index] = numbers[index];
            return result;
        }

        internal static CoordinateBasis Basis => hasBasis ? effectBasis : CoordinateBasis.Unity;
    }
}
