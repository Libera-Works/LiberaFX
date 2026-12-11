using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GpuProgramDelivery.particleFields (#120, docs/design/field-kinds.md §10.6): one Particle Field this GPU system
    // feeds. field: the Field table row; boxMin (effect world), cell and dims: the axis-aligned grid; channel 0
    // density, 1 velocity, 2 custom attribute (customOffset/customWidth: its first CustomData word and lanes).
    [Serializable] internal sealed class LiberaGpuParticleFieldPayload
    {
        public int field;
        public double[] boxMin;
        public double cell;
        public int[] dims;
        public int channel, customOffset, customWidth;

        internal int CellCount => dims[0] * dims[1] * dims[2];

        internal void Validate(int customFloatStride)
        {
            var valid = field >= 0 && field < 256 && boxMin != null && boxMin.Length == 3 && dims != null && dims.Length == 3 &&
                !double.IsNaN(cell) && !double.IsInfinity(cell) && cell >= 1e-3 && cell <= 1e3 && channel >= 0 && channel <= 2;
            for (var axis = 0; valid && axis < 3; ++axis)
                valid = !double.IsNaN(boxMin[axis]) && !double.IsInfinity(boxMin[axis]) && dims[axis] >= 1 &&
                    dims[axis] <= LiberaGpuParticleFieldGather.MaxAxisCells;
            valid = valid && CellCount <= LiberaGpuParticleFieldGather.MaxCells;
            if (valid && channel == 2)
                valid = customWidth >= 1 && customWidth <= 3 && customOffset >= 0 && (long)customOffset + customWidth <= customFloatStride;
            if (!valid)
                throw new InvalidOperationException("Invalid GPU Particle Field: a row below 256, a finite box, a cell of 0.001 to 1000, " +
                    "1 to 64 cells an axis (at most 32768) and a channel of 0 to 2 (an attribute inside the custom data).");
        }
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
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), CustomDataId = Shader.PropertyToID("_CustomData"),
            CellsId = Shader.PropertyToID("_Cells"), GridRow0Id = Shader.PropertyToID("_GridRow0"),
            GridRow1Id = Shader.PropertyToID("_GridRow1"), GridRow2Id = Shader.PropertyToID("_GridRow2"),
            DimsId = Shader.PropertyToID("_Dims"), SourceId = Shader.PropertyToID("_Source"), LayoutId = Shader.PropertyToID("_Layout"),
            ScaleId = Shader.PropertyToID("_Scale");

        readonly ComputeShader gather;
        readonly int clearKernel, gatherKernel;
        readonly LiberaGpuParticleFieldPayload payload;
        readonly uint[] dims;
        readonly int words;
        readonly Vector4[] rows = { new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, 1, 0) };
        GraphicsBuffer cells;
        ComputeBuffer noCustom; // channels 0 and 1 never read CustomData, but it must be bound
        int pending;
        uint[] newest = Array.Empty<uint>();
        bool fresh, disposed;

        internal LiberaGpuParticleFieldGather(LiberaGpuParticleFieldPayload payload)
        {
            if (!SystemInfo.supportsAsyncGPUReadback) throw new InvalidOperationException("GPU Particle Fields need AsyncGPUReadback.");
            var shader = Resources.Load<ComputeShader>("LiberaGpuFieldGather");
            if (!shader) throw new InvalidOperationException("The GPU Particle Field shader (LiberaGpuFieldGather) is unavailable.");
            this.payload = payload;
            dims = new[] { (uint)payload.dims[0], (uint)payload.dims[1], (uint)payload.dims[2] };
            words = payload.CellCount * WordsPerCell;
            gather = UnityEngine.Object.Instantiate(shader);
            clearKernel = gather.FindKernel("Clear");
            gatherKernel = gather.FindKernel("Gather");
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
        internal void Step(ComputeBuffer particles, ComputeBuffer custom, int capacity, int customStride)
        {
            if (!Enabled || disposed || particles == null || capacity <= 0 || pending >= Ring) return; // never wait
            if (payload.channel == 2 && (custom == null || customStride <= 0)) return;
            cells ??= new GraphicsBuffer(GraphicsBuffer.Target.Structured, words, 4);
            var count = Math.Min(capacity, MaxParticles);
            gather.SetBuffer(clearKernel, CellsId, cells);
            gather.SetInts(DimsId, (int)dims[0], (int)dims[1], (int)dims[2], payload.CellCount);
            gather.Dispatch(clearKernel, (words + 63) / 64, 1, 1);
            gather.SetBuffer(gatherKernel, ParticlesId, particles);
            if (custom == null) noCustom ??= new ComputeBuffer(1, 4);
            gather.SetBuffer(gatherKernel, CustomDataId, custom ?? noCustom);
            gather.SetBuffer(gatherKernel, CellsId, cells);
            gather.SetVector(GridRow0Id, rows[0]);
            gather.SetVector(GridRow1Id, rows[1]);
            gather.SetVector(GridRow2Id, rows[2]);
            gather.SetInts(SourceId, count, payload.channel, 0, 0);
            gather.SetInts(LayoutId, Math.Max(customStride, 0), payload.customOffset, payload.customWidth, 0);
            gather.SetVector(ScaleId, new Vector4((float)payload.cell, 0, 0, 0));
            gather.Dispatch(gatherKernel, (count + 63) / 64, 1, 1);
            ++pending;
            AsyncGPUReadback.Request(cells, Received);
        }

        void Received(AsyncGPUReadbackRequest request)
        {
            --pending;
            if (disposed || request.hasError) return;
            var data = request.GetData<uint>();
            if (data.Length < words) return;
            if (newest.Length != words) newest = new uint[words];
            for (var index = 0; index < words; ++index) newest[index] = data[index];
            fresh = true;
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
            cells?.Release();
            cells = null;
            noCustom?.Release();
            noCustom = null;
            if (gather)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(gather);
                else UnityEngine.Object.DestroyImmediate(gather);
            }
        }
    }
}
