using System;

namespace LiberaFx.Unity
{
    /// <summary>LiberaWorldFieldFluidGrid (Fields.h): a fluid grid that the World Field words of a scope read (#455).</summary>
    [System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Sequential)]
    internal struct NativeFluidGrid
    {
        public uint grid, header, cells, cellCount, otherEffect;
    }

    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            // Fluid Field (docs/design/field-kinds.md §7.1): fluid `source`'s coarse grid (no tags removes it).
            // domainToEffect: 16 lanes, row-major (translation at 3/7/11); boxMin/boxSize in domain metres;
            // cells: dims[0]*dims[1]*dims[2] float4 (domain-axis velocity, density), x fastest; null: it stands still.
            internal NativeResult SetFluidFieldSource(uint source, string[] tags, double[] domainToEffect, double[] boxMin,
                double[] boxSize, uint[] dims, float[] cells)
            {
                tags ??= Array.Empty<string>();
                if (tags.Length != 0 && (domainToEffect == null || domainToEffect.Length != 16 || boxMin == null || boxMin.Length != 3 ||
                    boxSize == null || boxSize.Length != 3 || dims == null || dims.Length != 3 ||
                    cells != null && (long)cells.Length != 4L * dims[0] * dims[1] * dims[2]))
                    return NativeResult.InvalidArgument;
                var encoded = new IntPtr[Math.Max(tags.Length, 1)];
                try
                {
                    for (var index = 0; index < tags.Length; ++index)
                    {
                        var bytes = StrictUtf8.GetBytes(tags[index] + "\0");
                        encoded[index] = System.Runtime.InteropServices.Marshal.AllocHGlobal(bytes.Length);
                        System.Runtime.InteropServices.Marshal.Copy(bytes, 0, encoded[index], bytes.Length);
                    }
                    fixed (IntPtr* names = encoded)
                    fixed (double* matrix = domainToEffect)
                    fixed (double* min = boxMin)
                    fixed (double* size = boxSize)
                    fixed (uint* grid = dims)
                    fixed (float* values = cells)
                        return Native.libera_spawnable_host_set_fluid_field_source(Alive, source, tags.Length == 0 ? null : names,
                            (uint)tags.Length, matrix, min, size, grid, values);
                }
                finally
                {
                    foreach (var name in encoded)
                        if (name != IntPtr.Zero) System.Runtime.InteropServices.Marshal.FreeHGlobal(name);
                }
            }

            /// <summary>Who read the fluid in the last advance: FluidReadByCpu, FluidReadByGpu, 0 for nobody.</summary>
            internal uint FluidFieldSourceReaders(uint source) =>
                Native.libera_spawnable_host_fluid_field_source_readers(Alive, source, out var readers) == NativeResult.Ok ? readers : 0;

            internal const uint FluidReadByCpu = 1, FluidReadByGpu = 2; // LIBERA_FLUID_READ_BY_*

            /// <summary>The engine keeps the fluid's grid on the GPU; grid names it in the words of its readers (#455).</summary>
            internal NativeResult SetFluidGrid(uint source, uint[] dims, out uint grid)
            {
                grid = 0;
                if (dims == null || dims.Length != 3) return NativeResult.InvalidArgument;
                fixed (uint* cells = dims) return Native.libera_spawnable_host_set_fluid_grid(Alive, source, cells, out grid);
            }
        }
    }
}
