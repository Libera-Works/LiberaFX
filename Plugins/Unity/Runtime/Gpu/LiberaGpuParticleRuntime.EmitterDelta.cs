using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #182 the GPU Emitter Delta Matrix (uniforms 7-10) and Emitter Delta Position (uniform 11): the change of the
    // Emitter Matrix since the previous simulation step, as the CPU Emitter Input computes it. They reach Spawn and
    // Update through _FieldMappings rows 22-26 (LiberaGpuEmitterDeltaRow() in GpuParticle.lsl), after the Owner
    // Discontinuity rows. The C++ engines use Core/include/liberafx/engine/Gpu/LbGpuEmitterDelta.h, the same math.
    public sealed partial class LiberaGpuParticleRuntime
    {
        internal const int EmitterDeltaRow = DiscontinuityRow + EffectValueRowCount;
        internal const int EmitterDeltaRowCount = 5;
        static readonly Vector4[] DefaultEmitterDelta =
        {
            new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, 1, 0), new Vector4(0, 0, 0, 1), Vector4.zero
        };
        // #437: how the next step's births are spread along the way of the Emitter Matrix (LiberaGpuBirthRow() in
        // GpuParticle.lsl; libera_spawnable_host_gpu_birth_spread gives the rows). All zero: they are not.
        internal const int BirthRow = EmitterDeltaRow + EmitterDeltaRowCount;
        internal const int BirthRowCount = 8;
        readonly Vector4[] birthRows = new Vector4[BirthRowCount];

        internal unsafe void SetBirthSpread(float* rows)
        {
            for (var row = 0; row < BirthRowCount; ++row)
            {
                var next = new Vector4(rows[row * 4], rows[row * 4 + 1], rows[row * 4 + 2], rows[row * 4 + 3]);
                if (birthRows[row].Equals(next)) continue;
                RejectSelectedMutation();
                resources?.InvalidateScope();
                birthRows[row] = next;
                effectValuesDirty = true;
            }
        }

        readonly Vector4[] emitterDeltaRows = (Vector4[])DefaultEmitterDelta.Clone();
        // Scratch of each step (no allocation per step: LiberaGpuVerification checks a steady step allocates nothing).
        readonly Vector4[] emitterDeltaNext = new Vector4[EmitterDeltaRowCount];
        readonly double[] emitterDeltaInverse = new double[16];

        /// <summary>This step's delta rows: delta = current x previous^-1 and the translation change; identity and
        /// zero on the first step after a (re)start or when the previous matrix cannot be inverted.</summary>
        internal static void EmitterDelta(Matrix4x4 previous, bool hasPrevious, Matrix4x4 current, Vector4[] rows, double[] inverse)
        {
            Array.Copy(DefaultEmitterDelta, rows, EmitterDeltaRowCount);
            if (!hasPrevious) return;
            if (InvertAffine(previous, inverse))
            {
                for (var r = 0; r < 4; ++r)
                {
                    var row = new Vector4();
                    for (var c = 0; c < 4; ++c)
                    {
                        var sum = 0.0;
                        for (var k = 0; k < 4; ++k) sum += (double)current[r, k] * inverse[k * 4 + c];
                        row[c] = double.IsNaN(sum) || double.IsInfinity(sum) ? DefaultEmitterDelta[r][c] : (float)sum;
                    }
                    rows[r] = row;
                }
            }
            rows[4] = new Vector4((float)((double)current.m03 - previous.m03), (float)((double)current.m13 - previous.m13),
                (float)((double)current.m23 - previous.m23), 0);
        }

        // inverse: 16 doubles, row-major, written when the matrix is invertible.
        static bool InvertAffine(Matrix4x4 m, double[] inverse)
        {
            double A(int r, int c) => m[r, c];
            var c00 = A(1, 1) * A(2, 2) - A(1, 2) * A(2, 1);
            var c01 = A(1, 2) * A(2, 0) - A(1, 0) * A(2, 2);
            var c02 = A(1, 0) * A(2, 1) - A(1, 1) * A(2, 0);
            var det = A(0, 0) * c00 + A(0, 1) * c01 + A(0, 2) * c02;
            var scale = 0.0;
            for (var r = 0; r < 3; ++r)
                for (var c = 0; c < 3; ++c) scale = Math.Max(scale, Math.Abs(A(r, c)));
            if (double.IsNaN(det) || double.IsInfinity(det) || scale == 0 || Math.Abs(det) <= 1e-12 * scale * scale * scale) return false;
            var inv = 1.0 / det;
            // The inverse of the linear 3x3, row by row, then the translated column.
            double L(int index)
            {
                switch (index)
                {
                    case 0: return c00 * inv;
                    case 1: return (A(0, 2) * A(2, 1) - A(0, 1) * A(2, 2)) * inv;
                    case 2: return (A(0, 1) * A(1, 2) - A(0, 2) * A(1, 1)) * inv;
                    case 3: return c01 * inv;
                    case 4: return (A(0, 0) * A(2, 2) - A(0, 2) * A(2, 0)) * inv;
                    case 5: return (A(0, 2) * A(1, 0) - A(0, 0) * A(1, 2)) * inv;
                    case 6: return c02 * inv;
                    case 7: return (A(0, 1) * A(2, 0) - A(0, 0) * A(2, 1)) * inv;
                    default: return (A(0, 0) * A(1, 1) - A(0, 1) * A(1, 0)) * inv;
                }
            }
            for (var r = 0; r < 3; ++r)
            {
                var translated = 0.0;
                for (var c = 0; c < 3; ++c)
                {
                    var value = L(r * 3 + c);
                    inverse[r * 4 + c] = value;
                    translated -= value * A(c, 3);
                }
                inverse[r * 4 + 3] = translated;
            }
            inverse[12] = inverse[13] = inverse[14] = 0;
            inverse[15] = 1;
            return true;
        }

        // Advances the delta rows to emitterTransform before a simulation step (StepInternal).
        void AdvanceEmitterDelta()
        {
            var next = emitterDeltaNext;
            EmitterDelta(prevEmitterTransform, hasPrevEmitterTransform, emitterTransform, next, emitterDeltaInverse);
            for (var row = 0; row < EmitterDeltaRowCount; ++row)
                if (emitterDeltaRows[row] != next[row])
                {
                    emitterDeltaRows[row] = next[row];
                    effectValuesDirty = true;
                }
        }

        void ResetEmitterDelta()
        {
            Array.Copy(DefaultEmitterDelta, emitterDeltaRows, EmitterDeltaRowCount);
            prevEmitterTransform = Matrix4x4.identity;
            hasPrevEmitterTransform = false;
        }
    }
}
