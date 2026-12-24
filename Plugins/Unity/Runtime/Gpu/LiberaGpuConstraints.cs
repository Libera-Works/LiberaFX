using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // One entry of the "constraints" of GPU metadata (#108, #193, #469, docs/design/constraint-domain.md; Core
    // GpuConstraintMetadata, read and checked by libera_gpu_payload_constraints), in the order they run: the XPBD solver settings and where
    // its state lives in each particle's custom words (offsets count 32-bit words; restScaleOffset and tensionOffset
    // are 0xffffffff without the attribute). The links come from the program's link topology draws that name this Constraint; linkOffset and restOffset are
    // its own, the other words belong to the particle.
    public sealed class LiberaGpuConstraintMetadata
    {
        public int iterations, substeps;
        public float compliance, bendCompliance, damping, breakStretch;
        public float collideRadius, collideFriction; // for all shapes: metres, and the share of the sliding a substep takes
        public Vector4[] shapes = Array.Empty<Vector4>(); // Constraint Shapes: center and kind, then the size, each
        public int idOffset, prevOffset, linkOffset, restOffset, invMassOffset;
        public uint restScaleOffset = uint.MaxValue, tensionOffset = uint.MaxValue;
        public int scratchFloat4PerParticle;

        public const int ScratchFloat4 = 5;
        // The Links buffer: a header of 4 words, then 9 a particle (GpuConstraints.LinkHeaderWords / LinkWordsPerParticle).
        public const int LinkHeaderWords = 4, LinkWordsPerParticle = 9;

        // Jacobi passes per step: substeps x iterations Solve dispatches.
        internal int Passes => substeps * iterations;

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

    // The Shader SDK gpu-constraint kernels (Resources/LiberaGpuConstraint.compute: Begin, Solve, Finish, Reset, Gather,
    // Link) for one GPU Particle runtime, with the Jacobi scratch (_Positions: 5 x capacity float4) and the gathered
    // links (_Links), which its Constraints share: each uses them up before the next one. Per simulation step:
    //   Spawn -> Begin (Pass 0) -> the links of Constraint 0 -> Update -> Constraint 0 -> the links of Constraint 1 -> Constraint 1 ...
    //   links: the link topologies built here (LiberaGpuParticleRuntime.Constraints.cs) -> Reset -> Gather (each draw of this Constraint) -> Link
    //   Constraint: Solve x (substeps x iterations), Pass 0, 1, ... -> Finish (Pass = passes).
    // All dispatches are immediate, so the constants are set before each Dispatch.
    internal sealed class LiberaGpuConstraintPasses : IDisposable
    {
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), CustomDataId = Shader.PropertyToID("_CustomData"),
            PositionsId = Shader.PropertyToID("_Positions"), LinksId = Shader.PropertyToID("_Links"),
            TopologyPointsId = Shader.PropertyToID("_TopologyPoints"), TopologySegmentsId = Shader.PropertyToID("_TopologySegments"),
            TopologyCountersId = Shader.PropertyToID("_TopologyCounters"), CapacityId = Shader.PropertyToID("_Capacity"),
            SpawnTotalId = Shader.PropertyToID("_SpawnTotal"), CustomStrideId = Shader.PropertyToID("_CustomStride"),
            IdOffsetId = Shader.PropertyToID("_IdOffset"), PrevOffsetId = Shader.PropertyToID("_PrevOffset"),
            RestOffsetId = Shader.PropertyToID("_RestOffset"), InvMassOffsetId = Shader.PropertyToID("_InvMassOffset"),
            LinkOffsetId = Shader.PropertyToID("_LinkOffset"), RestScaleOffsetId = Shader.PropertyToID("_RestScaleOffset"),
            TensionOffsetId = Shader.PropertyToID("_TensionOffset"), PassId = Shader.PropertyToID("_Pass"),
            LinkClassId = Shader.PropertyToID("_LinkClass"), SegmentCapacityId = Shader.PropertyToID("_SegmentCapacity"),
            PointCapacityId = Shader.PropertyToID("_PointCapacity"),
            DeltaTimeId = Shader.PropertyToID("_DeltaTime"), SubstepTimeId = Shader.PropertyToID("_SubstepTime"),
            ComplianceId = Shader.PropertyToID("_Compliance"), BendComplianceId = Shader.PropertyToID("_BendCompliance"),
            DampingId = Shader.PropertyToID("_Damping"), BreakStretchId = Shader.PropertyToID("_BreakStretch"),
            RelaxationId = Shader.PropertyToID("_Relaxation"), IterationsId = Shader.PropertyToID("_Iterations"),
            SubstepsId = Shader.PropertyToID("_Substeps"), ShapeCountId = Shader.PropertyToID("_ShapeCount"),
            EventsId = Shader.PropertyToID("_Events"), BreakEventsId = Shader.PropertyToID("_BreakEvents"),
            FirstNewId = Shader.PropertyToID("_FirstNew"), FurtherId = Shader.PropertyToID("_Further"),
            CollideRadiusId = Shader.PropertyToID("_CollideRadius"), CollideFrictionId = Shader.PropertyToID("_CollideFriction");

        readonly LiberaGpuConstraintMetadata[] constraints;
        readonly int groups;
        readonly ComputeShader shader;
        readonly int begin, solve, finish, reset, gather, link;
        readonly int[] kernels;
        readonly ComputeBuffer positions, links, emptyPoints, emptyWords;
        readonly ComputeBuffer[] shapes; // the Constraint Shapes of each one, null without any: TopologyPoints of the Solve kernel
        float deltaTime;
        bool disposed;

        internal LiberaGpuConstraintPasses(LiberaGpuConstraintMetadata[] constraints, int capacity, int customStride)
        {
            if (constraints == null || constraints.Length == 0) throw new ArgumentException("GPU constraints need at least one Constraint.", nameof(constraints));
            if (capacity <= 0 || customStride <= 0) throw new ArgumentException("GPU constraints need particles and custom words.");
            this.constraints = constraints;
            shapes = new ComputeBuffer[constraints.Length];
            groups = (capacity + 63) / 64;
            var source = Resources.Load<ComputeShader>("LiberaGpuConstraint");
            if (source == null || !source.HasKernel("Begin") || !source.HasKernel("Solve") || !source.HasKernel("Finish") ||
                !source.HasKernel("Reset") || !source.HasKernel("Gather") || !source.HasKernel("Link"))
                throw new InvalidOperationException("The GPU constraint shader (Resources/LiberaGpuConstraint.compute) is missing.");
            try
            {
                shader = LiberaComputeClone.Of(source);
                begin = shader.FindKernel("Begin");
                solve = shader.FindKernel("Solve");
                finish = shader.FindKernel("Finish");
                reset = shader.FindKernel("Reset");
                gather = shader.FindKernel("Gather");
                link = shader.FindKernel("Link");
                kernels = new[] { begin, solve, finish, reset, gather, link };
                positions = new ComputeBuffer(checked(Math.Max(LiberaGpuConstraintMetadata.ScratchFloat4 * capacity, LiberaGpuConstraintMetadata.ScratchFloat4)), 16);
                var linkWords = checked(LiberaGpuConstraintMetadata.LinkHeaderWords + LiberaGpuConstraintMetadata.LinkWordsPerParticle * capacity);
                links = new ComputeBuffer(linkWords, 4);
                links.SetData(new uint[linkWords]); // no links until the first step's topologies are gathered
                emptyPoints = new ComputeBuffer(1, 16);
                emptyPoints.SetData(new Vector4[1]);
                emptyWords = new ComputeBuffer(2, 4);
                emptyWords.SetData(new uint[2]);
                foreach (var kernel in kernels)
                {
                    shader.SetBuffer(kernel, PositionsId, positions);
                    shader.SetBuffer(kernel, LinksId, links);
                    shader.SetBuffer(kernel, TopologyPointsId, emptyPoints);
                    shader.SetBuffer(kernel, TopologySegmentsId, emptyWords);
                    shader.SetBuffer(kernel, TopologyCountersId, emptyWords);
                }
                for (var index = 0; index < constraints.Length; ++index)
                {
                    if (constraints[index].shapes.Length == 0) continue;
                    shapes[index] = new ComputeBuffer(constraints[index].shapes.Length, 16);
                    shapes[index].SetData(constraints[index].shapes);
                }
                // Constants that never change for this program: the words of the particle are the same for every Constraint.
                var particle = constraints[0];
                shader.SetInt(CapacityId, capacity);
                shader.SetInt(CustomStrideId, customStride);
                shader.SetInt(IdOffsetId, particle.idOffset);
                shader.SetInt(PrevOffsetId, particle.prevOffset);
                shader.SetInt(InvMassOffsetId, particle.invMassOffset);
                shader.SetInt(RestScaleOffsetId, unchecked((int)particle.restScaleOffset));
                shader.SetInt(TensionOffsetId, unchecked((int)particle.tensionOffset));
                shader.SetFloat(RelaxationId, 1.5f); // GpuConstraints.Relaxation
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        internal int Count => constraints.Length;

        // Between the Spawn and Update interpreter dispatches: binds the step's particle and custom-data buffers (the interpreter's) and
        // its constants for every kernel, then Begin. spawnTotal: the absolute spawn count after this step's spawns. breakEvents: the
        // first copy of `events` that takes the links this step breaks (0: nobody reads them).
        internal void Begin(ComputeBuffer particles, ComputeBuffer custom, ComputeBuffer events, int breakEvents, uint spawnTotal, uint spawnCount, float deltaTime)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaGpuConstraintPasses));
            // No per-step allocations: the interpreter's steps are allocation-free.
            foreach (var kernel in kernels)
            {
                shader.SetBuffer(kernel, ParticlesId, particles);
                shader.SetBuffer(kernel, CustomDataId, custom);
                shader.SetBuffer(kernel, EventsId, events);
            }
            this.deltaTime = deltaTime;
            shader.SetInt(SpawnTotalId, unchecked((int)spawnTotal));
            shader.SetInt(FirstNewId, unchecked((int)(spawnTotal - spawnCount + 1)));
            shader.SetFloat(DeltaTimeId, deltaTime);
            shader.SetInt(BreakEventsId, breakEvents);
            shader.SetInt(PassId, 0);
            Select(0);
            shader.Dispatch(begin, groups, 1, 1);
        }

        // The settings and link words of one Constraint.
        void Select(int constraint)
        {
            var settings = constraints[constraint];
            shader.SetInt(LinkOffsetId, settings.linkOffset);
            shader.SetInt(RestOffsetId, settings.restOffset);
            shader.SetFloat(SubstepTimeId, settings.substeps > 0 ? deltaTime / settings.substeps : deltaTime);
            shader.SetFloat(ComplianceId, settings.compliance);
            shader.SetFloat(BendComplianceId, settings.bendCompliance);
            shader.SetFloat(DampingId, settings.damping);
            shader.SetFloat(BreakStretchId, settings.breakStretch);
            shader.SetInt(IterationsId, settings.iterations);
            shader.SetInt(SubstepsId, settings.substeps);
            shader.SetInt(ShapeCountId, settings.shapes.Length / 2);
            shader.SetFloat(CollideRadiusId, settings.collideRadius);
            shader.SetFloat(CollideFrictionId, settings.collideFriction);
            shader.SetInt(FurtherId, constraint);
        }

        // After Update, and after the links of a further Constraint: Solve x passes, then Finish.
        internal void Solve(int constraint)
        {
            var passes = constraints[constraint].Passes;
            if (passes <= 0) return;
            Select(constraint);
            shader.SetBuffer(solve, TopologyPointsId, shapes[constraint] ?? emptyPoints);
            for (var pass = 0; pass < passes; ++pass)
            {
                shader.SetInt(PassId, pass);
                shader.Dispatch(solve, groups, 1, 1);
            }
            shader.SetInt(PassId, passes);
            shader.Dispatch(finish, groups, 1, 1);
        }

        // Just before Update (the first Constraint) or before its own Solve, once its topologies are built: Reset, Gather each of its
        // link topologies (one thread a segment), Link.
        internal void Link(int constraint, IReadOnlyList<LiberaGpuTopology> topologies)
        {
            Select(constraint);
            shader.SetInt(PassId, 0);
            shader.Dispatch(reset, groups, 1, 1);
            for (var index = 0; index < topologies.Count; ++index)
            {
                var topology = topologies[index];
                if (topology.Links == 0 || topology.Constraint != constraint || !topology.Built || topology.PointsBuffer == null) continue;
                var capacity = topology.PointCapacity;
                shader.SetBuffer(gather, TopologyPointsId, topology.PointsBuffer);
                shader.SetBuffer(gather, TopologySegmentsId, topology.SegmentsBuffer);
                shader.SetBuffer(gather, TopologyCountersId, topology.CountersBuffer);
                shader.SetInt(LinkClassId, topology.Links == 2 ? 1 : 0);
                shader.SetInt(SegmentCapacityId, (int)capacity);
                shader.SetInt(PointCapacityId, (int)capacity);
                shader.Dispatch(gather, (int)Math.Max((capacity + 63) / 64, 1u), 1, 1);
            }
            shader.Dispatch(link, groups, 1, 1);
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            positions?.Release();
            links?.Release();
            emptyPoints?.Release();
            emptyWords?.Release();
            foreach (var buffer in shapes) buffer?.Release();
            if (shader != null)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
                else UnityEngine.Object.DestroyImmediate(shader);
            }
        }
    }
}
