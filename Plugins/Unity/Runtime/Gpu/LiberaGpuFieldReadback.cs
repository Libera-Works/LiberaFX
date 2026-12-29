using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GpuProgramDelivery.fieldSource (#82 W6-3 / W8-5): the tags a GPU particle system (or a Fluid 3D) publishes to
    // World Fields and its reduction cell, read and checked by Core (libera_gpu_payload_program / _fluid).
    internal sealed class LiberaGpuFieldSourcePayload
    {
        public string[] tags;
        public double cell;

        internal bool IsSource => tags != null && tags.Length != 0;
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
        static readonly uint[] Zero = new uint[Words];

        readonly LiberaGpuKeptBuffers work; // null: no reduction. The lists make none for it
        readonly float cell;
        readonly Download[] downloads = new Download[Ring];
        GraphicsBuffer cells;
        int step;
        int run; // counts the stops: a table that was asked for before the last one is dropped
        double[] points = Array.Empty<double>();
        ulong[] ids = Array.Empty<ulong>();
        int latencySteps;
        bool fresh, disposed;
        // A table while it is read: on the main thread, one after another.
        static readonly double[] decoded = new double[Slots * 3];
        static readonly ulong[] keys = new ulong[Slots];

        // One table on its way. Kept with its delegate, for a new one every step would be garbage.
        sealed class Download
        {
            internal readonly Action<AsyncGPUReadbackRequest> received;
            internal bool busy;
            internal int step, run; // when it was asked for

            internal Download(LiberaGpuFieldReadback owner) => received = request => owner.Received(request, this);
        }

        // reduction false: a Fluid 3D's work list clears the table, fills it and asks for the read-back.
        internal LiberaGpuFieldReadback(LiberaGpuFieldSourcePayload source, bool reduction = true)
        {
            if (!SystemInfo.supportsAsyncGPUReadback) throw new InvalidOperationException("GPU Field sources need AsyncGPUReadback.");
            cell = (float)source.cell;
            for (var index = 0; index < Ring; ++index) downloads[index] = new Download(this);
            if (!reduction) return;
            LiberaGpuModules.FieldReduce.Load(); // here, not in the first step
            work = new LiberaGpuKeptBuffers();
        }

        internal float Cell => cell;

        /// <summary>Once per step: the table to fill (cleared for a reduction), or false while disabled or every download is in flight.</summary>
        internal bool Begin(out GraphicsBuffer table)
        {
            ++step;
            table = null;
            if (!Enabled || Free() == null) return false; // never wait
            cells ??= new GraphicsBuffer(GraphicsBuffer.Target.Structured, Words, 4);
            if (work != null) cells.SetData(Zero);
            table = cells;
            return true;
        }

        /// <summary>After the table was filled: download it asynchronously.</summary>
        void Finish() => AsyncGPUReadback.Request(cells, Taken());

        /// <summary>A download of the table is asked for now: who receives it.</summary>
        internal Action<AsyncGPUReadbackRequest> Taken()
        {
            var download = Free() ?? throw new InvalidOperationException("Every download of the table is on its way.");
            download.busy = true;
            download.step = step;
            download.run = run;
            return download.received;
        }

        Download Free()
        {
            foreach (var download in downloads)
                if (!download.busy) return download;
            return null;
        }

        /// <summary>Set by the render scope each frame: a Field collected these tags in the last advance.</summary>
        internal bool Enabled { get; set; }
        internal int LatencySteps => latencySteps;
        /// <summary>Tables received (tests).</summary>
        internal int Deliveries { get; private set; }

        /// <summary>After the interpreter wrote this step's particles.</summary>
        internal void Step(ComputeBuffer particles, uint particleLayout, int capacity)
        {
            if (particles == null || capacity <= 0 || work == null) { ++step; return; }
            if (!Begin(out _)) return;
            LiberaGpuWork.Clear(); // an exception may have left some
            LiberaGpuWork.AddReduce(work, particles, particleLayout, cells, capacity, Slots, cell);
            LiberaGpuWork.Run();
            Finish();
        }

        void Received(AsyncGPUReadbackRequest request, Download download)
        {
            download.busy = false;
            if (disposed || download.run != run || request.hasError) return;
            var words = request.GetData<uint>();
            if (words.Length < Words) return;
            var count = 0;
            for (var slot = 0; slot < Slots; ++slot)
            {
                var entry = HeaderWords + slot * SlotWords;
                if (words[entry] == 0 || words[entry + 1] == 0) continue;
                var key = words[entry] - 1;
                double particles = words[entry + 1];
                for (var axis = 0; axis < 3; ++axis)
                    decoded[count * 3 + axis] = (((key >> (axis * 10)) & 1023u) - 512.0 + (words[entry + 2 + axis] + 0.5 * particles) / (particles * 1024.0)) * cell;
                keys[count++] = key;
            }
            if (ids.Length != count) // the host takes whole arrays
            {
                points = new double[count * 3];
                ids = new ulong[count];
            }
            Array.Copy(decoded, points, count * 3);
            Array.Copy(keys, ids, count);
            latencySteps = step - download.step;
            fresh = true;
            ++Deliveries;
        }

        /// <summary>The newest decoded points (simulation space), once. The next table may be written into the same arrays.</summary>
        internal bool Consume(out double[] newest, out ulong[] cellIds)
        {
            newest = points;
            cellIds = ids;
            if (!fresh) return false;
            fresh = false;
            return true;
        }

        /// <summary>The source is switched off and begins anew later: nothing that it had before comes back.</summary>
        internal void Stop()
        {
            ++run;
            fresh = false;
        }

        public void Dispose()
        {
            disposed = true;
            cells?.Release();
            cells = null;
            work?.Dispose();
        }
    }
}
