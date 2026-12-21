using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // #201 Shared Point Sets and #203 stage C dangling reads (liberafx/LbInterop.h), on the shared effect world.
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeSharedPointStats
    {
        public uint structSize;
        public uint explicitSchema;
        public ulong publishers, points, rejectedPublishers, droppedPoints, missingAttributes, readers;
    }

    internal static unsafe class SharedPointsNative
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_set_shared_points(ulong world, ulong publisher, byte* name,
            double* positions, ulong* ids, uint count, IntPtr* attributeNames, uint attributeCount, float* values,
            ref CoordinateBasis basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_remove_shared_point_publisher(ulong world, ulong publisher);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_shared_point_stats(ulong world, byte* name, ref NativeSharedPointStats stats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_dangling_shared_reads(ulong world, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_dangling_shared_read(ulong world, uint index, byte* name,
            uint capacity, out uint length);
    }
}
