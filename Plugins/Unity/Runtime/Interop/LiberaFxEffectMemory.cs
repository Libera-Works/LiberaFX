using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    /// <summary>What a scope holds of its effect's graphics memory beside its GPU systems: Core has the one sum and its limit. Without a host nothing counts.</summary>
    internal sealed unsafe class LiberaEffectMemoryShares : IDisposable
    {
        readonly System.Collections.Generic.List<IntPtr> shares = new System.Collections.Generic.List<IntPtr>();
        NativeInstance.NativeSpawnableHostBase host;
        readonly byte[] effect;

        internal LiberaEffectMemoryShares(NativeInstance.NativeSpawnableHostBase host, UnityEngine.Object effect)
        {
            this.host = host;
            this.effect = NameOf(effect);
        }

        /// <summary>#388: after Dispose, for the next play of what had them.</summary>
        internal void UseFor(NativeInstance.NativeSpawnableHostBase next) => host = next;

        /// <summary>UTF-8 with its NUL, for Core's messages.</summary>
        internal static byte[] NameOf(UnityEngine.Object effect) => System.Text.Encoding.UTF8.GetBytes(effect ? effect.name + "\0" : "\0");

        /// <summary>resource: the number of something that other scopes may show too; it counts once.</summary>
        internal void Take(long bytes, ulong resource)
        {
            if (host == null) return;
            var message = stackalloc byte[1024];
            fixed (byte* name = effect) Keep(LiberaNative.libera_effect_memory_take(host.RuntimeHandle, (ulong)bytes, resource, name, out var share, message, 1024), share, message);
        }

        internal void TakeFluid(NativeGpuPayload payload, uint kind, uint index)
        {
            if (host == null) return;
            var message = stackalloc byte[1024];
            fixed (byte* name = effect) Keep(LiberaNative.libera_effect_memory_take_fluid(host.RuntimeHandle, payload.Handle, kind, index, name, out var share, message, 1024), share, message);
        }

        /// <summary>A fluid does not run: the cap of the fluid pool refused its grids (#123). Core counts and says it. counted: it was the last one that was taken here.</summary>
        internal void LeftOut(LiberaFluidGridDroppedException fluid, bool counted)
        {
            if (host == null) return;
            var depth = fluid.key.kind == LiberaFluidGridKind.Fluid3D ? (uint)fluid.key.depth : 0u;
            LiberaNative.libera_spawnable_host_fluid_left_out(host.RuntimeHandle, (uint)fluid.key.width, (uint)fluid.key.height, depth, (ulong)fluid.cap);
            if (!counted) return;
            LiberaNative.libera_effect_memory_release(shares[shares.Count - 1]);
            shares.RemoveAt(shares.Count - 1);
        }

        /// <summary>#622: a fluid waited for room on the graphics card. Core says it once.</summary>
        internal void HeldBack(LiberaFluidGridKey fluid)
        {
            if (host == null) return;
            var depth = fluid.kind == LiberaFluidGridKind.Fluid3D ? (uint)fluid.depth : 0u;
            LiberaNative.libera_spawnable_host_fluid_held_back(host.RuntimeHandle, (uint)fluid.width, (uint)fluid.height, depth);
        }

        /// <summary>For CPU particles, whose buffers on the card grow as they play: no more than one effect may hold.</summary>
        internal static void RequireRoom(ulong bytes)
        {
            var message = stackalloc byte[1024];
            NativeDescriptions.Require(LiberaNative.libera_effect_memory_refusal(null, 0, 0, bytes, message, 1024, out var length), "libera_effect_memory_refusal");
            if (length != 0) throw new InvalidOperationException(NativeDescriptions.Message(message));
        }

        void Keep(NativeResult result, IntPtr share, byte* message)
        {
            if (result == NativeResult.Ok) { shares.Add(share); return; }
            var why = NativeDescriptions.Message(message);
            throw new InvalidOperationException(why.Length != 0 ? why : "The graphics memory of the effect: " + result);
        }

        public void Dispose()
        {
            foreach (var share in shares) LiberaNative.libera_effect_memory_release(share);
            shares.Clear();
        }
    }
}
