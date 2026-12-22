using System;

namespace LiberaFx.Unity
{
    // GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md §4): after
    // every system's World Field upload and before any system steps, each published set is snapshotted (what the
    // last step left), installed into every GPU system of this scope that has World Field data, and read back for
    // CPU readers only while one reads it.
    internal sealed partial class LiberaFxRenderScope
    {
        private void PublishGpuPointSets(NativeInstance.NativeSpawnableHostBase host)
        {
            var scopeContainer = rootScope ? null : containerId;
            var scopeInstance = rootScope ? 0ul : instanceId;
            var any = false;
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu || gpu.PointSetPublishCount == 0) continue;
                any = true;
                // Regions read back in earlier frames reach CPU readers before the next advance (2-3 frames late).
                for (var index = 0; index < gpu.PointSetPublishCount; ++index)
                {
                    var publish = gpu.PointSetPublish(index);
                    if (!publish.Consume(out var words)) continue;
                    var result = host.SetGpuPointSet(scopeContainer, scopeInstance, publish.Set, words);
                    publish.RecordHandOff(result);
                    if (result != NativeResult.Ok)
                        throw new InvalidOperationException("Cannot hand a GPU Point Set to its CPU readers: " + result + ".");
                }
                gpu.SnapshotPointSets();
                for (var index = 0; index < gpu.PointSetPublishCount; ++index)
                {
                    var publish = gpu.PointSetPublish(index);
                    if (host.GpuPointSetReadBack(scopeContainer, scopeInstance, publish.Set)) publish.RequestReadback();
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
