using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The "constraints" section of GPU metadata (#108 stage 1, docs/design/constraints.md; Core
    // GpuConstraintMetadata): the XPBD solver settings and where its state lives in each particle's custom words
    // (offsets count 32-bit words). JsonUtility materializes an omitted section with zero values, so a section
    // whose fields are all zero/false counts as absent; any other section must be fully valid.
    [Serializable] public sealed class LiberaGpuConstraintMetadata
    {
        public int pattern, strand, width;
        public bool bend;
        public int iterations, substeps;
        public float compliance, bendCompliance, damping, breakStretch;
        public int idOffset, prevOffset, restOffset, invMassOffset;
        public int scratchFloat4PerParticle;

        public const int MaximumSize = 1000000, MaximumIterations = 32, MaximumSubsteps = 8, ScratchFloat4 = 5;

        // Jacobi passes per step: substeps x iterations Solve dispatches.
        internal int Passes => substeps * iterations;

        internal bool IsEmpty => pattern == 0 && strand == 0 && width == 0 && !bend && iterations == 0 && substeps == 0 &&
            compliance == 0 && bendCompliance == 0 && damping == 0 && breakStretch == 0 && idOffset == 0 && prevOffset == 0 &&
            restOffset == 0 && invMassOffset == 0 && scratchFloat4PerParticle == 0;

        static bool Finite(float value) => !float.IsNaN(value) && !float.IsInfinity(value);

        // The same checks as Unreal's LiberaReadGpuConstraints: Chain/Grid sizes 2-1000000, 1-32 iterations,
        // 1-8 substeps, compliances finite and >= 0, damping 0-1, break stretch 0 or above 1, solver words inside
        // the custom attributes (id 1 word, prev 3, rest 8, InvMass 1) and 5 scratch float4s per particle.
        internal void Validate(int customFloatStride)
        {
            bool Inside(int offset, int words) => offset >= 0 && (long)offset + words <= customFloatStride;
            if (pattern < 0 || pattern > 1 || strand < 2 || strand > MaximumSize || width < 2 || width > MaximumSize ||
                iterations < 1 || iterations > MaximumIterations || substeps < 1 || substeps > MaximumSubsteps ||
                !Finite(compliance) || compliance < 0 || !Finite(bendCompliance) || bendCompliance < 0 ||
                !Finite(damping) || damping < 0 || damping > 1 ||
                !Finite(breakStretch) || breakStretch < 0 || breakStretch != 0 && breakStretch <= 1 ||
                !Inside(idOffset, 1) || !Inside(prevOffset, 3) || !Inside(restOffset, 8) || !Inside(invMassOffset, 1) ||
                scratchFloat4PerParticle != ScratchFloat4)
                throw new ArgumentException("Invalid GPU constraints: Chain/Grid sizes 2-1000000, 1-32 iterations, 1-8 substeps, " +
                    "damping 0-1, break stretch 0 or above 1, and solver words inside the custom attributes.");
        }

        // The particle-system-wide absolute spawn count after this step's spawns (Unreal
        // LiberaGpuConstraintSpawnTotal). The ring cursor equals it modulo capacity; when an outside path moved the
        // cursor, the count is realigned to it.
        internal static uint SpawnTotal(uint previousTotal, uint spawnStart, uint spawnCount, uint capacity)
        {
            if (capacity == 0) return previousTotal;
            var total = unchecked(previousTotal + spawnCount);
            var cursor = (spawnStart % capacity + spawnCount) % capacity;
            if (total % capacity != cursor) total = unchecked(total + (cursor + capacity - total % capacity) % capacity);
            return total;
        }
    }

    // The Shader SDK gpu-constraint kernels (Resources/LiberaGpuConstraint.compute: Begin, Solve, Finish) for one
    // GPU Particle runtime, with its Jacobi scratch (_Positions: 5 x capacity float4). Per simulation step:
    //   Spawn -> Begin (Pass 0) -> Update -> Solve x (substeps x iterations), Pass 0, 1, ... -> Finish (Pass = passes)
    // All dispatches are immediate, so the Pass constant is set before each Dispatch.
    internal sealed class LiberaGpuConstraintPasses : IDisposable
    {
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), CustomDataId = Shader.PropertyToID("_CustomData"),
            PositionsId = Shader.PropertyToID("_Positions"), CapacityId = Shader.PropertyToID("_Capacity"),
            SpawnTotalId = Shader.PropertyToID("_SpawnTotal"), CustomStrideId = Shader.PropertyToID("_CustomStride"),
            IdOffsetId = Shader.PropertyToID("_IdOffset"), PrevOffsetId = Shader.PropertyToID("_PrevOffset"),
            RestOffsetId = Shader.PropertyToID("_RestOffset"), InvMassOffsetId = Shader.PropertyToID("_InvMassOffset"),
            PatternId = Shader.PropertyToID("_Pattern"), StrandId = Shader.PropertyToID("_Strand"),
            WidthId = Shader.PropertyToID("_Width"), BendId = Shader.PropertyToID("_Bend"), PassId = Shader.PropertyToID("_Pass"),
            DeltaTimeId = Shader.PropertyToID("_DeltaTime"), SubstepTimeId = Shader.PropertyToID("_SubstepTime"),
            ComplianceId = Shader.PropertyToID("_Compliance"), BendComplianceId = Shader.PropertyToID("_BendCompliance"),
            DampingId = Shader.PropertyToID("_Damping"), BreakStretchId = Shader.PropertyToID("_BreakStretch"),
            RelaxationId = Shader.PropertyToID("_Relaxation"), IterationsId = Shader.PropertyToID("_Iterations"),
            SubstepsId = Shader.PropertyToID("_Substeps");

        readonly LiberaGpuConstraintMetadata settings;
        readonly int groups;
        readonly ComputeShader shader;
        readonly int begin, solve, finish;
        readonly ComputeBuffer positions;
        bool disposed;

        internal LiberaGpuConstraintPasses(LiberaGpuConstraintMetadata settings, int capacity, int customStride)
        {
            if (settings == null) throw new ArgumentNullException(nameof(settings));
            if (capacity <= 0 || customStride <= 0) throw new ArgumentException("GPU constraints need particles and custom words.");
            this.settings = settings;
            groups = (capacity + 63) / 64;
            var source = Resources.Load<ComputeShader>("LiberaGpuConstraint");
            if (source == null || !source.HasKernel("Begin") || !source.HasKernel("Solve") || !source.HasKernel("Finish"))
                throw new InvalidOperationException("The GPU constraint shader (Resources/LiberaGpuConstraint.compute) is missing.");
            try
            {
                shader = UnityEngine.Object.Instantiate(source);
                begin = shader.FindKernel("Begin");
                solve = shader.FindKernel("Solve");
                finish = shader.FindKernel("Finish");
                positions = new ComputeBuffer(checked(Math.Max(LiberaGpuConstraintMetadata.ScratchFloat4 * capacity, LiberaGpuConstraintMetadata.ScratchFloat4)), 16);
                shader.SetBuffer(begin, PositionsId, positions);
                shader.SetBuffer(solve, PositionsId, positions);
                shader.SetBuffer(finish, PositionsId, positions);
                // Constants that never change for this program.
                shader.SetInt(CapacityId, capacity);
                shader.SetInt(CustomStrideId, customStride);
                shader.SetInt(IdOffsetId, settings.idOffset);
                shader.SetInt(PrevOffsetId, settings.prevOffset);
                shader.SetInt(RestOffsetId, settings.restOffset);
                shader.SetInt(InvMassOffsetId, settings.invMassOffset);
                shader.SetInt(PatternId, settings.pattern);
                shader.SetInt(StrandId, settings.strand);
                shader.SetInt(WidthId, settings.width);
                shader.SetInt(BendId, settings.bend ? 1 : 0);
                shader.SetFloat(ComplianceId, settings.compliance);
                shader.SetFloat(BendComplianceId, settings.bendCompliance);
                shader.SetFloat(DampingId, settings.damping);
                shader.SetFloat(BreakStretchId, settings.breakStretch);
                shader.SetFloat(RelaxationId, 1.5f); // GpuConstraints.Relaxation
                shader.SetInt(IterationsId, settings.iterations);
                shader.SetInt(SubstepsId, settings.substeps);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        // Binds this step's particle and custom-data buffers (the interpreter's) and the step constants.
        void Bind(ComputeBuffer particles, ComputeBuffer custom, uint spawnTotal, float deltaTime)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaGpuConstraintPasses));
            // No per-step allocations: the interpreter's steps are allocation-free.
            BindBuffers(begin, particles, custom);
            BindBuffers(solve, particles, custom);
            BindBuffers(finish, particles, custom);
            shader.SetInt(SpawnTotalId, unchecked((int)spawnTotal));
            shader.SetFloat(DeltaTimeId, deltaTime);
            shader.SetFloat(SubstepTimeId, settings.substeps > 0 ? deltaTime / settings.substeps : deltaTime);
        }

        void BindBuffers(int kernel, ComputeBuffer particles, ComputeBuffer custom)
        {
            shader.SetBuffer(kernel, ParticlesId, particles);
            shader.SetBuffer(kernel, CustomDataId, custom);
        }

        // Between the Spawn and Update interpreter dispatches.
        internal void Begin(ComputeBuffer particles, ComputeBuffer custom, uint spawnTotal)
        {
            Bind(particles, custom, spawnTotal, 0);
            shader.SetInt(PassId, 0);
            shader.Dispatch(begin, groups, 1, 1);
        }

        // After the Update interpreter dispatch: Solve x passes, then Finish.
        internal void Solve(ComputeBuffer particles, ComputeBuffer custom, uint spawnTotal, float deltaTime)
        {
            var passes = settings.Passes;
            if (passes <= 0) return;
            Bind(particles, custom, spawnTotal, deltaTime);
            for (var pass = 0; pass < passes; ++pass)
            {
                shader.SetInt(PassId, pass);
                shader.Dispatch(solve, groups, 1, 1);
            }
            shader.SetInt(PassId, passes);
            shader.Dispatch(finish, groups, 1, 1);
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            positions?.Release();
            if (shader != null)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
                else UnityEngine.Object.DestroyImmediate(shader);
            }
        }
    }
}
