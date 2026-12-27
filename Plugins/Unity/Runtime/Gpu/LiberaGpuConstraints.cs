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
    // The link topologies are built here (LiberaGpuParticleRuntime.Constraints.cs); what the solver runs comes from Core (#574, addConstraint...).
    internal sealed class LiberaGpuConstraintPasses : IDisposable
    {
        readonly LiberaGpuConstraintMetadata[] constraints;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the lists make none for it
        readonly ComputeBuffer positions, links, emptyPoints, emptyWords;
        readonly ComputeBuffer[] shapes; // the Constraint Shapes of each one, null without any
        // The step that Begin was given.
        readonly int capacity, customStride;
        ComputeBuffer particles, custom, events;
        int breakEvents;
        uint spawnTotal, spawnCount;
        float deltaTime;
        bool disposed;

        internal LiberaGpuConstraintPasses(LiberaGpuConstraintMetadata[] constraints, int capacity, int customStride)
        {
            if (constraints == null || constraints.Length == 0) throw new ArgumentException("GPU constraints need at least one Constraint.", nameof(constraints));
            if (capacity <= 0 || customStride <= 0) throw new ArgumentException("GPU constraints need particles and custom words.");
            this.constraints = constraints;
            shapes = new ComputeBuffer[constraints.Length];
            this.capacity = capacity;
            this.customStride = customStride;
            try
            {
                LiberaGpuModules.Constraint.Load(); // here, not in the first step
                positions = new ComputeBuffer(checked(Math.Max(LiberaGpuConstraintMetadata.ScratchFloat4 * capacity, LiberaGpuConstraintMetadata.ScratchFloat4)), 16);
                var linkWords = checked(LiberaGpuConstraintMetadata.LinkHeaderWords + LiberaGpuConstraintMetadata.LinkWordsPerParticle * capacity);
                links = new ComputeBuffer(linkWords, 4);
                links.SetData(new uint[linkWords]); // no links until the first step's topologies are gathered
                emptyPoints = new ComputeBuffer(1, 16);
                emptyPoints.SetData(new Vector4[1]);
                emptyWords = new ComputeBuffer(2, 4);
                emptyWords.SetData(new uint[2]);
                for (var index = 0; index < constraints.Length; ++index)
                {
                    if (constraints[index].shapes.Length == 0) continue;
                    shapes[index] = new ComputeBuffer(constraints[index].shapes.Length, 16);
                    shapes[index].SetData(constraints[index].shapes);
                }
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
            this.particles = particles;
            this.custom = custom;
            this.events = events;
            this.breakEvents = breakEvents;
            this.spawnTotal = spawnTotal;
            this.spawnCount = spawnCount;
            this.deltaTime = deltaTime;
            LiberaGpuWork.Clear(); // an exception may have left some
            Add(0, NativeGpuWorkConstraintPass.Begin);
            LiberaGpuWork.Run();
        }

        // No per-step allocations: the interpreter's steps are allocation-free.
        void Add(int constraint, NativeGpuWorkConstraintPass pass)
        {
            var settings = constraints[constraint];
            ref var item = ref LiberaGpuWork.AddConstraint(work, pass);
            item.constraint = (uint)constraint;
            item.particles = LiberaGpuWork.Give(particles);
            item.customData = LiberaGpuWork.Give(custom);
            item.positions = LiberaGpuWork.Give(positions);
            item.links = LiberaGpuWork.Give(links);
            item.noPoints = LiberaGpuWork.Give(emptyPoints);
            item.noWords = LiberaGpuWork.Give(emptyWords);
            item.events = LiberaGpuWork.Give(events);
            if (shapes[constraint] != null) item.shapes = LiberaGpuWork.Give(shapes[constraint]);
            item.capacity = (uint)capacity;
            item.customStride = (uint)customStride;
            item.spawnTotal = spawnTotal;
            item.spawnCount = spawnCount;
            item.breakEvents = (uint)breakEvents;
            item.deltaTime = deltaTime;
            item.iterations = (uint)settings.iterations;
            item.substeps = (uint)settings.substeps;
            item.idOffset = (uint)settings.idOffset;
            item.prevOffset = (uint)settings.prevOffset;
            item.restOffset = (uint)settings.restOffset;
            item.invMassOffset = (uint)settings.invMassOffset;
            item.linkOffset = (uint)settings.linkOffset;
            item.restScaleOffset = settings.restScaleOffset;
            item.tensionOffset = settings.tensionOffset;
            item.shapeCount = (uint)settings.shapes.Length / 2;
            item.compliance = settings.compliance;
            item.bendCompliance = settings.bendCompliance;
            item.damping = settings.damping;
            item.breakStretch = settings.breakStretch;
            item.collideRadius = settings.collideRadius;
            item.collideFriction = settings.collideFriction;
        }

        // After Update, and after the links of a further Constraint: Solve x passes, then Finish.
        internal void Solve(int constraint)
        {
            LiberaGpuWork.Clear();
            Add(constraint, NativeGpuWorkConstraintPass.Solve);
            LiberaGpuWork.Run();
        }

        // Just before Update (the first Constraint) or before its own Solve, once its topologies are built: Reset, Gather each of its
        // link topologies (one thread a segment), Link.
        internal void Link(int constraint, IReadOnlyList<LiberaGpuTopology> topologies)
        {
            LiberaGpuWork.Clear();
            Add(constraint, NativeGpuWorkConstraintPass.Links);
            for (var index = 0; index < topologies.Count; ++index)
            {
                var topology = topologies[index];
                if (topology.Links == 0 || topology.Constraint != constraint || !topology.Built || topology.PointsBuffer == null) continue;
                LiberaGpuWork.AddLinks(topology.PointsBuffer, topology.SegmentsBuffer, topology.CountersBuffer, topology.PointCapacity, topology.Links == 2);
            }
            LiberaGpuWork.Run();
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
            work.Dispose();
        }
    }
}
