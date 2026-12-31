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
        private void StepFluids(NativeInstance.NativeSpawnableHostBase host, double delta)
        {
            HoldStoppedFluids(host);
            var last = 0u;
            foreach (var fluid in fluidPrograms) last = Math.Max(last, fluid.StepOrder);
            foreach (var volume in volumePrograms) last = Math.Max(last, volume.StepOrder);
            for (var step = 0u; step <= last; ++step)
            {
                foreach (var fluid in fluidPrograms)
                    if (fluid.StepOrder == step && !fluid.Stopped) fluid.Step(delta);
                foreach (var volume in volumePrograms)
                    if (volume.StepOrder == step && !volume.Stopped) volume.Step(delta);
            }
            InstallSpray();
        }

        // #399: what the water threw in this step, into every GPU particle system of the scope before it steps.
        private void InstallSpray()
        {
            foreach (var volume in volumePrograms)
                foreach (var events in volume.SurfaceEvents)
                    foreach (var reader in gpuPrograms)
                        if (reader) reader.InstallPointSet(events.Publish);
        }

        // #391: a fluid whose row is off at the quality tier or Feature Level is stopped, as a GPU particle that is set to Stop.
        private void HoldStoppedFluids(NativeInstance.NativeSpawnableHostBase host)
        {
            if (host == null) return;
            foreach (var fluid in fluidPrograms) fluid.HoldStopped(FluidStopped(host, fluid.NodeId));
            foreach (var volume in volumePrograms) volume.HoldStopped(FluidStopped(host, volume.NodeId));
        }

        private readonly Dictionary<string, byte[]> fluidIds = new Dictionary<string, byte[]>();
        private bool FluidStopped(NativeInstance.NativeSpawnableHostBase host, string nodeId)
        {
            if (!fluidIds.TryGetValue(nodeId, out var id)) fluidIds[nodeId] = id = new NativeSignal(nodeId).Id;
            return host.GpuSystemStopped(rootScope ? null : containerId, id);
        }

        // domain -> world: the coordinate basis times the Draw Matrix (identity when unconnected). The owner's
        // transform is never applied implicitly.
        private void ApplyVolumes(NativeInstance.NativeSpawnableHostBase host)
        {
            if (host == null || volumePrograms.Count == 0) return;
            if (volumePrograms.Exists(volume => volume.UsesWorldFields))
            {
                var fields = host.WorldFieldGpuData(rootScope ? null : containerId, rootScope ? 0 : instanceId, -1, ref worldFieldWords, out var fieldWords);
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
                var collected = registered && !volume.Stopped && host.GpuFieldSourceCollected(source);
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
