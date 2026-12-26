using System;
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
    /// (LiberaFluidGrids, #455). For readers on the CPU an AsyncGPUReadback brings it back 2-3 frames late; at most
    /// three are in flight; a frame with none free is skipped, never awaited.
    /// </summary>
    internal sealed class LiberaFluidFieldReadback : IDisposable
    {
        internal const int Ring = 3;
        static readonly double[] Identity = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

        int pending;
        int run; // counts the stops: a read-back that was asked for before the last one is dropped
        float[] cells = Array.Empty<float>();
        double[] matrix = Identity;
        bool fresh, lost, disposed;

        internal LiberaFluidFieldReadback(LiberaFluidFieldGrid grid)
        {
            if (!SystemInfo.supportsAsyncGPUReadback) throw new InvalidOperationException("Fluid Field sources need AsyncGPUReadback.");
            Grid = grid;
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
        internal int Deliveries { get; private set; }
        internal float LastMaxSpeed { get; private set; }

        internal void Place(Matrix4x4 domainToEffect) => Placement = RowMajor(domainToEffect);

        /// <summary>Before the fluid steps, which overwrites its scratch.</summary>
        internal void BeginStep() => LiberaFluidGrids.BeginStep(GridId);

        /// <summary>Once per frame after the steps: whether to make the grid of the CPU (FieldGrid, then Download) and that
        /// of the GPU (FieldGridGpu, then Made). Both go into the same scratch, so the CPU's is first.</summary>
        internal bool ForCpu => !disposed && (Readers & NativeInstance.NativeSpawnableHostBase.FluidReadByCpu) != 0 && pending < Ring;
        internal bool ForGpu => !disposed && (Readers & NativeInstance.NativeSpawnableHostBase.FluidReadByGpu) != 0;

        internal void Made(ComputeBuffer grid, Matrix4x4 domainToEffect)
        {
            LiberaFluidGrids.Made(GridId, grid, Grid.gpu, RowMajor(domainToEffect));
            ++GridsMade;
        }

        internal void Download(ComputeBuffer grid, Matrix4x4 domainToEffect)
        {
            var placed = RowMajor(domainToEffect);
            var asked = run;
            ++pending;
            AsyncGPUReadback.Request(grid, Grid.CellCount * 16, 0, request => Received(request, placed, asked));
        }

        void Received(AsyncGPUReadbackRequest request, double[] placed, int asked)
        {
            --pending;
            if (disposed || asked != run) return;
            if (request.hasError || LoseNext > 0)
            {
                if (LoseNext > 0) --LoseNext;
                lost = true;
                return;
            }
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

        /// <summary>Tests: how many of the next read-backs fail.</summary>
        internal static int LoseNext { get; set; }

        /// <summary>Whether a read-back failed since the last call: a Flow Map, which stands still, is then made again.</summary>
        internal bool TakeLost()
        {
            var taken = lost;
            lost = false;
            return taken;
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

        /// <summary>The fluid is switched off: its readers find no grid until it steps again, on the GPU or on the CPU.</summary>
        internal void Stop()
        {
            LiberaFluidGrids.Remove(GridId);
            ++run;
            fresh = false;
        }

        public void Dispose()
        {
            disposed = true;
            LiberaFluidGrids.Remove(GridId);
        }
    }
}
