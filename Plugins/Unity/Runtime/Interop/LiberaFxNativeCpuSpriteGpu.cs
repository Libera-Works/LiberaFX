using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // #151 fix 2b liberafx/LbInteropCpuSpriteGpu.h: a CPU sprite's GPU program, the particle packing for upload and the
    // Auto bounds helpers (docs/design/cpu-particle-speed.md, "Fix 2b" and "Bounds"). Results are LiberaResult codes.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeDrawCpuSpriteGpu
    {
        public uint structSize, hasProgram, stride, instructions, registers;
        public fixed int slots[6];
        public uint customStride, inputCount, positionSource, sizeSource;
        public fixed double sizeConstant[2];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeCpuSpriteGpuInput
    {
        public uint source, index, offset, width;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeCpuSpriteGpuBox
    {
        public fixed double min[3];
        public fixed double max[3];
        public uint valid, reserved;
    }

    internal static unsafe class NativeCpuSpriteGpu
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const int ParticleWords = 20;
        internal const uint PositionNone = 0, PositionParticle = 1, PositionDrawnParticle = 2;
        internal const uint SizeNone = 0, SizeParticle = 1, SizeConstant = 2;
        internal const uint DrawStringGpuRenderFallback = 4, DrawStringBoundsFallback = 5;
        internal const uint ListPacket = 10, ListInputs = 11;

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_cpu_sprite_gpu(IntPtr description, uint draw,
            ref NativeDrawCpuSpriteGpu info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_cpu_sprite_gpu_pack(NativeCpuSpriteGpuInput* inputs, uint inputCount, uint customStride,
            NativeRenderParticle* particles, ulong count, double* custom, uint customSlots, uint* particleWords, float* customWords,
            float* randoms);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_cpu_sprite_gpu_position_box(NativeRenderParticle* particles, ulong count, double* rows,
            out NativeCpuSpriteGpuBox box);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_cpu_sprite_gpu_reach(float* instances, ulong count, double* meshCentre,
            double* meshExtent, ref NativeCpuSpriteGpuBox positions, out double reach);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_cpu_sprite_gpu_size_reach(uint sizeSource, double* sizeConstant,
            NativeRenderParticle* particles, ulong count, double sizeScale, double lengthScale, out double reach);

        internal static void Require(int result, string call)
        {
            if (result != 0) throw new InvalidOperationException(call + " failed: " + result);
        }
    }
}
