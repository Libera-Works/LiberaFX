using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #120 (field-kinds.md §10.6): the Particle Fields this program's particles feed, gathered and read back after
    // each step while a Field takes them.
    public sealed partial class LiberaGpuParticleRuntime
    {
        LiberaGpuParticleFieldGather[] particleFieldGathers = Array.Empty<LiberaGpuParticleFieldGather>();

        /// <summary>The program's validated particleFields entries (null or empty: feeds none).</summary>
        internal void ConfigureParticleFields(LiberaGpuParticleFieldPayload[] fields)
        {
            RejectSelectedMutation();
            ReleaseParticleFieldGathers();
            if (fields == null || fields.Length == 0) return;
            var gathers = new LiberaGpuParticleFieldGather[fields.Length];
            try
            {
                for (var index = 0; index < fields.Length; ++index) gathers[index] = new LiberaGpuParticleFieldGather(fields[index]);
            }
            catch
            {
                foreach (var gather in gathers) gather?.Dispose();
                throw;
            }
            particleFieldGathers = gathers;
        }

        internal int ParticleFieldCount => particleFieldGathers.Length;
        internal LiberaGpuParticleFieldGather ParticleFieldGather(int index) => particleFieldGathers[index];

        /// <summary>Each gather's grid rows follow the system's Draw Matrix (effect space).</summary>
        internal void SetParticleFieldDraw(Matrix4x4 draw)
        {
            foreach (var gather in particleFieldGathers)
                if (!gather.SetGridFromSimulation(draw))
                    throw new InvalidOperationException("A GPU Draw Matrix cannot place a Particle Field gather (not finite).");
        }

        void GatherParticleFields(LiberaGpuParticleResources state)
        {
            foreach (var gather in particleFieldGathers)
                gather.Step(state.particles, state.custom, program.capacity, program.customFloatStride);
        }

        void ReleaseParticleFieldGathers()
        {
            foreach (var gather in particleFieldGathers) gather.Dispose();
            particleFieldGathers = Array.Empty<LiberaGpuParticleFieldGather>();
        }
    }
}
