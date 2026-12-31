using System;

namespace LiberaFx.Unity
{
    // GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md §4): after
    // every system's World Field upload and before any system steps, each published set is snapshotted (what the
    // last step left), installed into every GPU system of this scope that has World Field data, and read back for
    // CPU readers only while one reads it.
    internal sealed partial class LiberaFxRenderScope
    {
        // #479: the surfaces whose edges join GPU particles (Surface Edges), sent to the topologies when they change.
        private void ReadTopologySurfaces(NativeInstance.NativeSpawnableHostBase host)
        {
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu) continue;
                for (var index = 0; index < gpu.TopologyCount; ++index)
                {
                    var topology = gpu.Topology(index);
                    if (topology.SurfaceSet < 0) continue;
                    var revision = topology.SurfaceRevision;
                    var result = host.SurfaceRows(rootScope ? null : containerId, rootScope ? 0ul : instanceId, (uint)topology.SurfaceSet,
                        ref revision, out var corners, out var rows);
                    if (result != NativeResult.Ok)
                        throw new InvalidOperationException("Cannot read the surface of a GPU ribbon: " + result + ".");
                    if (rows != null) topology.SetSurface(revision, corners, rows, rows.Length);
                }
            }
        }

        private void PublishGpuPointSets(NativeInstance.NativeSpawnableHostBase host, double delta, bool last)
        {
            var scopeContainer = rootScope ? null : containerId;
            var scopeInstance = rootScope ? 0ul : instanceId;
            var any = false;
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu || gpu.PointSetPublishCount == 0) continue;
                any = true;
                var stopped = gpuDrawTransforms.TryGetValue(gpu, out var prepared) && SystemStopped(host, gpu, prepared.nodeId);
                if (stopped && !gpu.QualityStopped) gpu.StopPointSets(); // #549: its sets are empty from now on
                // Regions read back in earlier frames reach CPU readers before the next advance (2-3 frames late).
                for (var index = 0; index < gpu.PointSetPublishCount; ++index)
                {
                    var publish = gpu.PointSetPublish(index);
                    if (!publish.Consume(out var words) || !host.GpuPointSetReadBack(scopeContainer, scopeInstance, publish.Set)) continue;
                    var result = host.SetGpuPointSet(scopeContainer, scopeInstance, publish.Set, words);
                    publish.RecordHandOff(result);
                    if (result != NativeResult.Ok)
                        throw new InvalidOperationException("Cannot hand a GPU Point Set to its CPU readers: " + result + ".");
                }
                if (stopped) continue;
                // A frame without a step takes no snapshot: that would clear the events before a reader took them.
                if (!gpu.WantsStep(delta)) continue;
                gpu.SnapshotPointSets();
                for (var index = 0; index < gpu.PointSetPublishCount; ++index)
                {
                    var publish = gpu.PointSetPublish(index);
                    if (last && host.GpuPointSetReadBack(scopeContainer, scopeInstance, publish.Set)) publish.RequestReadback();
                }
            }
            if (!any) return;
            foreach (var source in gpuPrograms)
            {
                if (!source) continue;
                for (var index = 0; index < source.PointSetPublishCount; ++index)
                    foreach (var reader in gpuPrograms)
                        if (reader) reader.InstallPointSet(source.PointSetPublish(index));
            }
        }
    }
}
