using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // liberafx/renderer/Light.h.
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeLight
    {
        public fixed double position[3];
        public fixed float color[3];
        public float radius;
        public ulong particle;
        public uint slot;
        public fixed float tint[3];
        public float strength;
        public uint reserved;
    }

    // LiberaRendererView (liberafx/renderer/Project.h).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeRendererView
    {
        public uint structSize, reserved;
        public double* camera, projection, owner;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeLightRows
    {
        public uint structSize, count, stride;
        public fixed uint slots[4];
        public uint reserved;
        public float* values;
        public fixed double toWorld[12];
        public double unitsPerMetre, time;
    }

    internal enum LightMode : uint { None, Fake, Engine }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeLightCardInput
    {
        public uint structSize, visible;
        public IntPtr noFake;
        public double unitsPerMetre;
        public NativeRendererView* view;
        public NativeLightRows* rows;
        public ulong ticket;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeLightCardOutput
    {
        public uint structSize;
        public LightMode mode;
        public NativeLight* lights;
        public uint count, reserved;
        public ulong ticket;
        public IntPtr notice;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeFakeLightView
    {
        public uint structSize, width, height, step;
        public fixed double scale[2], shift[2], depth[2];
        public double unitsPerMetre;
        public fixed uint first[2];
        public uint orthographic, flipped, engineNormals;
        public float pictureLight, clipUp;
        public uint reserved;
    }

    internal static unsafe class NativeLights
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_light_card_create(IntPtr description, uint draw, out IntPtr card);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_light_card_create_gpu(uint lightType, uint maximum, out IntPtr card);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_light_card_destroy(IntPtr card);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_light_card_update(IntPtr card, ulong host, NativeAdapterScope* scope,
            NativeLightCardInput* input, NativeLightCardOutput* output);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_fake_light_step(double resolution, uint width, uint height, uint previous);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_fake_light_rows(NativeLight* lights, uint count, double* toCamera, double unitsPerMetre, Vector4* rows, uint used, uint capacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_fake_light_room(uint cpuLights, ulong gpuParticles, out IntPtr notice);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_fake_light_constants(NativeFakeLightView* view, Vector4* constants);

        static NativeLights()
        {
            if (sizeof(NativeLight) != 72 || sizeof(NativeFakeLightView) != 104 || IntPtr.Size == 8 && sizeof(NativeRendererView) != 32 ||
                IntPtr.Size == 8 && sizeof(NativeLightRows) != 152 || IntPtr.Size == 8 && sizeof(NativeLightCardInput) != 48 ||
                IntPtr.Size == 8 && sizeof(NativeLightCardOutput) != 40 || sizeof(NativeAdapterScope) != 32)
                throw new InvalidOperationException("The light structs are not the C layout.");
        }
    }

    // #574 Core's side of one Light Renderer card, of CPU or GPU particles: fake lights, engine lights instead of them, or none.
    internal sealed unsafe class LiberaFxLightCard : IDisposable
    {
        static readonly IntPtr cannotDraw = Marshal.StringToHGlobalAnsi("this graphics card cannot draw them.");
        IntPtr card;

        internal LiberaFxLightCard(LiberaFxPreparedCpuParticleRenderer definition)
        {
            NativeInstance.Check(NativeLights.libera_light_card_create(definition.lightDescription.Handle, definition.lightDraw, out card));
            GC.KeepAlive(definition);
        }

        internal LiberaFxLightCard(bool engineLights, uint maximum) =>
            NativeInstance.Check(NativeLights.libera_light_card_create_gpu(engineLights ? 1u : 0u, maximum, out card));

        // The lights are valid until the next update. canFake: this graphics card can draw fake lights of this kind of particle.
        internal NativeLightCardOutput Update(bool visible, bool canFake, float unitsPerMetre, ulong host = 0, NativeAdapterScope* scope = null,
            NativeRendererView* view = null, NativeLightRows* rows = null, ulong ticket = 0)
        {
            if (card == IntPtr.Zero) throw new ObjectDisposedException(nameof(LiberaFxLightCard));
            var input = new NativeLightCardInput
            {
                structSize = (uint)sizeof(NativeLightCardInput), visible = visible ? 1u : 0u, noFake = canFake ? IntPtr.Zero : cannotDraw,
                unitsPerMetre = unitsPerMetre, view = view, rows = rows, ticket = ticket
            };
            var output = new NativeLightCardOutput { structSize = (uint)sizeof(NativeLightCardOutput) };
            NativeInstance.Check(NativeLights.libera_light_card_update(card, host, scope, &input, &output));
            if (output.notice != IntPtr.Zero) Debug.LogWarning(Marshal.PtrToStringAnsi(output.notice));
            return output;
        }

        public void Dispose()
        {
            if (card != IntPtr.Zero) NativeLights.libera_light_card_destroy(card);
            card = IntPtr.Zero;
        }
    }
}
