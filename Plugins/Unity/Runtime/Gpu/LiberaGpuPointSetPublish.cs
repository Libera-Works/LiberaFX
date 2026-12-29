using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GpuProgramDelivery.pointSetPublishes (#140, docs/design/gpu-point-set-sources.md §3), read and checked by Core
    // (libera_gpu_payload_point_set_publish): set = the Point Set's index in the scope table, topology = the
    // publish-only topologyDraws entry (0xffffffff: the particles), points / primitives = the region's capacities,
    // slots = the elements the kernels walk, regionWords / scratchWords = the snapshot's sizes. #175 events = the Event
    // Points kinds (1 deaths | 2 Emit Event): the kernels walk the system's Events buffer (slots = 2 x capacity).
    // 4 (#193, alone) = the links its Constraint broke (slots = 10 x capacity; the last eight capacities).
    // The kinds are bits 0 to 7; the bits from 16 say what values the region stores (#347), which only Core and the kernels read.
    internal sealed class LiberaGpuPointSetPublishPayload
    {
        internal const uint NoTopology = 0xffffffffu;
        public uint set, topology, points, primitives, slots, regionWords, scratchWords, events;

        // Core gpu_point_set::kLbPublishKinds, kLbEventLinks, kLbEventCopies, kLbLinkEventCopies, publishCopies.
        internal uint EventKinds => events & 255;
        internal bool StoresValues => events >> 16 != 0;
        internal const uint EventLinks = 4;
        internal const int EventCopies = 2, LinkEventCopies = 10;
        internal int Copies => EventKinds == EventLinks ? LinkEventCopies : EventKinds != 0 ? EventCopies : 1;

        internal bool IsTopology => topology != NoTopology;

        internal static LiberaGpuPointSetPublishPayload FromCore(NativeGpuPointSetPublish value, int topologyDraws)
        {
            if (value.topology != NoTopology && value.topology >= (uint)topologyDraws)
                throw new InvalidOperationException("A GPU Point Set publish names a missing topology draw.");
            return new LiberaGpuPointSetPublishPayload
            {
                set = value.set, topology = value.topology, points = value.points, primitives = value.primitives,
                slots = value.slots, regionWords = value.regionWords, scratchWords = value.scratchWords, events = value.events
            };
        }
    }

    /// <summary>
    /// One GPU Point Set source (#140): a persistent, zero-initialised snapshot (the region and the kernels' scratch)
    /// written each frame before any system of the scope steps (GpuPointSetParticles or GpuPointSetTopology: Count,
    /// Scan, Write), installed into every reader's World Field data (GpuPointSetInstall) and, only while a CPU reader
    /// reads the set, read back asynchronously: at most three in flight, a frame with none free is skipped, never
    /// awaited. The render scope hands finished regions to the native host before the next advance (2–3 frames late).
    /// </summary>
    internal sealed class LiberaGpuPointSetPublish : IDisposable
    {
        internal const int Ring = 3;
        readonly LiberaGpuPointSetPublishPayload payload;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the lists make none for it
        GraphicsBuffer region, scratch;
        int pending, run; // run: the times it was stopped
        uint[] newest = Array.Empty<uint>();
        bool fresh, disposed, snapshotted;

        internal LiberaGpuPointSetPublish(LiberaGpuPointSetPublishPayload payload)
        {
            this.payload = payload ?? throw new ArgumentNullException(nameof(payload));
            if (payload.regionWords == 0 || payload.scratchWords == 0 || payload.slots == 0)
                throw new InvalidOperationException("A GPU Point Set publish has an empty region.");
            // Here, not in the first step.
            (payload.IsTopology ? LiberaGpuModules.PointSetTopology : LiberaGpuModules.PointSetParticles).Load();
            LiberaGpuModules.PointSetInstall.Load();
            region = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)payload.regionWords, 4);
            region.SetData(new uint[payload.regionWords]);
            scratch = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)payload.scratchWords, 4);
            scratch.SetData(new uint[payload.scratchWords]);
        }

        internal LiberaGpuPointSetPublishPayload Payload => payload;
        internal uint Set => payload.set;
        /// <summary>Tests: the snapshot region (regionWords words).</summary>
        internal GraphicsBuffer Region => region;
        /// <summary>Readbacks requested and regions handed to the host (with the last result).</summary>
        internal int ReadbackRequests { get; private set; }
        internal int HandOffs { get; private set; }
        internal NativeResult LastHandOff { get; private set; } = NativeResult.Ok;

        /// <summary>GpuPointSetParticles over the system's particle buffer (slots particles with the rows of particleLayout), or for Event
        /// Points over its Events buffer (2 x capacity copies). It runs with the next LiberaGpuWork.Run.</summary>
        internal void AddParticles(ComputeBuffer particles, uint particleLayout)
        {
            if (disposed || particles == null || LiberaGpuLayout.ParticleCount(particles, particleLayout) < payload.slots) return;
            LiberaGpuWork.AddPointSet(work, payload, particles, particleLayout, region, scratch);
            snapshotted = true;
        }

        /// <summary>The same at once.</summary>
        internal void SnapshotParticles(ComputeBuffer particles, uint particleLayout)
        {
            LiberaGpuWork.Clear(); // an exception may have left some
            AddParticles(particles, particleLayout);
            LiberaGpuWork.Run();
        }

        /// <summary>GpuPointSetTopology over the points, segments and counters the topology built last step. It runs with the next
        /// LiberaGpuWork.Run.</summary>
        internal void AddTopology(LiberaGpuTopology topology)
        {
            if (disposed || topology == null || !topology.Built || topology.PointCapacity < payload.slots ||
                topology.SegmentCapacity < payload.slots) return;
            LiberaGpuWork.AddPointSet(work, payload, topology.PointsBuffer, topology.SegmentsBuffer, topology.CountersBuffer, region, scratch);
            snapshotted = true;
        }

        /// <summary>GpuPointSetInstall: the region into a reader's World Field data (a reader without the set is untouched).</summary>
        internal void Install(ComputeBuffer worldField)
        {
            if (disposed || !snapshotted || worldField == null) return;
            LiberaGpuWork.Clear();
            LiberaGpuWork.AddInstall(work, payload, region, worldField);
            LiberaGpuWork.Run();
        }

        /// <summary>After this frame's snapshot, while a CPU reader reads the set: an async copy, unless the ring is full.</summary>
        internal void RequestReadback()
        {
            if (disposed || !snapshotted || pending >= Ring || !SystemInfo.supportsAsyncGPUReadback) return; // never wait
            ++pending;
            ++ReadbackRequests;
            var asked = run;
            AsyncGPUReadback.Request(region, request => Received(request, asked));
        }

        /// <summary>#549: the source is switched off and begins anew later: an empty region for the GPU readers and, by the next
        /// Consume, for the CPU's; no region that it had before comes back.</summary>
        internal void Stop()
        {
            if (disposed) return;
            ++run;
            // As the kernels write it for a source with nothing in it (Core gpu_point_set::decode checks this header).
            newest = new uint[payload.regionWords];
            newest[3] = payload.points;
            newest[4] = payload.primitives;
            newest[5] = payload.IsTopology ? 1u : payload.EventKinds == LiberaGpuPointSetPublishPayload.EventLinks ? 2u : payload.StoresValues ? 3u : 0u;
            region.SetData(newest);
            fresh = true;
        }

        void Received(AsyncGPUReadbackRequest request, int asked)
        {
            --pending;
            if (disposed || asked != run || request.hasError) return;
            var data = request.GetData<uint>();
            if (data.Length < payload.regionWords) return;
            if (newest.Length != payload.regionWords) newest = new uint[payload.regionWords];
            for (var index = 0; index < newest.Length; ++index) newest[index] = data[index];
            fresh = true;
        }

        /// <summary>The newest read-back region, once.</summary>
        internal bool Consume(out uint[] words)
        {
            words = newest;
            if (!fresh) return false;
            fresh = false;
            return true;
        }

        internal void RecordHandOff(NativeResult result)
        {
            ++HandOffs;
            LastHandOff = result;
        }

        public void Dispose()
        {
            disposed = true;
            region?.Release();
            scratch?.Release();
            region = scratch = null;
            work.Dispose();
        }
    }
}
