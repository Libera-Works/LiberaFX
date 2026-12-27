using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #574 liberafx/GpuWork.h: Core's GPU work of a frame as one list (docs/design/shared-plugin-code.md).
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkResource
    {
        public uint external, stride, count, module, slot, dataOffset, dataSize, clear, owner, kind;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuWorkDispatch
    {
        public uint module, kernel, stage, step, bindings, constants, constantsSize, groupsX, groupsY, groupsZ, indirect, indirectOffset;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkList
    {
        public uint structSize, resourceCount, bindingCount, dispatchCount;
        public ulong dataSize;
        public NativeGpuWorkResource* resources;
        public uint* bindings;
        public NativeGpuWorkDispatch* dispatches;
        public byte* data;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkSort
    {
        public uint structSize, owner, particles, outputs, count, particleBase, particleLayout, outputStride, positionSlot, mode, method, resolution,
            hasBox;
        public fixed float view[16];
        public uint order;
        public fixed double boxCentre[3];
        public fixed double boxExtent[3];
        public IntPtr plan; // tests only

        /// <summary>Camera to effect space: columns Right, Up, Forward, Position.</summary>
        internal void SetView(in Matrix4x4 value)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) view[row * 4 + column] = value[row, column];
        }

        /// <summary>The renderer's Fixed bounds, which Cells and Buckets need.</summary>
        internal void SetBox(double[] centre, double[] extent)
        {
            hasBox = 1;
            for (var axis = 0; axis < 3; ++axis)
            {
                boxCentre[axis] = centre[axis];
                boxExtent[axis] = extent[axis];
            }
        }
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGpuWorkInputs
    {
        public uint structSize, sortCount;
        public NativeGpuWorkSort* sorts;
    }

    internal static unsafe class NativeGpuWork
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const uint Unbound = 0xffffffff;

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_create(out ulong work);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_release(ulong work);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_work_make(ulong work, NativeGpuWorkInputs* inputs, NativeGpuWorkList* list);

        internal static void ValidateLayout()
        {
            if (sizeof(NativeGpuWorkResource) != 40 || sizeof(NativeGpuWorkDispatch) != 48 || sizeof(NativeGpuWorkList) != 56 ||
                sizeof(NativeGpuWorkSort) != 176 || sizeof(NativeGpuWorkInputs) != 16)
                throw new InvalidOperationException("The layout of the GPU work lists differs from liberafx/GpuWork.h.");
        }
    }
}
