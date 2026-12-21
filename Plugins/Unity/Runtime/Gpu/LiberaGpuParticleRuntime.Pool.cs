using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #278 (docs/design/gpu-children.md §8): a pooled system (LiberaGpuPool.cs) steps with the other systems of its pool
    // chunk inside a world scope: its step is queued with its own values (the Instances rows) and runs when the chunk is
    // flushed, at the scope's end or before anything reads or writes its particles.
    public sealed partial class LiberaGpuParticleRuntime
    {
        // The values BindSimulationFrame set for the next normal step.
        float boundTime;
        Vector3 boundPosition;
        uint boundSeed;
        Matrix4x4 boundEmitter;
        static Vector4[] defaultFieldMappings;

        bool QueuePooledStep(LiberaGpuParticleResources state, float deltaTime, uint spawnStart, uint spawnCount,
            uint bornBefore, bool countDiagnostics)
        {
            var slot = state.poolSlot;
            if (slot == null || !LiberaGpuPool.InScope || program.resources.Length != 0 || worldFieldWordCount != 0 ||
                constraintPasses != null || spawnState != null || events != null || LiberaGpuPool.Alone(slot))
                return false;
            UploadFieldMappings(); // refreshes the rows (the system's own copy is not read by the batch)
            LiberaGpuPool.Queue(new LiberaGpuPool.Step
            {
                slot = slot,
                spawnStart = spawnStart % (uint)program.capacity,
                spawnCount = spawnCount,
                spawnTotal = bornBefore,
                seed = boundSeed,
                deltaTime = deltaTime,
                time = boundTime,
                qualityTier = qualityTier,
                emitterPosition = boundPosition,
                emitter = boundEmitter,
                mappings = fieldMappings ?? (defaultFieldMappings ??= NewFieldMappings()),
            });
            if (countDiagnostics) DispatchCount += 2;
            return true;
        }

        // Every particle dead (the slot's range of a pooled system); custom data is left, as for a system of its own.
        void ClearParticles(LiberaGpuParticleResources state)
        {
            FlushPooledStep(state);
            state.particles.SetData(new LiberaGpuParticle[program.capacity], 0, state.ParticleBase, program.capacity);
        }

        // #278 selected verification reads and copies whole buffers: a pooled system that enters it moves to buffers of
        // its own first (it has not run yet, so nothing is lost).
        void LeavePool()
        {
            if (resources?.poolSlot == null) return;
            var particles = new ComputeBuffer(program.capacity, LiberaGpuLayout.ParticleStride);
            particles.SetData(new LiberaGpuParticle[program.capacity]);
            var custom = new ComputeBuffer(Math.Max(1, program.capacity * program.customFloatStride), 4);
            custom.SetData(new uint[custom.count]);
            var quad = CreateQuad();
            var args = new ComputeBuffer(1, 20, ComputeBufferType.IndirectArguments);
            args.SetData(new uint[] { quad.GetIndexCount(0), (uint)program.capacity, quad.GetIndexStart(0), quad.GetBaseVertex(0), 0 });
            var previous = resources;
            resources = new LiberaGpuParticleResources(particles, custom, null, args, quad);
            previous.CloseScope();
            previous.Retire();
            properties = CreateProperties(resources);
        }

        /// <summary>#278 tests: the shared GPU pools now and the simulation dispatches so far.</summary>
        internal static void ReadGpuPoolTotals(out long pools, out long chunks, out long slots, out long usedSlots,
            out long bytes, out long usedBytes, out long allocations, out long dispatches)
        {
            var totals = LiberaGpuPool.Read();
            pools = totals.pools;
            chunks = totals.chunks;
            slots = totals.slots;
            usedSlots = totals.usedSlots;
            bytes = totals.bytes;
            usedBytes = totals.usedBytes;
            allocations = totals.allocations;
            dispatches = LiberaGpuPool.SimulationDispatches;
        }
    }
}
