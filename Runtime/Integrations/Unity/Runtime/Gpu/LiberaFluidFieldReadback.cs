using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// GpuProgramDelivery fieldGrid (docs/design/field-kinds.md §7.1): the tags a Fluid 2D / 3D publishes to
    /// Collect Libera Fluids Fields and its coarse grid, as liberafx/gpu/LbFluidField.h.
    /// </summary>
    internal sealed class LiberaFluidFieldGrid
    {
        internal string[] tags = Array.Empty<string>();
        internal int factor = 1;
        internal readonly uint[] dims = { 1, 1, 1 };
        internal readonly double[] boxMin = new double[3], boxSize = { 1, 1, 1 };

        internal int CellCount => (int)(dims[0] * dims[1] * dims[2]);

        // The smallest factor that keeps every axis at most 64 coarse cells and the grid at most 32768.
        internal static int FactorFor(int width, int height, int depth)
        {
            for (var f = 1; f < 1024; ++f)
            {
                long x = (width + f - 1) / f, y = (height + f - 1) / f, z = (depth + f - 1) / f;
                if (x <= 64 && y <= 64 && z <= 64 && x * y * z <= 32768) return f;
            }
            return 1024;
        }

        // Fluid 3D: the domain spans [0, size]; the box covers whole coarse cells.
        internal static LiberaFluidFieldGrid For3D(int width, int height, int depth, double domainWidth, double domainHeight, double domainDepth)
        {
            var grid = new LiberaFluidFieldGrid { factor = FactorFor(width, height, depth) };
            int[] n = { width, height, depth };
            double[] size = { domainWidth, domainHeight, domainDepth };
            for (var axis = 0; axis < 3; ++axis)
            {
                grid.dims[axis] = (uint)((n[axis] + grid.factor - 1) / grid.factor);
                grid.boxSize[axis] = size[axis] / n[axis] * grid.factor * grid.dims[axis];
            }
            return grid;
        }

        // Fluid 2D: centred on its origin in its xy plane, one coarse cell thick.
        internal static LiberaFluidFieldGrid For2D(int width, int height, double domainWidth, double domainHeight)
        {
            var grid = new LiberaFluidFieldGrid { factor = FactorFor(width, height, 1) };
            int[] n = { width, height };
            double[] size = { domainWidth, domainHeight };
            for (var axis = 0; axis < 2; ++axis)
            {
                grid.dims[axis] = (uint)((n[axis] + grid.factor - 1) / grid.factor);
                grid.boxMin[axis] = -size[axis] / 2;
                grid.boxSize[axis] = size[axis] / n[axis] * grid.factor * grid.dims[axis];
            }
            grid.boxSize[2] = (grid.boxSize[0] / grid.dims[0] + grid.boxSize[1] / grid.dims[1]) / 2;
            grid.boxMin[2] = -grid.boxSize[2] / 2;
            return grid;
        }

        /// <summary>Reads {tags, factor, dims} against the grid the fluid's settings give (validated like Unreal).</summary>
        internal static LiberaFluidFieldGrid Read(Dictionary<string, object> value, LiberaFluidFieldGrid expected)
        {
            if (value == null || value.Count != 3 || !value.TryGetValue("tags", out var tagsValue) || !(tagsValue is List<object> tags) ||
                tags.Count == 0 || tags.Count > 64 || !value.TryGetValue("factor", out var factor) || !(factor is double f) || f != expected.factor ||
                !value.TryGetValue("dims", out var dimsValue) || !(dimsValue is List<object> dims) || dims.Count != 3)
                throw new InvalidOperationException("Invalid Fluid Field grid: 1 to 64 tags and the fluid's coarse factor and cells.");
            for (var axis = 0; axis < 3; ++axis)
                if (!(dims[axis] is double d) || d != expected.dims[axis])
                    throw new InvalidOperationException("Invalid Fluid Field grid: 1 to 64 tags and the fluid's coarse factor and cells.");
            expected.tags = new string[tags.Count];
            for (var index = 0; index < tags.Count; ++index)
            {
                var tag = tags[index] as string;
                if (string.IsNullOrEmpty(tag) || tag.Length > 256 || tag.IndexOf('\0') >= 0)
                    throw new InvalidOperationException("Invalid Fluid Field tag.");
                expected.tags[index] = tag;
            }
            return expected;
        }
    }

    /// <summary>
    /// A fluid as a Fluid Field source (docs/design/field-kinds.md §7.1), as Unreal's FLiberaGpuFluidFieldReadback:
    /// while a Collect Libera Fluids Field takes its tags, the FieldGrid kernel reduces velocity and density into a
    /// coarse grid (in the Divergence scratch) once per frame after the steps, and an AsyncGPUReadback brings it
    /// back 2-3 frames late. At most three are in flight; a frame with none free is skipped, never awaited.
    /// </summary>
    internal sealed class LiberaFluidFieldReadback : IDisposable
    {
        internal const int Ring = 3;
        static readonly double[] Identity = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

        int pending;
        float[] cells = Array.Empty<float>();
        double[] matrix = Identity;
        bool fresh, disposed;

        internal LiberaFluidFieldReadback(LiberaFluidFieldGrid grid)
        {
            if (!SystemInfo.supportsAsyncGPUReadback) throw new InvalidOperationException("Fluid Field sources need AsyncGPUReadback.");
            Grid = grid;
        }

        internal LiberaFluidFieldGrid Grid { get; }
        /// <summary>Set by the render scope each frame: a Field collected these tags in the last advance.</summary>
        internal bool Enabled { get; set; }
        /// <summary>The fluid's current domain -> effect (row-major), for a still grid.</summary>
        internal double[] Placement { get; private set; } = Identity;
        internal int Deliveries { get; private set; }
        internal float LastMaxSpeed { get; private set; }

        internal void Place(Matrix4x4 domainToEffect) => Placement = RowMajor(domainToEffect);

        /// <summary>Once per frame after the steps: whether to reduce and download now.</summary>
        internal bool Begin() => !disposed && Enabled && pending < Ring;

        /// <summary>After FieldGrid wrote the grid into <paramref name="grid"/>: download it asynchronously.</summary>
        internal void Finish(ComputeBuffer grid, Matrix4x4 domainToEffect)
        {
            var placed = RowMajor(domainToEffect);
            ++pending;
            AsyncGPUReadback.Request(grid, Grid.CellCount * 16, 0, request => Received(request, placed));
        }

        void Received(AsyncGPUReadbackRequest request, double[] placed)
        {
            --pending;
            if (disposed || request.hasError) return;
            var data = request.GetData<float>();
            if (data.Length < Grid.CellCount * 4) return;
            cells = new float[Grid.CellCount * 4];
            data.GetSubArray(0, cells.Length).CopyTo(cells);
            matrix = placed;
            fresh = true;
            ++Deliveries;
            var fastest = 0f;
            for (var index = 0; index + 3 < cells.Length; index += 4)
                fastest = Math.Max(fastest, new Vector3(cells[index], cells[index + 1], cells[index + 2]).magnitude);
            LastMaxSpeed = fastest;
        }

        /// <summary>The newest grid and its row-major domain -> effect, once.</summary>
        internal bool Consume(out float[] newest, out double[] domainToEffect)
        {
            newest = cells;
            domainToEffect = matrix;
            if (!fresh) return false;
            fresh = false;
            return true;
        }

        internal static double[] RowMajor(Matrix4x4 m)
        {
            var lanes = new double[16];
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) lanes[row * 4 + column] = m[row, column];
            return lanes;
        }

        public void Dispose() => disposed = true;
    }
}
