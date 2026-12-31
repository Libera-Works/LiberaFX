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
    /// Scan, Write) and installed into every reader's World Field data (GpuPointSetInstall). Core reads it back for the readers on the CPU
    /// (LiberaGpuSource).
    /// </summary>
    internal sealed class LiberaGpuPointSetPublish : IDisposable
    {
        readonly LiberaGpuPointSetPublishPayload payload;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the lists make none for it
        GraphicsBuffer region, scratch;
        readonly LiberaGpuSource source; // null: only the GPU reads it
        bool snapshotted;

        // It owns the source.
        internal LiberaGpuPointSetPublish(LiberaGpuPointSetPublishPayload payload, LiberaGpuSource source = null)
        {
            this.source = source;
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
        /// <summary>Tests: the copies that came back to the CPU, and those on their way.</summary>
        internal NativeGpuSourceState State => source?.State ?? default;

        /// <summary>GpuPointSetParticles over the system's particle buffer (slots particles with the rows of particleLayout), or for Event
        /// Points over its Events buffer (2 x capacity copies). It runs with the next LiberaGpuWork.Run. last: the last step of the frame, which
        /// is read back while a reader on the CPU wants it.</summary>
        internal void AddParticles(ComputeBuffer particles, uint particleLayout, bool last = false)
        {
            if (region == null || particles == null || LiberaGpuLayout.ParticleCount(particles, particleLayout) < payload.slots) return;
            ref var item = ref LiberaGpuWork.AddPointSet(work, payload, source, region, scratch);
            item.particles = LiberaGpuWork.Give(particles);
            item.particleLayout = particleLayout;
            item.last = last ? 1u : 0u;
            snapshotted = true;
        }

        /// <summary>GpuPointSetTopology over the points, segments and counters the topology built last step, in the same way. stopped: the
        /// list empties the region and reads nothing.</summary>
        internal void AddTopology(LiberaGpuTopology topology, bool last, bool stopped)
        {
            if (region == null || !stopped && (!topology.Built || topology.SegmentCapacity < payload.slots)) return;
            ref var item = ref LiberaGpuWork.AddPointSet(work, payload, source, region, scratch);
            item.points = LiberaGpuWork.Give(topology.PointsBuffer);
            item.segments = LiberaGpuWork.Give(topology.SegmentsBuffer);
            item.counters = LiberaGpuWork.Give(topology.CountersBuffer);
            item.last = last ? 1u : 0u;
            snapshotted = true;
        }

        /// <summary>GpuPointSetInstall: the region into a reader's World Field data (a reader without the set is untouched).</summary>
        internal void Install(ComputeBuffer worldField)
        {
            if (region == null || !snapshotted || worldField == null) return;
            LiberaGpuWork.Clear();
            LiberaGpuWork.AddInstall(work, payload, region, worldField);
            LiberaGpuWork.Run();
        }

        public void Dispose()
        {
            source?.Dispose();
            region?.Release();
            scratch?.Release();
            region = scratch = null;
            work.Dispose();
        }
    }
}
