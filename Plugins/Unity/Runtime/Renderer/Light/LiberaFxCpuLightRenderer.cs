using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // LiberaLight (liberafx/renderer/Light.h).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeLight
    {
        public fixed double position[3];
        public fixed float color[3];
        public float radius;
        public ulong particle;
        public uint slot, reserved;
    }

    // LiberaRendererView (liberafx/renderer/Project.h).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeRendererView
    {
        public uint structSize, reserved;
        public double* camera, projection, owner;
    }

    internal static unsafe class NativeLights
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_lights_create(IntPtr description, uint draw, out IntPtr lights);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_lights_destroy(IntPtr lights);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_lights_update_all(IntPtr lights, ulong host, NativeAdapterScope* scope,
            NativeRendererView* view, out NativeLight* items, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_lights_update(IntPtr lights, ulong host, NativeAdapterScope* scope,
            NativeRendererView* view, out NativeLight* items, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_lights_clear(IntPtr lights);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_fake_light_step(double resolution, uint width, uint height, uint previous);

        static NativeLights()
        {
            if (sizeof(NativeLight) != 56 || IntPtr.Size == 8 && sizeof(NativeRendererView) != 32 || sizeof(NativeAdapterScope) != 32)
                throw new InvalidOperationException("The light structs are not the C layout.");
        }
    }

    // #150 a Light Renderer (docs/site/light-renderer.md): Core decides which particles are lights and how strong; the fake lights
    // of all cards are added up per camera (LiberaFxFakeLights), and engine lights are point lights of the scene (LiberaFxEngineLights).
    // Where the graphics card cannot draw fake lights, a fake light is an engine light.
    internal sealed unsafe class LiberaFxCpuLightRenderer : IDisposable
    {
        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly Transform parent;
        private readonly LiberaFxFakeLights.Set set; // null: the card asks for engine lights
        private readonly LiberaFxEngineLights engine;
        private readonly float unitsPerMetre;
        private static bool standInNamed;
        private readonly double[] camera = new double[16], projection = new double[4];
        private IntPtr lights;

        internal LiberaFxCpuLightRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition, float metresPerUnit)
        {
            this.parent = parent;
            this.definition = definition;
            using (var description = NativeRenderDescription.Describe(definition.lightConfiguration, true))
                NativeInstance.Check(NativeLights.libera_lights_create(description.Handle, definition.lightDraw, out lights));
            unitsPerMetre = 1f / metresPerUnit;
            engine = new LiberaFxEngineLights(parent, definition.nodeId);
            if (!definition.engineLights) set = LiberaFxFakeLights.Add(parent, definition.sort, unitsPerMetre);
        }

        internal int ActiveLights => (set?.count ?? 0) + engine.Count;
        internal LiberaFxEngineLights Engine => engine;

        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (lights == IntPtr.Zero || !parent) throw new ObjectDisposedException(nameof(LiberaFxCpuLightRenderer));
            if (set != null) set.count = 0;
            // One list for every camera, made while some camera's band draws it (docs/design/light-renderer.md section 4).
            if (!LiberaFxLodViews.DrawnAnywhere(definition.sort, parent))
            {
                NativeLights.libera_lights_clear(lights);
                engine.Show(null, 0, unitsPerMetre);
                return;
            }
            var fake = set != null && LiberaFxFakeLights.Available;
            if (set != null && !fake && !standInNamed)
            {
                standInNamed = true;
                Debug.LogWarning("LIBERA FX: this graphics card cannot draw fake lights: they are engine lights here, as many as the card's Engine lights at once.");
            }
            var scope = new NativeAdapterScope { kind = containerId == null ? 0u : 1u, instance = containerId == null ? 0 : instanceId };
            for (var index = 0; containerId != null && index < 16; ++index) scope.container[index] = containerId[index];
            var view = new NativeRendererView { structSize = (uint)sizeof(NativeRendererView) };
            var seen = false;
            if (definition.viewDependent != 0)
            {
                LiberaFxLodViews.WarnDecalCameras(definition.viewDependent, definition.sort, parent); // #285: one camera, as a decal
                var from = LiberaFxRenderViewFilter.CameraFor(definition.sort.renderView, Camera.main);
                seen = from && LiberaGpuParticleRuntime.HostProjection(from, projection);
                if (seen)
                {
                    var matrix = Matrix4x4.TRS(from.transform.position, from.transform.rotation, Vector3.one);
                    for (var lane = 0; lane < 16; ++lane) camera[lane] = matrix[lane / 4, lane % 4];
                }
            }
            NativeLight* items;
            uint count;
            fixed (double* place = camera, shape = projection)
            {
                view.camera = place;
                view.projection = shape;
                var result = fake
                    ? NativeLights.libera_lights_update_all(lights, host.RuntimeHandle, &scope, seen ? &view : null, out items, out count)
                    : NativeLights.libera_lights_update(lights, host.RuntimeHandle, &scope, seen ? &view : null, out items, out count);
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("Could not read the lights of " + definition.nodeId + ": " + result);
            }
            engine.Show(items, fake ? 0 : (int)count, unitsPerMetre);
            if (!fake) return;
            LiberaFxReusedArrays.Grow(ref set.lights, (int)count);
            for (var index = 0; index < count; ++index)
            {
                ref var light = ref items[index];
                set.lights[index] = new LiberaFxFakeLights.Light
                {
                    position = new Vector3((float)light.position[0], (float)light.position[1], (float)light.position[2]),
                    color = new Vector3(light.color[0], light.color[1], light.color[2]), radius = light.radius
                };
            }
            set.count = (int)count;
        }

        public void Dispose()
        {
            if (lights == IntPtr.Zero) return;
            if (set != null) LiberaFxFakeLights.Remove(set);
            engine.Dispose();
            NativeLights.libera_lights_destroy(lights);
            lights = IntPtr.Zero;
        }
    }
}
