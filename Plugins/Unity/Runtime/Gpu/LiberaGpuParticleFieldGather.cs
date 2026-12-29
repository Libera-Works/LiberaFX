using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GpuProgramDelivery.particleFields (#120, docs/design/field-kinds.md §10.6): one Particle Field this GPU system
    // feeds, read and checked by Core (libera_gpu_payload_particle_field). field: the Field table row; boxMin (effect
    // world), cell and dims: the axis-aligned grid; channel 0 density, 1 velocity, 2 custom attribute
    // (customOffset/customWidth: its first CustomData word and lanes).
    internal sealed class LiberaGpuParticleFieldPayload
    {
        public int field;
        public double[] boxMin;
        public double cell;
        public int[] dims;
        public int channel, customOffset, customWidth;

        internal int CellCount => dims[0] * dims[1] * dims[2];
    }

    /// <summary>
    /// A GPU particle system gathered into one Particle Field's grid (#120, field-kinds.md §10.6), as Unreal's
    /// gather pass: while the Field takes this source, each simulation step clears the grid and scatters every live
    /// particle into it (the generated GpuFieldGather kernels, fixed-point integer atomics, the same arithmetic as the
    /// CPU's liberafx::particle_field::scatter), then requests an AsyncGPUReadback. At most three are in flight; a
    /// step with none free is skipped, never awaited. The render scope hands finished grids to the native host 2–3
    /// frames late.
    /// </summary>
    internal sealed class LiberaGpuParticleFieldGather : IDisposable
    {
        internal const int MaxParticles = 65536, MaxAxisCells = 64, MaxCells = 32768, WordsPerCell = 4, Ring = 3;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers();
        readonly LiberaGpuParticleFieldPayload payload;
        readonly uint[] dims;
        readonly int words;
        readonly Vector4[] rows = { new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, 1, 0) };
        int pending, run; // run: the times it was stopped
        uint[] newest = Array.Empty<uint>();
        bool fresh, disposed;

        internal LiberaGpuParticleFieldGather(LiberaGpuParticleFieldPayload payload)
        {
            if (!SystemInfo.supportsAsyncGPUReadback) throw new InvalidOperationException("GPU Particle Fields need AsyncGPUReadback.");
            LiberaGpuModules.FieldGather.Load(); // here, not in the first step
            this.payload = payload;
            dims = new[] { (uint)payload.dims[0], (uint)payload.dims[1], (uint)payload.dims[2] };
            words = payload.CellCount * WordsPerCell;
            SetGridFromSimulation(Matrix4x4.identity);
        }

        internal uint Field => (uint)payload.field;
        internal uint[] Dims => dims;
        internal int Words => words;

        /// <summary>Set by the render scope each frame: the Particle Field took this source in the last advance.</summary>
        internal bool Enabled { get; set; }

        /// <summary>
        /// liberafx::particle_field::gridFromSimulation: simulation position to grid coordinates through the system's
        /// Draw Matrix (effect space). False (and the previous rows kept) when not finite.
        /// </summary>
        internal bool SetGridFromSimulation(Matrix4x4 draw)
        {
            var next = new Vector4[3];
            for (var row = 0; row < 3; ++row)
            {
                for (var column = 0; column < 4; ++column)
                {
                    double value = draw[row, column];
                    if (column == 3) value -= payload.boxMin[row];
                    var lane = (float)(value / payload.cell);
                    if (float.IsNaN(lane) || float.IsInfinity(lane)) return false;
                    next[row][column] = lane;
                }
            }
            Array.Copy(next, rows, 3);
            return true;
        }

        /// <summary>After the interpreter wrote this step's particles: clear, gather, download asynchronously.</summary>
        internal unsafe void Step(ComputeBuffer particles, uint particleLayout, ComputeBuffer custom, int capacity, int customStride)
        {
            if (!Enabled || disposed || particles == null || capacity <= 0 || pending >= Ring) return; // never wait
            if (payload.channel == 2 && (custom == null || customStride <= 0)) return;
            var count = Math.Min(capacity, MaxParticles);
            LiberaGpuWork.Clear(); // an exception may have left some
            ref var item = ref LiberaGpuWork.AddGather(work, particles, custom);
            item.count = (uint)count;
            item.particleLayout = particleLayout;
            item.channel = (uint)payload.channel;
            item.customStride = (uint)Math.Max(customStride, 0);
            item.customOffset = (uint)payload.customOffset;
            item.customWidth = (uint)payload.customWidth;
            for (var axis = 0; axis < 3; ++axis)
            {
                item.dims[axis] = dims[axis];
                for (var lane = 0; lane < 4; ++lane) item.gridRows[axis * 4 + lane] = rows[axis][lane];
            }
            item.cell = (float)payload.cell;
            LiberaGpuWork.Run();
            ++pending;
            var asked = run;
            AsyncGPUReadback.Request(work.Words, words * 4, 0, request => Received(request, asked));
        }

        void Received(AsyncGPUReadbackRequest request, int asked)
        {
            --pending;
            if (disposed || asked != run || request.hasError) return;
            var data = request.GetData<uint>();
            if (data.Length < words) return;
            if (newest.Length != words) newest = new uint[words];
            for (var index = 0; index < words; ++index) newest[index] = data[index];
            fresh = true;
            ++Deliveries;
        }

        /// <summary>Grids received (tests).</summary>
        internal int Deliveries { get; private set; }

        /// <summary>The particles are switched off and begin anew later: no grid that they had before comes back.</summary>
        internal void Stop()
        {
            ++run;
            fresh = false;
        }

        /// <summary>The newest read-back grid (4 fixed-point words a cell, x fastest), once.</summary>
        internal bool Consume(out uint[] grid)
        {
            grid = newest;
            if (!fresh) return false;
            fresh = false;
            return true;
        }

        public void Dispose()
        {
            disposed = true;
            work.Dispose();
        }
    }
}
