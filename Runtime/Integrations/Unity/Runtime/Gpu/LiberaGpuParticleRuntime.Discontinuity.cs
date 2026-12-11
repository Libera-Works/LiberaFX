using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #128 Owner Discontinuity on GPU particles (docs/design/camera-views.md "Owner discontinuity"): the GPU Particle's
    // discontinuity inputs reach Spawn and Update as uniforms 24-31, read from the EffectValues buffer of
    // Resources/LiberaGpuParticle.compute. Six float4 rows: 0 = (Happened, Kind, Distance, 0), 1 = (Offset, 0),
    // 2-5 = the Delta Matrix rows. The render scope uploads them every frame from the render configuration's
    // gpuDiscontinuity rows (LiberaFxRenderScope); without a binding they stay zero / identity.
    public sealed partial class LiberaGpuParticleRuntime
    {
        internal const int EffectValueRowCount = 6;
        static readonly int EffectValuesId = Shader.PropertyToID("_EffectValues");
        static readonly Vector4[] DefaultEffectValues =
        {
            Vector4.zero, Vector4.zero,
            new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, 1, 0), new Vector4(0, 0, 0, 1)
        };
        ComputeBuffer effectValues;
        readonly Vector4[] effectValueRows = new Vector4[EffectValueRowCount];
        bool effectValuesDirty;

        /// <summary>The six EffectValues rows the next Spawn / Update dispatches read (finite values).</summary>
        internal void SetDiscontinuityValues(Vector4[] rows)
        {
            RejectSelectedMutation();
            if (rows == null || rows.Length != EffectValueRowCount)
                throw new ArgumentException("GPU Owner Discontinuity needs six rows.");
            foreach (var row in rows)
                for (var lane = 0; lane < 4; ++lane)
                    if (float.IsNaN(row[lane]) || float.IsInfinity(row[lane]))
                        throw new ArgumentException("GPU Owner Discontinuity values must be finite.");
            resources?.InvalidateScope();
            for (var row = 0; row < EffectValueRowCount; ++row)
                if (effectValueRows[row] != rows[row])
                {
                    effectValueRows[row] = rows[row];
                    effectValuesDirty = true;
                }
        }

        void AdoptEffectValues(ComputeBuffer buffer)
        {
            effectValues = buffer;
            Array.Copy(DefaultEffectValues, effectValueRows, EffectValueRowCount);
            effectValuesDirty = false;
            simulate.SetBuffer(simulateKernel, EffectValuesId, effectValues);
        }

        // Before every Spawn / Update dispatch: the rows of this frame, bound to the simulation kernel.
        void BindEffectValues()
        {
            if (effectValues == null) return;
            if (effectValuesDirty)
            {
                effectValues.SetData(effectValueRows);
                effectValuesDirty = false;
            }
            simulate.SetBuffer(simulateKernel, EffectValuesId, effectValues);
        }

        void ReleaseEffectValues()
        {
            effectValues?.Release();
            effectValues = null;
        }
    }
}
