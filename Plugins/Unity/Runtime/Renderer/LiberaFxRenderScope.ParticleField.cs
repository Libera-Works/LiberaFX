using System;
using System.Collections.Generic;

namespace LiberaFx.Unity
{
    // Particle Field sources of a render scope (#120, docs/design/field-kinds.md §10.6): each GPU particle system's
    // gathered grids, read back and handed to the native host for the Particle Field rows they feed.
    internal sealed partial class LiberaFxRenderScope
    {
        // source -> whether the host holds a read-back grid rather than the zero one.
        private readonly Dictionary<uint, bool> particleFieldSources = new Dictionary<uint, bool>();
        private NativeInstance.NativeSpawnableHostBase particleFieldHost;
        private uint[] zeroParticleGrid = Array.Empty<uint>();
        private double[] fieldOrigin; // constant while the scope lives, so it is read once

        // As the Fluid Field: each gather is registered with a zero grid first, so the next advance tells whether its
        // Particle Field takes it; then it gathers and hands fresh grids (2-3 frames late) while taken, and the zero
        // grid again once nobody does.
        private void HandOffParticleFieldSources(NativeInstance.NativeSpawnableHostBase host)
        {
            if (host == null) return;
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu || gpu.ParticleFieldCount == 0) continue;
                var prepared = gpuDrawTransforms[gpu];
                // #92: simulation positions reach the effect-world grid through the system's Draw Matrix.
                // #377: the box counts from where the Fields of the system's effect stand.
                var draw = ReadDrawTransform(host, rootScope, containerId, instanceId, prepared.drawMatrixRowNodeBytes);
                if (fieldOrigin == null)
                {
                    var origin = new double[3];
                    var placed = host.FieldOrigin(rootScope ? null : containerId, rootScope ? 0ul : instanceId, origin);
                    if (placed != NativeResult.Ok)
                        throw new InvalidOperationException("Cannot read where the Fields of GPU particles stand: " + placed + ".");
                    fieldOrigin = origin;
                }
                for (var axis = 0; axis < 3; ++axis) draw[axis, 3] -= (float)fieldOrigin[axis];
                gpu.SetParticleFieldDraw(draw);
                var program = FieldSourceId(prepared.nodeId);
                var stopped = SystemStopped(host, gpu, prepared.nodeId);
                for (var index = 0; index < gpu.ParticleFieldCount; ++index)
                    HandOffParticleField(host, ParticleFieldSourceId(program, gpu.ParticleFieldGather(index).Field),
                        gpu.ParticleFieldGather(index), stopped);
            }
        }

        private void HandOffParticleField(NativeInstance.NativeSpawnableHostBase host, uint source, LiberaGpuParticleFieldGather gather, bool stopped)
        {
            particleFieldHost = host;
            var registered = particleFieldSources.TryGetValue(source, out var flowing);
            var collected = registered && !stopped && host.ParticleFieldSourceCollected(source);
            gather.Enabled = collected;
            var fresh = gather.Consume(out var cells);
            var flows = fresh && collected && cells.Length == gather.Words;
            if (registered && !flows && (collected || !flowing)) return;
            if (!flows)
            {
                if (zeroParticleGrid.Length < gather.Words) zeroParticleGrid = new uint[gather.Words];
                cells = zeroParticleGrid.Length == gather.Words ? zeroParticleGrid : new uint[gather.Words];
            }
            var result = host.SetParticleFieldSource(source, gather.Field, gather.Dims, cells);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Cannot hand GPU particles to a Particle Field: " + result + ".");
            particleFieldSources[source] = flows;
            if (!registered) ScopeFieldSource(host, NativeInstance.NativeSpawnableHostBase.FieldSourceParticleGrid, source);
        }

        // The W6-3 source key of the program mixed with the Field row (FNV-1a), so each gather is its own source.
        private static uint ParticleFieldSourceId(uint program, uint field)
        {
            var hash = program;
            foreach (var value in BitConverter.GetBytes(field)) hash = (hash ^ value) * 16777619u;
            return hash;
        }

        // The scope's instance is gone: its GPU systems stop feeding Particle Fields.
        private void ReleaseParticleFieldSources()
        {
            if (particleFieldHost == null) return;
            try
            {
                foreach (var source in particleFieldSources.Keys) particleFieldHost.SetParticleFieldSource(source, 0, null, null);
            }
            catch (ObjectDisposedException) { }
            particleFieldSources.Clear();
            particleFieldHost = null;
        }
    }
}
