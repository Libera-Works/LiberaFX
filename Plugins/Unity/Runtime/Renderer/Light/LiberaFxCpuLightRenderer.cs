using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #150 a Light Renderer (docs/site/light-renderer.md): Core decides which particles are lights, how strong and of which kind; the fake lights
    // of all cards are added up per camera (LiberaFxFakeLights), and engine lights are point lights of the scene (LiberaFxEngineLights).
    internal sealed unsafe class LiberaFxCpuLightRenderer : IDisposable
    {
        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly Transform parent;
        private readonly LiberaFxFakeLights.Set set; // null: the card asks for engine lights
        private readonly LiberaFxEngineLights engine;
        private readonly float unitsPerMetre;
        private readonly LiberaFxHostView camera = new LiberaFxHostView();
        private LiberaFxLightCard card;

        internal LiberaFxCpuLightRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition, float metresPerUnit)
        {
            this.parent = parent;
            this.definition = definition;
            card = new LiberaFxLightCard(definition, parent);
            unitsPerMetre = 1f / metresPerUnit;
            engine = new LiberaFxEngineLights(parent, definition.nodeId);
            if (!definition.engineLights) set = LiberaFxFakeLights.Add(parent, definition.sort, unitsPerMetre);
        }

        internal LiberaFxEngineLights Engine => engine;

        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (card == null || !parent) throw new ObjectDisposedException(nameof(LiberaFxCpuLightRenderer));
            // One list for every camera, made while some camera's band draws it (docs/design/light-renderer.md section 4).
            var visible = LiberaFxLodViews.DrawnAnywhere(definition.sort, parent);
            var scope = NativeRibbonAdapter.Scope(containerId == null, containerId, instanceId);
            var view = new NativeRendererView { structSize = (uint)sizeof(NativeRendererView) };
            var seen = visible && camera.Read(definition, parent);
            NativeLightCardOutput output;
            fixed (double* place = camera.matrix, shape = camera.projection)
            {
                view.camera = place;
                view.projection = shape;
                output = card.Update(LiberaFxLightCard.World(parent.gameObject), visible, LiberaFxFakeLights.Available, unitsPerMetre, host.RuntimeHandle, &scope, seen ? &view : null);
            }
            var count = (int)output.count;
            engine.Show(output.lights, (LightMode)output.mode == LightMode.Engine ? count : 0);
            if (set == null) return;
            set.count = (LightMode)output.mode == LightMode.Fake ? count : 0;
            LiberaFxReusedArrays.Grow(ref set.lights, set.count);
            for (var index = 0; index < set.count; ++index) set.lights[index] = output.lights[index];
        }

        public void Dispose()
        {
            if (card == null) return;
            if (set != null) LiberaFxFakeLights.Remove(set);
            engine.Dispose();
            card.Dispose();
            card = null;
        }
    }
}
