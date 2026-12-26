using System;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// GpuProgramDelivery fieldGrid (docs/design/field-kinds.md §7.1): the tags a Fluid 2D / 3D publishes to
    /// Collect Libera Fluids Fields and its coarse grid (liberafx/engine/Fields/LbFluidField.h), read and checked by Core
    /// against the grid the fluid's settings give (libera_gpu_payload_fluid).
    /// </summary>
    internal sealed class LiberaFluidFieldGrid
    {
        internal string[] tags = Array.Empty<string>();
        internal int factor = 1;
        internal readonly uint[] dims = { 1, 1, 1 };
        internal readonly double[] boxMin = new double[3], boxSize = { 1, 1, 1 };

        /// <summary>The finer grid for GPU readers.</summary>
        internal LiberaFluidFieldGrid gpu;

        internal int CellCount => (int)(dims[0] * dims[1] * dims[2]);
    }

    /// <summary>
    /// A fluid as a Fluid Field source (docs/design/field-kinds.md §7.1), as Unreal's FLiberaGpuFluidFieldReadback:
    /// while a Collect Libera Fluids Field takes its tags, the FieldGrid kernel reduces velocity and density into a
    /// coarse grid (in the Divergence scratch) once per frame after the steps. GPU readers copy it on the GPU
    /// (LiberaFluidGrids, #455). For readers on the CPU an AsyncGPUReadback brings it back; Core counts those on their way and
    /// keeps the newest (LbFluidReadback.h).
    /// </summary>
    internal sealed unsafe class LiberaFluidFieldReadback : IDisposable
    {
        static readonly double[] Identity = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

        IntPtr readback;
        int slot = -1; // to fill in this frame
        readonly double[] matrix = new double[16];
        float[] cells;

        internal LiberaFluidFieldReadback(LiberaFluidFieldGrid grid)
        {
            if (!SystemInfo.supportsAsyncGPUReadback) throw new InvalidOperationException("Fluid Field sources need AsyncGPUReadback.");
            Grid = grid;
            NativeFluid.Require(NativeFluid.libera_fluid_readback_create((uint)grid.CellCount, out readback), "libera_fluid_readback_create");
        }

        internal LiberaFluidFieldGrid Grid { get; }
        /// <summary>Set by the render scope each frame: who read this fluid in the last advance (FluidReadBy...).</summary>
        internal uint Readers { get; set; }
        /// <summary>The name of its grid on the GPU (0 until the render scope registered it).</summary>
        internal uint GridId { get; set; }
        /// <summary>Grids made on the GPU (tests).</summary>
        internal int GridsMade { get; private set; }
        /// <summary>The fluid's current domain -> effect (row-major), for a still grid.</summary>
        internal double[] Placement { get; private set; } = Identity;
        /// <summary>The grids that arrived, and the speed of the newest one's fastest cell (tests).</summary>
        internal int Deliveries => Counts(out _);
        internal float LastMaxSpeed { get { Counts(out var fastest); return fastest; } }

        int Counts(out float fastest)
        {
            fastest = 0;
            return readback != IntPtr.Zero && NativeFluid.libera_fluid_readback_counts(readback, out var deliveries, out fastest) == NativeResult.Ok
                ? (int)deliveries : 0;
        }

        internal void Place(Matrix4x4 domainToEffect) => Placement = RowMajor(domainToEffect);

        /// <summary>Before the fluid steps, which overwrites its scratch.</summary>
        internal void BeginStep() => LiberaFluidGrids.BeginStep(GridId);

        /// <summary>Once per frame after the steps: whether to make the grid of the CPU (FieldGrid, then Download) and that
        /// of the GPU (FieldGridGpu, then Made). Both go into the same scratch, so the CPU's is first.</summary>
        internal bool ForCpu(Matrix4x4 domainToEffect)
        {
            if (readback == IntPtr.Zero) return false;
            fixed (double* placed = RowMajor(domainToEffect))
                NativeFluid.Require(NativeFluid.libera_fluid_readback_begin(readback, Readers, placed, out slot), "libera_fluid_readback_begin");
            return slot >= 0;
        }
        internal bool ForGpu => readback != IntPtr.Zero && (Readers & NativeInstance.NativeSpawnableHostBase.FluidReadByGpu) != 0;

        internal void Made(ComputeBuffer grid, Matrix4x4 domainToEffect)
        {
            LiberaFluidGrids.Made(GridId, grid, Grid.gpu, RowMajor(domainToEffect));
            ++GridsMade;
        }

        internal void Download(ComputeBuffer grid)
        {
            var asked = slot;
            AsyncGPUReadback.Request(grid, Grid.CellCount * 16, 0, request => Received(request, asked));
        }

        void Received(AsyncGPUReadbackRequest request, int asked)
        {
            if (readback == IntPtr.Zero) return;
            var failed = request.hasError || LoseNext > 0;
            if (LoseNext > 0) --LoseNext;
            var data = failed ? default : request.GetData<float>();
            NativeFluid.Require(NativeFluid.libera_fluid_readback_arrived(readback, asked,
                failed ? null : (float*)data.GetUnsafeReadOnlyPtr(), failed ? 0 : (uint)data.Length), "libera_fluid_readback_arrived");
        }

        /// <summary>Tests: how many of the next read-backs fail.</summary>
        internal static int LoseNext { get; set; }

        /// <summary>Whether a read-back failed since the last call: a Flow Map, which stands still, is then made again.</summary>
        internal bool TakeLost()
        {
            return readback != IntPtr.Zero && NativeFluid.libera_fluid_readback_take_lost(readback, out var lost) == NativeResult.Ok && lost != 0;
        }

        /// <summary>The newest grid and its row-major domain -> effect, once.</summary>
        internal bool Consume(out float[] newest, out double[] domainToEffect)
        {
            cells ??= new float[Grid.CellCount * 4];
            newest = cells;
            domainToEffect = matrix;
            if (readback == IntPtr.Zero) return false;
            fixed (float* to = cells)
            fixed (double* placed = matrix)
            {
                NativeFluid.Require(NativeFluid.libera_fluid_readback_consume(readback, to, (uint)Grid.CellCount, placed, out var fresh),
                    "libera_fluid_readback_consume");
                return fresh != 0;
            }
        }

        internal static double[] RowMajor(Matrix4x4 m)
        {
            var lanes = new double[16];
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) lanes[row * 4 + column] = m[row, column];
            return lanes;
        }

        /// <summary>The fluid is switched off: its readers find no grid until it steps again, on the GPU or on the CPU.</summary>
        internal void Stop()
        {
            LiberaFluidGrids.Remove(GridId);
            if (readback != IntPtr.Zero) NativeFluid.Require(NativeFluid.libera_fluid_readback_forget(readback), "libera_fluid_readback_forget");
        }

        public void Dispose()
        {
            LiberaFluidGrids.Remove(GridId);
            if (readback != IntPtr.Zero) NativeFluid.libera_fluid_readback_destroy(readback);
            readback = IntPtr.Zero;
        }
    }
}
