using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Fluid 3D volumes of a render scope (docs/design/fluid-3d.md): placement, pushing Fields, Local Field
    // lookup for GPU particle volume fields and World Field publication through Collect.
    internal sealed partial class LiberaFxRenderScope
    {
        private readonly List<LiberaFluid3DInstance> volumePrograms = new List<LiberaFluid3DInstance>();
        internal IReadOnlyList<LiberaFluid3DInstance> VolumesForDiagnostics => volumePrograms;

        // Each fluid after those that push it, whether they are flat or not (docs/design/fluid-fields.md section 6).
        private void StepFluids(double delta)
        {
            var last = 0u;
            foreach (var fluid in fluidPrograms) last = Math.Max(last, fluid.StepOrder);
            foreach (var volume in volumePrograms) last = Math.Max(last, volume.StepOrder);
            for (var step = 0u; step <= last; ++step)
            {
                foreach (var fluid in fluidPrograms)
                    if (fluid.StepOrder == step) fluid.Step(delta);
                foreach (var volume in volumePrograms)
                    if (volume.StepOrder == step) volume.Step(delta);
            }
        }

        // This scope's volume, else the nearest ancestor scope's (Local Field).
        private bool TryGetVolume(string nodeId, out LiberaFluid3DInstance volume)
        {
            volume = volumePrograms.Find(item => item.NodeId == nodeId);
            if (volume != null) return true;
            if (parentScopes == null || findScope == null) return false;
            var parentInstance = parentInstanceId;
            foreach (var container in parentScopes)
            {
                var parent = findScope(container, parentInstance);
                if (parent == null) return false;
                volume = parent.volumePrograms.Find(item => item.NodeId == nodeId);
                if (volume != null) return true;
                parentInstance = parent.parentInstanceId;
            }
            return false;
        }

        // domain -> world: the coordinate basis times the Draw Matrix (identity when unconnected). The owner's
        // transform is never applied implicitly.
        private void ApplyVolumes(NativeInstance.NativeSpawnableHostBase host)
        {
            if (host == null || volumePrograms.Count == 0) return;
            if (volumePrograms.Exists(volume => volume.UsesWorldFields))
            {
                var fields = host.WorldFieldGpuData(rootScope ? null : containerId, rootScope ? 0 : instanceId, ref worldFieldWords, out var fieldWords);
                if (fields != NativeResult.Ok)
                    throw new InvalidOperationException("Cannot read the World Fields of a Fluid 3D: " + fields + ".");
                foreach (var volume in volumePrograms) volume.SetWorldFieldData(worldFieldWords, fieldWords);
            }
            var effectToWorld = host.EffectToHostMatrix();
            var shown = owner && owner.gameObject.activeInHierarchy;
            foreach (var volume in volumePrograms)
                volume.UpdateTransform(effectToWorld * ReadDrawTransform(host, rootScope, containerId, instanceId, volume.DrawRows),
                    effectToWorld, shown);
        }

        // As the GPU particle systems: register, enable Collect while a Field takes the tags, hand fresh points over.
        private void HandOffVolumeFieldSources(NativeInstance.NativeSpawnableHostBase host)
        {
            if (host == null) return;
            foreach (var volume in volumePrograms)
            {
                if (volume.FieldReadback == null) continue;
                var source = FieldSourceId(volume.NodeId);
                fieldSourceHost = host;
                var registered = fieldSources.TryGetValue(source, out var hasPoints);
                var collected = registered && host.GpuFieldSourceCollected(source);
                volume.FieldReadback.Enabled = collected;
                var fresh = volume.FieldReadback.Consume(out var points, out var ids);
                if (registered && !(fresh && collected) && (collected || !hasPoints)) continue;
                if (!collected)
                {
                    points = Array.Empty<double>();
                    ids = Array.Empty<ulong>();
                }
                var result = host.SetGpuFieldSource(source, volume.FieldSource.tags, points, ids);
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("Cannot hand a Fluid 3D to the World Field: " + result + ".");
                fieldSources[source] = ids.Length != 0;
                if (!registered) ScopeFieldSource(host, NativeInstance.NativeSpawnableHostBase.FieldSourceGpuPoints, source);
            }
        }
    }
}
