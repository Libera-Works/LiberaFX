using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>The camera of a draw that is made once for every camera, as Core's frames take it: lights and a project's renderer.</summary>
    internal sealed class LiberaFxHostView
    {
        internal readonly double[] matrix = new double[16], projection = new double[4];

        /// <summary>False: the draw does not read the camera, or there is none.</summary>
        internal bool Read(LiberaFxPreparedCpuParticleRenderer definition, Transform parent)
        {
            if (definition.viewDependent == 0) return false;
            LiberaFxLodViews.WarnDecalCameras(definition.viewDependent, definition.sort, parent); // #285: one camera, as a decal
            var from = LiberaFxRenderViewFilter.EffectCamera(definition.sort.renderView, parent, definition.viewDependent, once: true);
            if (!from || !LiberaGpuParticleRuntime.HostProjection(from, projection)) return false;
            var place = Matrix4x4.TRS(from.transform.position, from.transform.rotation, Vector3.one);
            for (var lane = 0; lane < 16; ++lane) matrix[lane] = place[lane / 4, lane % 4];
            return true;
        }
    }
}
