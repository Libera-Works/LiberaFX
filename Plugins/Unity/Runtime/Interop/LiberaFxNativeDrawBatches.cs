using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>One handle and the memory of its members. Main thread. What a call returns is good until the next one.</summary>
    internal sealed unsafe class NativeDrawBatches
    {
        IntPtr handle, members, needed;
        int capacity;

        ~NativeDrawBatches()
        {
            if (handle != IntPtr.Zero) LiberaNative.libera_draw_batches_destroy(handle);
            Marshal.FreeHGlobal(members);
            Marshal.FreeHGlobal(needed);
        }

        internal NativeDrawBatchMember* Members(int count)
        {
            if (count > capacity)
            {
                Marshal.FreeHGlobal(members);
                Marshal.FreeHGlobal(needed);
                members = needed = IntPtr.Zero;
                capacity = 0;
                var size = Mathf.NextPowerOfTwo(Math.Max(64, count));
                members = Marshal.AllocHGlobal(size * sizeof(NativeDrawBatchMember));
                needed = Marshal.AllocHGlobal(size);
                capacity = size;
            }
            return (NativeDrawBatchMember*)members;
        }

        NativeDrawBatchInput Input(int count, uint flags)
        {
            if (handle == IntPtr.Zero) NativeInstance.Check(LiberaNative.libera_draw_batches_create(out handle));
            return new NativeDrawBatchInput { structSize = (uint)sizeof(NativeDrawBatchInput), memberSize = (uint)sizeof(NativeDrawBatchMember),
                members = (NativeDrawBatchMember*)members, memberCount = (uint)count, flags = flags };
        }

        /// <summary>A byte for each member: 1 when its material has to be filled in.</summary>
        internal byte* NeedMaterial(int count)
        {
            var input = Input(count, 0);
            NativeInstance.Check(LiberaNative.libera_draw_batches_need_material(handle, &input, (byte*)needed, out _));
            return (byte*)needed;
        }

        /// <summary>Whether a draw that begins leaves its first picture to a batch already.</summary>
        internal bool JoinsAtOnce(ulong chain)
        {
            Input(0, 0);
            NativeInstance.Check(LiberaNative.libera_draw_batches_joins_at_once(handle, chain, out var joins));
            return joins != 0;
        }

        internal NativeDrawBatchOutput Group(int count, uint flags)
        {
            var input = Input(count, flags);
            var output = new NativeDrawBatchOutput { structSize = (uint)sizeof(NativeDrawBatchOutput) };
            NativeInstance.Check(LiberaNative.libera_draw_batches_group(handle, &input, ref output));
            return output;
        }

        internal void Failed(ulong id) => NativeInstance.Check(LiberaNative.libera_draw_batches_failed(handle, id));

        internal void Clear()
        {
            if (handle != IntPtr.Zero) NativeInstance.Check(LiberaNative.libera_draw_batches_clear(handle));
        }
    }
}
