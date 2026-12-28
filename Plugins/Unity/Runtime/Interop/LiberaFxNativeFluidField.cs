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
            // The tags of a source as C strings on the stack: the sources are handed over nearly every frame, without managed memory.
            static int TextSize(string[] tags)
            {
                var size = 1;
                foreach (var tag in tags) size += StrictUtf8.GetByteCount(tag) + 1;
                return size;
            }

            // first: where text is pinned.
            static void WriteText(string[] tags, Span<byte> text, byte* first, IntPtr* names)
            {
                var at = 0;
                for (var index = 0; index < tags.Length; ++index)
                {
                    names[index] = (IntPtr)(first + at);
                    at += StrictUtf8.GetBytes(tags[index], text.Slice(at));
                    text[at++] = 0;
                }
            }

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
                var names = stackalloc IntPtr[Math.Max(tags.Length, 1)];
                var textSize = TextSize(tags);
                Span<byte> text = textSize <= 1024 ? stackalloc byte[textSize] : new byte[textSize];
                fixed (byte* first = text)
                fixed (double* matrix = domainToEffect)
                fixed (double* min = boxMin)
                fixed (double* size = boxSize)
                fixed (uint* grid = dims)
                fixed (float* values = cells)
                {
                    WriteText(tags, text, first, names);
                    return LiberaNative.libera_spawnable_host_set_fluid_field_source(Alive, source, tags.Length == 0 ? null : (byte**)names,
                        (uint)tags.Length, matrix, min, size, grid, values);
                }
            }

            /// <summary>Who read the fluid in the last advance: FluidReadByCpu, FluidReadByGpu, 0 for nobody.</summary>
            internal uint FluidFieldSourceReaders(uint source) =>
                LiberaNative.libera_spawnable_host_fluid_field_source_readers(Alive, source, out var readers) == NativeResult.Ok ? readers : 0;

            internal const uint FluidReadByCpu = 1, FluidReadByGpu = 2; // LIBERA_FLUID_READ_BY_*

            /// <summary>The engine keeps the fluid's grid on the GPU; grid names it in the words of its readers (#455).</summary>
            internal NativeResult SetFluidGrid(uint source, uint[] dims, out uint grid)
            {
                grid = 0;
                if (dims == null || dims.Length != 3) return NativeResult.InvalidArgument;
                fixed (uint* cells = dims) return LiberaNative.libera_spawnable_host_set_fluid_grid(Alive, source, cells, out grid);
            }
        }
    }
}
