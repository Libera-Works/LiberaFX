using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #140 (docs/design/gpu-point-set-sources.md): the Point Sets this program publishes (its particles or a
    // publish-only topology of them) and the install of published regions into its own World Field data.
    public sealed partial class LiberaGpuParticleRuntime
    {
        internal const int WorldFieldGpuWrittenWord = 27; // world_field::pack header: first GPU-written word (0 = none)
        LiberaGpuPointSetPublish[] pointSetPublishes = Array.Empty<LiberaGpuPointSetPublish>();
        // #175 GPU Event Points: 2 x capacity copies the steps record (Emit Event, then deaths) when a publish has events;
        // #193 with broken links 8 x capacity more, which the Constraint writes.
        ComputeBuffer events;

        /// <summary>The program's validated pointSetPublishes entries (null or empty: publishes none).</summary>
        internal void ConfigurePointSetPublishes(LiberaGpuPointSetPublishPayload[] publishes, in LiberaGpuSourceScope scope)
        {
            ReleasePointSetPublishes();
            if (publishes == null || publishes.Length == 0) return;
            var created = new LiberaGpuPointSetPublish[publishes.Length];
            try
            {
                for (var index = 0; index < publishes.Length; ++index)
                {
                    var publish = publishes[index];
                    if (publish.IsTopology && (publish.topology >= topologies.Count || !topologies[(int)publish.topology].PublishOnly))
                        throw new InvalidOperationException("A GPU Topology Points source names no publish-only topology draw.");
                    if (!publish.IsTopology && publish.slots != (uint)(program.capacity * publish.Copies))
                        throw new InvalidOperationException("A GPU Particle Points source does not walk the system's capacity.");
                    var source = LiberaGpuSource.Of(scope, gpuProgram.Payload, LiberaNative.LIBERA_GPU_SOURCE_OF_PROGRAM, gpuProgram.Index,
                        LiberaNative.LIBERA_GPU_SOURCE_POINT_SET, (uint)index);
                    try { created[index] = new LiberaGpuPointSetPublish(publish, source); }
                    catch { source?.Dispose(); throw; }
                }
            }
            catch
            {
                foreach (var publish in created) publish?.Dispose();
                throw;
            }
            pointSetPublishes = created;
            var copies = 0;
            foreach (var publish in publishes)
                if (publish.EventKinds != 0) copies = Math.Max(copies, publish.Copies);
            if (copies != 0)
            {
                events = LiberaGpuLayout.NewParticles(checked(program.capacity * copies), LiberaGpuLayout.FullLayout);
                events.SetData(new byte[checked(events.count * LiberaGpuLayout.RowStride)]);
            }
        }

        internal int PointSetPublishCount => pointSetPublishes.Length;
        internal LiberaGpuPointSetPublish PointSetPublish(int index) => pointSetPublishes[index];

        /// <summary>
        /// Snapshots every published set from what the last step left (particles, or the topology built last step).
        /// Called before any system of the scope steps this frame. last: the last step of the frame. stopped (#549): the system is switched off and
        /// begins anew later: the list only empties the regions, for the readers on the GPU; Core has told those on the CPU.
        /// </summary>
        internal void SnapshotPointSets(bool last = false, bool stopped = false)
        {
            if (pointSetPublishes.Length == 0 || !IsConfigured || resources == null) return;
            LiberaGpuWork.Clear(); // an exception may have left some
            foreach (var publish in pointSetPublishes)
            {
                if (publish.Payload.IsTopology)
                {
                    var topology = topologies[(int)publish.Payload.topology];
                    publish.AddTopology(topology, last, stopped);
                    if (stopped) topology.Forget();
                }
                else
                {
                    resources.MarkSubmitted();
                    if (publish.Payload.EventKinds != 0) publish.AddParticles(events, LiberaGpuLayout.FullLayout, last);
                    else publish.AddParticles(resources.particles, program.particleLayout, last);
                }
            }
            if (events != null) LiberaGpuWork.AddEventsClear(work, simulate, events); // #175: the snapshots read the last frame's; this frame's steps start from none
            LiberaGpuWork.Run();
        }

        /// <summary>Tests (#175): snapshots one Event Points publish from the copies the last step recorded (without the
        /// per-frame clear) and reads those copies back, so a test compares the region with Core's reference.</summary>
        internal void SnapshotEventsForTest(LiberaGpuPointSetPublish publish, LiberaGpuParticle[] copies)
        {
            if (events == null || publish.Payload.EventKinds == 0 || copies.Length != LiberaGpuLayout.ParticleCount(events, LiberaGpuLayout.FullLayout))
                throw new InvalidOperationException("The system records no Event Points of this size.");
            LiberaGpuWork.Clear();
            publish.AddParticles(events, LiberaGpuLayout.FullLayout);
            LiberaGpuWork.Run();
            events.GetData(copies);
        }

        // The Events buffer the simulation binds: the system's copies (packets that record events index 2 x capacity of
        // them), or the one-copy stand-in.
        ComputeBuffer EventsBinding => events ?? LiberaGpuWork.NoEvents;

        /// <summary>Copies a snapshot into this system's World Field data (after its upload, before it steps).</summary>
        internal void InstallPointSet(LiberaGpuPointSetPublish publish)
        {
            if (worldFieldWordCount == 0 || worldFieldData == null) return; // no World Field data: no Point Set block
            publish.Install(worldFieldData);
            // #212: the next step takes the installed events. The spray of water comes before each fixed step (#399), other sets once a
            // frame: a set that the spawn does not read must not make it take the same events again.
            if (publish.Set == eventSpawnSet) eventSpawnInstalled = true;
        }

        void ReleasePointSetPublishes()
        {
            foreach (var publish in pointSetPublishes) publish.Dispose();
            pointSetPublishes = Array.Empty<LiberaGpuPointSetPublish>();
            events?.Release();
            events = null;
        }
    }
}
