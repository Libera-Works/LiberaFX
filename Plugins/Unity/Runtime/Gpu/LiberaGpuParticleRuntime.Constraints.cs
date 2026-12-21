using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // GPU constraint solver (#108, #193, docs/design/constraints.md): when the program's metadata has a
    // "constraints" section, every simulation step runs the Shader SDK gpu-constraint kernels around the Update
    // interpreter dispatch (DispatchSimulation): Spawn -> Begin -> Update -> Solve x passes -> Finish, on the same
    // particle and custom-data buffers, so Topology, Field readback and every renderer see constrained positions;
    // after BuildTopologies, Reset -> Gather -> Link turn the link topologies into the next step's link slots.
    public sealed partial class LiberaGpuParticleRuntime
    {
        LiberaGpuConstraintPasses constraintPasses;
        // Particles spawned since the simulation (re)started, including the last step's spawns.
        uint constraintSpawnTotal;

        internal bool HasConstraints => constraintPasses != null;

        // Configure: the kernels and scratch of a program with constraints (null without); the caller adopts or
        // disposes the result.
        static LiberaGpuConstraintPasses CreateConstraintPasses(LiberaGpuMetadata metadata) =>
            metadata.constraints == null ? null
                : new LiberaGpuConstraintPasses(metadata.constraints, metadata.capacity, metadata.customFloatStride);

        void AdoptConstraintPasses(LiberaGpuConstraintPasses next)
        {
            ReleaseConstraints();
            constraintPasses = next;
            constraintSpawnTotal = 0;
        }

        // The absolute spawn count after this step's spawns, kept by the runtime.
        uint AdvanceConstraintSpawnTotal(uint spawnStart, uint spawnCount)
        {
            constraintSpawnTotal = LiberaGpuConstraintMetadata.SpawnTotal(constraintSpawnTotal, spawnStart, spawnCount,
                (uint)program.capacity);
            return constraintSpawnTotal;
        }

        // Recorded (selected/inactive) frames run only the interpreter; they would skip the solver.
        void RejectConstraintRecording()
        {
            if (constraintPasses != null)
                throw new NotSupportedException("Recorded GPU frames do not run the constraint solver yet.");
        }

        void ReleaseConstraints()
        {
            constraintPasses?.Dispose();
            constraintPasses = null;
            constraintSpawnTotal = 0;
        }
    }
}
