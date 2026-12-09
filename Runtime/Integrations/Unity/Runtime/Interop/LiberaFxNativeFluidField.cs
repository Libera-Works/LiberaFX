using System;

namespace LiberaFx.Unity
{
    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            // Fluid Field (docs/design/field-kinds.md §7.1): fluid `source`'s coarse grid (no tags removes it).
            // domainToEffect: 16 lanes, row-major (translation at 3/7/11); boxMin/boxSize in domain metres;
            // cells: dims[0]*dims[1]*dims[2] float4 (domain-axis velocity, density), x fastest.
            internal NativeResult SetFluidFieldSource(uint source, string[] tags, double[] domainToEffect, double[] boxMin,
                double[] boxSize, uint[] dims, float[] cells)
            {
                tags ??= Array.Empty<string>();
                if (tags.Length != 0 && (domainToEffect == null || domainToEffect.Length != 16 || boxMin == null || boxMin.Length != 3 ||
                    boxSize == null || boxSize.Length != 3 || dims == null || dims.Length != 3 || cells == null ||
                    (long)cells.Length != 4L * dims[0] * dims[1] * dims[2]))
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

            internal bool FluidFieldSourceCollected(uint source) =>
                Native.libera_spawnable_host_fluid_field_source_collected(Alive, source, out var collected) == NativeResult.Ok && collected != 0;
        }
    }
}
