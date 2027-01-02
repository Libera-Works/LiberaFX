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
                    if (fluid.StepOrder == step && !fluid.Stopped)
                    {
                        fluid.Step(delta);
                        if (fluid.HeldBack) memory.HeldBack(fluid.GridKey);
                        fluid.HeldBack = false;
                    }
                foreach (var volume in volumePrograms)
                    if (volume.StepOrder == step && !volume.Stopped)
                    {
                        volume.Step(delta);
                        if (volume.HeldBack) memory.HeldBack(volume.GridKey);
                        volume.HeldBack = false;
                    }
            }
            InstallSpray();
        }

        // #399: what the water threw in this step, into every GPU particle system of the scope before it steps.
        private void InstallSpray()
        {
            foreach (var volume in volumePrograms)
                foreach (var events in volume.SurfaceEvents)
                    foreach (var reader in gpuPrograms)
                        if (reader.Exists) reader.InstallPointSet(events.Publish);
        }

        // #391: a fluid whose row is off at the quality tier or Feature Level is stopped, as a GPU particle that is set to Stop.
        private void HoldStoppedFluids(NativeInstance.NativeSpawnableHostBase host)
        {
            foreach (var fluid in fluidPrograms) fluid.HoldStopped(FluidStopped(host, fluid.NodeId));
            foreach (var volume in volumePrograms) volume.HoldStopped(FluidStopped(host, volume.NodeId));
        }

        private readonly Dictionary<string, byte[]> fluidIds = new Dictionary<string, byte[]>();
        private bool FluidStopped(NativeInstance.NativeSpawnableHostBase host, string nodeId)
        {
            if (!fluidIds.TryGetValue(nodeId, out var id)) fluidIds[nodeId] = id = new NativeSignal(nodeId).Id;
            return host.GpuSystemStopped(rootScope ? null : containerId, id);
        }

        // The Fields that push the fluids, as of this frame's advance.
        private void ReadVolumeFields(NativeInstance.NativeSpawnableHostBase host)
        {
            if (volumePrograms.Count == 0) return;
            if (volumePrograms.Exists(volume => volume.UsesWorldFields))
            {
                var fields = host.WorldFieldGpuData(rootScope ? null : containerId, rootScope ? 0 : instanceId, -1, ref worldFieldWords, out var fieldWords);
                if (fields != NativeResult.Ok)
                    throw new InvalidOperationException("Cannot read the World Fields of a Fluid 3D: " + fields + ".");
                foreach (var volume in volumePrograms) volume.SetWorldFieldData(worldFieldWords, fieldWords);
            }
        }
    }
}
