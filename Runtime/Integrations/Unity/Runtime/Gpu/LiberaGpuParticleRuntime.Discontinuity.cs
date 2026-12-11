using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #128 Owner Discontinuity on GPU particles (docs/design/camera-views.md "Owner discontinuity"): the GPU Particle's
    // discontinuity inputs reach Spawn and Update as uniforms 24-31, read from the _FieldMappings buffer of
    // Resources/LiberaGpuParticle.compute at rows 256-261, after the 4 x 64 field rows (no buffer of their own: the
    // D3D11 Simulate kernel already uses 8 UAVs). Six float4 rows: 0 = (Happened, Kind, Distance, 0), 1 = (Offset, 0),
    // 2-5 = the Delta Matrix rows. The render scope sets them every frame from the render configuration's
    // gpuDiscontinuity rows (LiberaFxRenderScope); without a binding they stay zero / identity.
    public sealed partial class LiberaGpuParticleRuntime
    {
        internal const int EffectValueRowCount = 6;
        // The first discontinuity row in _FieldMappings (LiberaGpuDiscontinuityRow() in GpuParticle.lsl).
        internal const int DiscontinuityRow = 256;
        internal const int FieldMappingRowCount = DiscontinuityRow + EffectValueRowCount;
        static readonly Vector4[] DefaultEffectValues =
        {
            Vector4.zero, Vector4.zero,
            new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, 1, 0), new Vector4(0, 0, 0, 1)
        };
        readonly Vector4[] effectValueRows = new Vector4[EffectValueRowCount];
        bool effectValuesDirty;

        /// <summary>The six Owner Discontinuity rows the next Spawn / Update dispatches read (finite values).</summary>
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

        // A zeroed _FieldMappings with the default (no discontinuity) rows at DiscontinuityRow.
        internal static Vector4[] NewFieldMappings()
        {
            var rows = new Vector4[FieldMappingRowCount];
            Array.Copy(DefaultEffectValues, 0, rows, DiscontinuityRow, EffectValueRowCount);
            return rows;
        }

        // A new program's stand-in starts with the default rows (NewFieldMappings).
        void ResetEffectValues()
        {
            Array.Copy(DefaultEffectValues, effectValueRows, EffectValueRowCount);
            effectValuesDirty = false;
        }
    }
}
