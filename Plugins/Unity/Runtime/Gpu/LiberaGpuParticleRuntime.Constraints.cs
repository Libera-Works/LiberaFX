using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // GPU constraint solver (#108, #193, #469, docs/design/constraint-domain.md): when the program's metadata has
    // "constraints", every simulation step runs the Shader SDK gpu-constraint kernels around the Update interpreter dispatch
    // (DispatchSimulation), on the same particle and custom-data buffers, so Topology, Field readback and every renderer see
    // constrained positions: Spawn -> Begin -> links of the first Constraint -> Update -> its Solve x passes -> Finish, then for each further
    // Constraint its links, Solve and Finish. Links: the link topologies of its group are built where the particles are now.
    public sealed partial class LiberaGpuParticleRuntime
    {
        LiberaGpuConstraintPasses constraintPasses;
        // Particles spawned since the simulation (re)started, including the last step's spawns.
        uint constraintSpawnTotal;

        internal bool HasConstraints => constraintPasses != null;

        // Configure: the kernels and scratch of a program with constraints (null without); the caller adopts or
        // disposes the result.
        static LiberaGpuConstraintPasses CreateConstraintPasses(LiberaGpuMetadata metadata) =>
            metadata.constraints.Length == 0 ? null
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

        // The topologies between Constraint `constraint` and the one above it, then its links.
        void LinkConstraint(LiberaGpuParticleResources state, int constraint)
        {
            foreach (var topology in topologies)
                if (topology.Links != 0 && topology.Group == constraint)
                    topology.Build(state.particles, program.capacity, elapsed, drawRows, null, effectToWorld, qualityTier, finish, LiberaGpuTopologyStage.All);
            constraintPasses.Link(constraint, topologies);
        }

        void RunConstraints(LiberaGpuParticleResources state)
        {
            for (var constraint = 0; constraint < constraintPasses.Count; ++constraint)
            {
                if (constraint > 0) LinkConstraint(state, constraint);
                constraintPasses.Solve(constraint);
            }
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
