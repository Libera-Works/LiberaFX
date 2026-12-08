using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GpuProgramDelivery.fieldSource (#82 W6-3 / W8-5): the tags a GPU particle system publishes to
    // World Fields and its reduction cell. Validated like Unreal.
    [Serializable] internal sealed class LiberaGpuFieldSourcePayload
    {
        public string[] tags;
        public double cell, slots;

        internal bool IsSource => tags != null && tags.Length != 0;

        internal void Validate()
        {
            if (!IsSource) return;
            if (tags.Length > 64 || double.IsNaN(cell) || double.IsInfinity(cell) || cell < 1e-3 || cell > 1e4 ||
                slots != LiberaGpuFieldReadback.Slots)
                throw new InvalidOperationException("Invalid GPU Field source: 1 to 64 tags, a cell of 0.001 to 10000 and 1024 slots.");
            foreach (var tag in tags)
                if (string.IsNullOrEmpty(tag) || tag.Length > 256 || tag.IndexOf('\0') >= 0)
                    throw new InvalidOperationException("Invalid GPU Field source tag.");
        }
    }

    /// <summary>
    /// GPU particles as a World Field source (#82 W8-5), as Unreal's LiberaGpuFieldReadback: while a Collect
    /// Libera Particles Field takes the program's tags, each simulation step reduces the particle buffer to a
    /// hash table of coarse cells (the generated GpuFieldReduce kernel) and requests an AsyncGPUReadback of
    /// the table. At most three are in flight; a step with none free is skipped, never awaited. A finished
    /// table becomes the representative points (one per occupied cell at its particles' mean) that the
    /// render scope hands to the native host a few frames late.
    /// </summary>
    internal sealed class LiberaGpuFieldReadback : IDisposable
    {
        internal const int HeaderWords = 4, SlotWords = 5, Slots = 1024, Ring = 3;
        internal const int Words = HeaderWords + Slots * SlotWords;
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), CellsId = Shader.PropertyToID("_Cells"),
            CapacityId = Shader.PropertyToID("_Capacity"), SlotCountId = Shader.PropertyToID("_SlotCount"), CellId = Shader.PropertyToID("_Cell");
        static readonly uint[] Zero = new uint[Words];

        readonly ComputeShader reduce;
        readonly int kernel;
        readonly float cell;
        GraphicsBuffer cells;
        int pending, step;
        double[] points = Array.Empty<double>();
        ulong[] ids = Array.Empty<ulong>();
        int latencySteps;
        bool fresh, disposed;

        // reduction false: the caller fills the table (Fluid 3D's Collect) between Begin and Finish.
        internal LiberaGpuFieldReadback(LiberaGpuFieldSourcePayload source, bool reduction = true)
        {
            if (!SystemInfo.supportsAsyncGPUReadback) throw new InvalidOperationException("GPU Field sources need AsyncGPUReadback.");
            cell = (float)source.cell;
            if (!reduction) return;
            var shader = Resources.Load<ComputeShader>("LiberaGpuFieldReduce");
            if (!shader) throw new InvalidOperationException("The GPU Field reduction shader (LiberaGpuFieldReduce) is unavailable.");
            reduce = UnityEngine.Object.Instantiate(shader);
            kernel = reduce.FindKernel("Reduce");
        }

        internal float Cell => cell;

        /// <summary>Once per step: the cleared table to fill, or false while disabled or every download is in flight.</summary>
        internal bool Begin(out GraphicsBuffer table)
        {
            ++step;
            table = null;
            if (!Enabled || pending >= Ring) return false; // never wait
            cells ??= new GraphicsBuffer(GraphicsBuffer.Target.Structured, Words, 4);
            cells.SetData(Zero);
            table = cells;
            return true;
        }

        /// <summary>After the table was filled: download it asynchronously.</summary>
        internal void Finish()
        {
            var enqueued = step;
            ++pending;
            AsyncGPUReadback.Request(cells, request => Received(request, enqueued));
        }

        /// <summary>Set by the render scope each frame: a Field collected these tags in the last advance.</summary>
        internal bool Enabled { get; set; }
        internal int LatencySteps => latencySteps;

        /// <summary>After the interpreter wrote this step's particles.</summary>
        internal void Step(ComputeBuffer particles, int capacity)
        {
            if (particles == null || capacity <= 0 || reduce == null) { ++step; return; }
            if (!Begin(out _)) return;
            reduce.SetBuffer(kernel, ParticlesId, particles);
            reduce.SetBuffer(kernel, CellsId, cells);
            reduce.SetInt(CapacityId, capacity);
            reduce.SetInt(SlotCountId, Slots);
            reduce.SetFloat(CellId, cell);
            reduce.Dispatch(kernel, (capacity + 63) / 64, 1, 1);
            Finish();
        }

        void Received(AsyncGPUReadbackRequest request, int enqueued)
        {
            --pending;
            if (disposed || request.hasError) return;
            var words = request.GetData<uint>();
            if (words.Length < Words) return;
            var decoded = new List<double>();
            var keys = new List<ulong>();
            for (var slot = 0; slot < Slots; ++slot)
            {
                var entry = HeaderWords + slot * SlotWords;
                if (words[entry] == 0 || words[entry + 1] == 0) continue;
                var key = words[entry] - 1;
                double count = words[entry + 1];
                var grid = new double[] { (key & 1023u) - 512.0, ((key >> 10) & 1023u) - 512.0, ((key >> 20) & 1023u) - 512.0 };
                for (var axis = 0; axis < 3; ++axis)
                    decoded.Add((grid[axis] + (words[entry + 2 + axis] + 0.5 * count) / (count * 1024.0)) * cell);
                keys.Add(key);
            }
            points = decoded.ToArray();
            ids = keys.ToArray();
            latencySteps = step - enqueued;
            fresh = true;
        }

        /// <summary>The newest decoded points (simulation space), once.</summary>
        internal bool Consume(out double[] newest, out ulong[] cellIds)
        {
            newest = points;
            cellIds = ids;
            if (!fresh) return false;
            fresh = false;
            return true;
        }

        public void Dispose()
        {
            disposed = true;
            cells?.Release();
            cells = null;
            if (reduce)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(reduce);
                else UnityEngine.Object.DestroyImmediate(reduce);
            }
        }
    }
}
