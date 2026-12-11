using System;

namespace LiberaFx.Unity
{
    // #140 (docs/design/gpu-point-set-sources.md): the Point Sets this program publishes (its particles or a
    // publish-only topology of them) and the install of published regions into its own World Field data.
    public sealed partial class LiberaGpuParticleRuntime
    {
        internal const int WorldFieldGpuWrittenWord = 27; // world_field::pack header: first GPU-written word (0 = none)
        LiberaGpuPointSetPublish[] pointSetPublishes = Array.Empty<LiberaGpuPointSetPublish>();

        /// <summary>The program's validated pointSetPublishes entries (null or empty: publishes none).</summary>
        internal void ConfigurePointSetPublishes(LiberaGpuPointSetPublishPayload[] publishes)
        {
            RejectSelectedMutation();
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
                    if (!publish.IsTopology && publish.slots != (uint)program.capacity)
                        throw new InvalidOperationException("A GPU Particle Points source does not walk the system's capacity.");
                    created[index] = new LiberaGpuPointSetPublish(publish);
                }
            }
            catch
            {
                foreach (var publish in created) publish?.Dispose();
                throw;
            }
            pointSetPublishes = created;
        }

        internal int PointSetPublishCount => pointSetPublishes.Length;
        internal LiberaGpuPointSetPublish PointSetPublish(int index) => pointSetPublishes[index];

        /// <summary>
        /// Snapshots every published set from what the last step left (particles, or the topology built last step).
        /// Called before any system of the scope steps this frame.
        /// </summary>
        internal void SnapshotPointSets()
        {
            if (pointSetPublishes.Length == 0 || !IsConfigured || resources == null) return;
            foreach (var publish in pointSetPublishes)
            {
                if (publish.Payload.IsTopology) publish.SnapshotTopology(topologies[(int)publish.Payload.topology]);
                else
                {
                    resources.MarkSubmitted();
                    publish.SnapshotParticles(resources.particles);
                }
            }
        }

        /// <summary>Copies a snapshot into this system's World Field data (after its upload, before it steps).</summary>
        internal void InstallPointSet(LiberaGpuPointSetPublish publish)
        {
            if (worldFieldWordCount == 0 || worldFieldData == null) return; // no World Field data: no Point Set block
            publish.Install(worldFieldData);
        }

        void ReleasePointSetPublishes()
        {
            foreach (var publish in pointSetPublishes) publish.Dispose();
            pointSetPublishes = Array.Empty<LiberaGpuPointSetPublish>();
        }
    }
}
