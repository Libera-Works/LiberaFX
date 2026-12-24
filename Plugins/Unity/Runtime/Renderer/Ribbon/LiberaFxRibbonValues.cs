using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // LiberaRibbonParticleValues (liberafx/Renderer.h).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeRibbonParticleValues
    {
        public uint structSize, rowCount, extraCount, vertexCount;
        public NativeCpuParticleMaterialValues* values;
        public float* extra;
        public float* vertexRows;
    }

    internal static unsafe class NativeRibbonValues
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const uint OwnStrip = 0xffffffffu; // LIBERA_RIBBON_OWN_STRIP
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_set_particle_values(IntPtr adapter, byte enabled);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_particle_values(IntPtr adapter, uint slot,
            ref NativeRibbonParticleValues values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_set_surface_normals(IntPtr adapter, byte enabled);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_surface_normals(IntPtr adapter, uint slot, out Vector3* normals,
            out uint vertexCount);
    }

    // #341 (docs/design/ribbon-materials.md): what LiberaProcedural.shader needs of a ribbon besides its strip
    // (Resources/LiberaRibbonValues.hlsl). A material that reads particle values gets the Keyword variant and a buffer of
    // value rows; its vertices then carry the segment's first row and the place along the segment in UV 1.
    internal static class LiberaFxRibbonValues
    {
        internal const string Keyword = "LIBERA_RIBBON_VALUES";
        internal static readonly int BufferId = Shader.PropertyToID("_LiberaRibbonValues"),
            LayoutId = Shader.PropertyToID("_LiberaRibbonLayout"), RepeatId = Shader.PropertyToID("_LiberaRibbonRepeat");

        /// <summary>The shared material of a ribbon with this Procedural Material.</summary>
        internal static Material Material(Shader shader, LiberaFxProceduralResource look) =>
            LiberaFxSharedMaterials.Procedural(shader, look, look.ParticleRows != 0 ? Keyword : null);

        /// <summary>1 where the U mapping repeats (LIBERA_RIBBON_UV_TILE, _TILE_WORLD): the material sees 0 to 1 in each.</summary>
        internal static float Repeat(uint uvMode) => uvMode == 1 || uvMode == 4 ? 1 : 0;

        /// <summary>Where the rows behind a GPU ribbon's points are (GpuTopology's ValueRows, 1 or 2).</summary>
        internal static Vector4 GpuLayout(uint pointCapacity, uint rows) => new Vector4(pointCapacity, rows, 1, rows - 1);
    }

    /// <summary>The value rows of a CPU ribbon: those of every view's strip, one after the other, in one buffer.</summary>
    internal sealed unsafe class LiberaFxRibbonValueTable : IDisposable
    {
        private const int Fixed = 6; // float4 of a NativeCpuParticleMaterialValues; the Custom floats past 16 follow
        private Vector4[] rows = new Vector4[16 * Fixed];
        private ComputeBuffer buffer;
        private int count, stride = Fixed;

        internal void Begin() => count = 0;

        /// <summary>Adds the strip's rows; returns the row its vertices' rows count from.</summary>
        internal int Add(in NativeRibbonParticleValues values)
        {
            stride = Fixed + ((int)values.extraCount + 3) / 4; // the same for every view
            var first = count;
            count += (int)values.rowCount;
            if (rows.Length < count * stride) Array.Resize(ref rows, Math.Max(count * stride, rows.Length * 2));
            fixed (Vector4* target = rows)
                for (var row = 0; row < values.rowCount; ++row)
                {
                    var to = target + (first + row) * stride;
                    *(NativeCpuParticleMaterialValues*)to = values.values[row];
                    var extra = (float*)(to + Fixed);
                    for (var lane = 0; lane < (stride - Fixed) * 4; ++lane)
                        extra[lane] = lane < values.extraCount ? values.extra[row * values.extraCount + lane] : 0;
                }
            return first;
        }

        /// <summary>The rows of this update into the draw's properties; zero rows where the ribbon joins no particles.</summary>
        internal void Upload(LiberaFxDrawPropertyState state)
        {
            if (count == 0) Array.Clear(rows, 0, 2 * Fixed);
            if (buffer == null || buffer.count < rows.Length)
            {
                buffer?.Dispose();
                buffer = new ComputeBuffer(rows.Length, 16, ComputeBufferType.Structured) { name = "Libera FX ribbon values" };
            }
            buffer.SetData(rows, 0, 0, count == 0 ? 2 * Fixed : count * stride);
            state.SetBuffer(LiberaFxRibbonValues.BufferId, buffer);
            state.SetVector(LiberaFxRibbonValues.LayoutId, new Vector4(0, count == 0 ? Fixed : stride, 2, 4));
        }

        public void Dispose()
        {
            buffer?.Dispose();
            buffer = null;
        }
    }
}
