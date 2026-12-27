using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>#574 step 8: which draws of many effects are one, and in which order (liberafx/renderer/DrawBatches.h).</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeDrawBatchMember
    {
        internal ulong draw, serial, chain, material, view, shape, owner;
        internal int order, group, priority;
        internal uint variant, flags, reserved0;
        internal fixed float basis[9];
        internal fixed float projection[4];
        internal uint reserved1;
        internal double unitsPerMetre;
        internal fixed double origin[3];
        internal fixed double anchor[3];
        internal fixed double camera[3];
        internal fixed double boxMin[3];
        internal fixed double boxMax[3];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeDrawBatchInput
    {
        internal uint structSize, memberSize;
        internal NativeDrawBatchMember* members;
        internal uint memberCount, flags;
        internal ulong reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeDrawBatch
    {
        internal ulong id;
        internal uint first, count, flags, reserved;
        internal fixed double anchor[3];
        internal fixed double boxMin[3];
        internal fixed double boxMax[3];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeDrawBatchOutput
    {
        internal uint structSize, batchSize;
        internal NativeDrawBatch* batches;
        internal uint* order;
        internal double* offsets;
        internal byte* lone;
        internal ulong* released;
        internal ulong* hidden;
        internal uint batchCount, orderCount, releasedCount, hiddenCount;
    }

    /// <summary>One handle and the memory of its members. Main thread. What a call returns is good until the next one.</summary>
    internal sealed unsafe class NativeDrawBatches
    {
#if UNITY_IOS && !UNITY_EDITOR
        const string Library = "__Internal";
#else
        const string Library = "liberafx_native";
#endif
        internal const uint MemberDrew = 1, LoneDrawsItself = 1, BatchChanged = 1;

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_draw_batches_create(out IntPtr batches);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern void libera_draw_batches_destroy(IntPtr batches);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_draw_batches_need_material(IntPtr batches, NativeDrawBatchInput* input, byte* needed, uint* count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_draw_batches_group(IntPtr batches, NativeDrawBatchInput* input, NativeDrawBatchOutput* output);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_draw_batches_failed(IntPtr batches, ulong id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_draw_batches_clear(IntPtr batches);

        IntPtr handle, members, needed;
        int capacity;

        ~NativeDrawBatches()
        {
            if (handle != IntPtr.Zero) libera_draw_batches_destroy(handle);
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
            if (handle == IntPtr.Zero)
            {
                NativeDescriptions.ValidateLayout();
                NativeInstance.Check(libera_draw_batches_create(out handle));
            }
            return new NativeDrawBatchInput { structSize = (uint)sizeof(NativeDrawBatchInput), memberSize = (uint)sizeof(NativeDrawBatchMember),
                members = (NativeDrawBatchMember*)members, memberCount = (uint)count, flags = flags };
        }

        /// <summary>A byte for each member: 1 when its material has to be filled in.</summary>
        internal byte* NeedMaterial(int count)
        {
            var input = Input(count, 0);
            NativeInstance.Check(libera_draw_batches_need_material(handle, &input, (byte*)needed, null));
            return (byte*)needed;
        }

        internal NativeDrawBatchOutput Group(int count, uint flags)
        {
            var input = Input(count, flags);
            var output = new NativeDrawBatchOutput { structSize = (uint)sizeof(NativeDrawBatchOutput) };
            NativeInstance.Check(libera_draw_batches_group(handle, &input, &output));
            return output;
        }

        internal void Failed(ulong id) => NativeInstance.Check(libera_draw_batches_failed(handle, id));

        internal void Clear()
        {
            if (handle != IntPtr.Zero) NativeInstance.Check(libera_draw_batches_clear(handle));
        }
    }
}
