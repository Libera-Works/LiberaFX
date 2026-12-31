using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The Shader SDK gpu-constraint kernels (Resources/LiberaGpuConstraint.compute: Begin, Solve, Finish, Reset, Gather,
    // Link) for one GPU Particle runtime, with the Jacobi scratch (_Positions: 5 x capacity float4) and the gathered
    // links (_Links), which its Constraints share: each uses them up before the next one. Per simulation step:
    //   Spawn -> Begin (Pass 0) -> the links of Constraint 0 -> Update -> Constraint 0 -> the links of Constraint 1 -> Constraint 1 ...
    // The link topologies are built here (LiberaGpuParticleRuntime.Constraints.cs); what the solver runs comes from Core (#574, addConstraint...).
    internal sealed class LiberaGpuConstraintPasses : IDisposable
    {
        const int ScratchFloat4 = 5;
        // The Links buffer: a header of 4 words, then 9 a particle (GpuConstraints.LinkHeaderWords / LinkWordsPerParticle).
        const int LinkHeaderWords = 4, LinkWordsPerParticle = 9;

        readonly LiberaGpuProgram program;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the lists make none for it
        readonly ComputeBuffer positions, links, emptyPoints, emptyWords;
        readonly ComputeBuffer[] shapes; // the Constraint Shapes of each one, null without any
        // The step that Begin was given.
        readonly int capacity;
        readonly uint particleLayout;
        ComputeBuffer particles, events;
        uint spawnTotal, spawnCount;
        float deltaTime;
        bool disposed;

        internal LiberaGpuConstraintPasses(LiberaGpuProgram program)
        {
            this.program = program;
            capacity = program.Metadata.capacity;
            particleLayout = program.Metadata.particleLayout;
            var described = program.Metadata.constraintShapes;
            if (capacity <= 0) throw new ArgumentException("GPU constraints need particles.");
            shapes = new ComputeBuffer[described.Length];
            try
            {
                LiberaGpuModules.Constraint.Load(); // here, not in the first step
                positions = new ComputeBuffer(checked(ScratchFloat4 * capacity), 16);
                var linkWords = checked(LinkHeaderWords + LinkWordsPerParticle * capacity);
                links = new ComputeBuffer(linkWords, 4);
                links.SetData(new uint[linkWords]); // no links until the first step's topologies are gathered
                emptyPoints = new ComputeBuffer(1, 16);
                emptyPoints.SetData(new Vector4[1]);
                emptyWords = new ComputeBuffer(2, 4);
                emptyWords.SetData(new uint[2]);
                for (var index = 0; index < shapes.Length; ++index)
                {
                    if (described[index].Length == 0) continue;
                    shapes[index] = new ComputeBuffer(described[index].Length, 16);
                    shapes[index].SetData(described[index]);
                }
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        internal int Count => shapes.Length;

        // Between the Spawn and Update interpreter dispatches: binds the step's particle buffer (the interpreter's) and
        // its constants for every kernel, then Begin. spawnTotal: the absolute spawn count after this step's spawns. events: takes the links
        // that this step breaks, if somebody reads them.
        internal void Begin(ComputeBuffer particles, ComputeBuffer events, uint spawnTotal, uint spawnCount, float deltaTime)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaGpuConstraintPasses));
            this.particles = particles;
            this.events = events;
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
            ref var item = ref LiberaGpuWork.AddConstraint(work, pass);
            item.constraint = (uint)constraint;
            item.particles = LiberaGpuWork.Give(particles);
            item.positions = LiberaGpuWork.Give(positions);
            item.links = LiberaGpuWork.Give(links);
            item.noPoints = LiberaGpuWork.Give(emptyPoints);
            item.noWords = LiberaGpuWork.Give(emptyWords);
            item.events = LiberaGpuWork.Give(events);
            if (shapes[constraint] != null) item.shapes = LiberaGpuWork.Give(shapes[constraint]);
            item.capacity = (uint)capacity;
            item.particleLayout = particleLayout;
            item.spawnTotal = spawnTotal;
            item.spawnCount = spawnCount;
            item.deltaTime = deltaTime;
            // Core reads its settings, and who takes the links that break, in the payload.
            item.payload = program.Payload.Handle;
            item.program = program.Index;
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
                LiberaGpuWork.AddLinks(topology.PointsBuffer, topology.SegmentsBuffer, topology.CountersBuffer, topology.SegmentCapacity, topology.Links == 2);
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
