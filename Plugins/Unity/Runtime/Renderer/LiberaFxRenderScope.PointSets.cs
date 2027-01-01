using System;

namespace LiberaFx.Unity
{
    // GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md §4): after
    // every system's World Field upload and before any system steps, each published set is snapshotted (what the
    // last step left), installed into every GPU system of this scope that has World Field data, and read back by
    // Core for readers on the CPU (LiberaGpuSource).
    internal sealed partial class LiberaFxRenderScope
    {
        // #479: the surfaces whose edges join GPU particles (Surface Edges), sent to the topologies when they change.
        private void ReadTopologySurfaces(NativeInstance.NativeSpawnableHostBase host)
        {
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu.Exists) continue;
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

        private unsafe void PublishGpuPointSets(NativeGpuFrame* frame, uint round)
        {
            var any = false;
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu.Exists || gpu.PointSetPublishCount == 0) continue;
                any = true;
                var step = gpu.FrameSystem.Step(frame, round);
                if (step != null && (step->flags & LiberaNative.LIBERA_GPU_FRAME_SNAPSHOT) != 0)
                    gpu.SnapshotPointSets((step->flags & LiberaNative.LIBERA_GPU_FRAME_LAST) != 0);
            }
            if (!any) return;
            foreach (var source in gpuPrograms)
            {
                if (!source.Exists) continue;
                for (var index = 0; index < source.PointSetPublishCount; ++index)
                    foreach (var reader in gpuPrograms)
                        if (reader.Exists) reader.InstallPointSet(source.PointSetPublish(index));
            }
        }
    }
}
