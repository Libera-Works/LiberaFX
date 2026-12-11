using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // #139 liberafx/LbInteropParticleSprite.h: the Sprite editor timeline, validated and sampled by Core. Kept apart from
    // LiberaFxNativeTypes.cs so the editor's tests can compile it on its own. Results are LiberaResult codes (0 = Ok).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeParticleSpriteSample
    {
        public uint structSize, cell;
        public fixed double uv[4];
        public double x, y, rotation, scaleX, scaleY;
        public fixed double nextUv[4];
        public double blend, framePosition, frameCount, phase;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeParticleSpriteAnimationInfo
    {
        public uint structSize, partCount, gpuCompatible, reserved;
    }

    internal static unsafe class NativeParticleSprite
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const int Ok = 0, InvalidArgument = 1;
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_particle_sprite_animation_create(double* values, ulong valueCount, uint partCount, out IntPtr animation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_particle_sprite_animation_destroy(IntPtr animation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_particle_sprite_animation_info(IntPtr animation, ref NativeParticleSpriteAnimationInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_particle_sprite_animation_texture_matches(IntPtr animation, uint width, uint height, out uint matches);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_particle_sprite_animation_sample(IntPtr animation, uint part, double age, uint frameBlend, ref NativeParticleSpriteSample sample);
    }
}
