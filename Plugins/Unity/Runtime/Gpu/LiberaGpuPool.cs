using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #278 (docs/design/gpu-children.md §8): the shared GPU particle pools. Every batchable GPU system (Core gpu_batch
    // fallback none) keeps its particles and custom data in a slot of the pool of its program: the same program in any effect
    // or package. Core decides pool, chunk, slot, growth and hold time (#574, liberafx/GpuPool.h); this class has the buffers.
    // Slot s of a chunk holds particles [s × Capacity, (s + 1) × Capacity); every pass that reads them adds the
    // ParticleBase constant (_ParticleBase, _LiberaParticleBase in the sprite materials).
    //
    // Inside a world scope (LiberaFxSharedSimulation's completions: BeginScope / EndScope) the systems' steps are queued
    // and each chunk with queued steps runs once per kernel for all its slots (gpu-particle Instances mode: 8 rows a slot,
    // a zero row leaves a slot alone). Out of a scope, or for a system that cannot join (simulation textures, World Field
    // data), a step dispatches alone at its slot's base.
    //
    // Trim frees the chunks that were empty for the hold time. At the end (LiberaGpuRetirement.Ended) an empty one goes at once.
    // Main thread only.
    internal static unsafe class LiberaGpuPool
    {
        internal sealed class Pool
        {
            internal readonly int capacity, customStride, registerCount;
            internal readonly ComputeShader simulate; // shared, not owned
            internal readonly ComputeBuffer[] instructions = new ComputeBuffer[2];
            internal int chunks;
            internal int stepping; // its systems that have not retired
            internal Pool(LiberaGpuProgram program, int registerCount, ComputeShader simulate)
            {
                capacity = program.Metadata.capacity;
                customStride = program.Metadata.customFloatStride;
                this.registerCount = registerCount;
                this.simulate = simulate;
                for (var stage = 0; stage < 2; ++stage)
                {
                    var words = program.kernelWords[stage];
                    instructions[stage] = new ComputeBuffer(Math.Max(1, words.Length / 4), 16);
                    instructions[stage].SetData(words);
                }
            }
            internal void Release()
            {
                foreach (var buffer in instructions) buffer?.Release();
            }
        }

        internal sealed class Chunk
        {
            internal readonly Pool pool;
            internal readonly int poolIndex, slots;
            internal readonly ComputeBuffer particles, custom;
            internal ComputeBuffer registers; // for the whole chunk, made at the first batch
            internal readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the rows of its batches
            internal readonly List<Step> queued = new List<Step>();
            internal Chunk(Pool pool, int poolIndex, int slots)
            {
                this.pool = pool;
                this.poolIndex = poolIndex;
                this.slots = slots;
                particles = LiberaGpuLayout.NewParticles(slots * pool.capacity);
                particles.SetData(new LiberaGpuParticle[slots * pool.capacity]);
                custom = new ComputeBuffer(Math.Max(1, slots * pool.capacity * pool.customStride), 4);
                custom.SetData(new uint[custom.count]);
            }
            internal void Release()
            {
                particles.Release();
                custom.Release();
                registers?.Release();
                work.Dispose();
            }
        }

        internal sealed class Slot
        {
            internal readonly Chunk chunk;
            internal readonly NativeGpuPoolSlot place;
            internal readonly int index;
            internal bool queued, retiring;
            internal Slot(Chunk chunk, in NativeGpuPoolSlot place)
            {
                this.chunk = chunk;
                this.place = place;
                index = (int)place.slot;
            }
            internal int ParticleBase => index * chunk.pool.capacity;
        }

        // One queued step, and the 35 Field Mapping rows of its system.
        internal struct Step
        {
            internal Slot slot;
            internal NativeGpuWorkStepValues values;
            internal Vector4[] mappings;
        }

        static ulong core; // Core's pools; 0: not made
        // By Core's numbers; null: a number that is free.
        static readonly List<Pool> pools = new List<Pool>();
        static readonly List<Chunk> chunks = new List<Chunk>();
        static readonly List<ComputeShader> simulations = new List<ComputeShader>(); // Core tells them apart by their index
        static readonly List<Chunk> pending = new List<Chunk>();
        static int depth;
        static bool waiting;
        /// <summary>Whether an emptied chunk waits out its hold.</summary>
        internal static bool Waiting => waiting;
        static double lastTrim;

        /// <summary>Tests: false runs every system on buffers of its own, one dispatch each (as before #278).</summary>
        internal static bool Enabled { get; set; } = true;
        /// <summary>#309 (docs/design/gpu-live-particles.md), tests: false dispatches the simulation over every slot.</summary>
        internal static bool LiveOnly { get; set; } = true;
        internal static bool InScope => depth > 0;
        /// <summary>Simulation dispatches so far (pooled and single), a running count.</summary>
        internal static long SimulationDispatches => LiberaGpuModules.Particle.dispatches[0];
        internal static long PoolDispatches { get; private set; } // of those, the pool rounds' (#278 timings)
        internal static long SimulationGroups => LiberaGpuModules.Particle.groups[0]; // #309: their thread groups (64 particle slots)
        static double Now => Time.realtimeSinceStartupAsDouble;

        // A slot for a system of this program, its particles dead and its custom data zero; null when the program
        // cannot be pooled.
        internal static Slot Allocate(LiberaGpuProgram program, int registerCount, ComputeShader simulate)
        {
            var metadata = program.Metadata;
            if (!Enabled || metadata.batchFallback != 0 || metadata.constraints.Length != 0 || metadata.capacity <= 0 ||
                string.IsNullOrEmpty(metadata.contentHash))
                return null;
            var place = Take(program, registerCount, simulate);
            if (place.chunk == NativeGpuWork.Unbound) return null;
            Chunk chunk;
            if (place.newChunk == 0)
            {
                chunk = chunks[(int)place.chunk];
                Clear(chunk, (int)place.slot);
            }
            else
            {
                Pool made = null;
                try
                {
                    var pool = At(pools, place.pool) ?? (made = new Pool(program, registerCount, simulate));
                    chunk = new Chunk(pool, (int)place.pool, (int)place.slots);
                }
                catch
                {
                    made?.Release();
                    NativeGpuWork.libera_gpu_pools_drop(core, place);
                    throw;
                }
                Put(pools, place.pool, chunk.pool);
                Put(chunks, place.chunk, chunk);
                ++chunk.pool.chunks;
            }
            ++chunk.pool.stepping;
            return new Slot(chunk, place);
        }

        // One pool for the same program, on the same shader (the project's interpreter has numbers of its own, #327).
        static NativeGpuPoolSlot Take(LiberaGpuProgram program, int registerCount, ComputeShader simulate)
        {
            if (core == 0)
            {
                NativeGpuWork.ValidateLayout();
                Require(NativeGpuWork.libera_gpu_pools_create(out core));
            }
            var shader = simulations.IndexOf(simulate);
            if (shader < 0)
            {
                shader = simulations.Count;
                simulations.Add(simulate);
            }
            var interpreter = program.interpreter ?? "";
            fixed (uint* spawn = program.kernelWords[0], update = program.kernelWords[1])
            fixed (char* table = interpreter)
            {
                var packets = stackalloc NativeGpuPoolPacket[4];
                packets[0] = new NativeGpuPoolPacket { data = spawn, size = (ulong)program.kernelWords[0].Length * sizeof(uint) };
                packets[1] = new NativeGpuPoolPacket { data = update, size = (ulong)program.kernelWords[1].Length * sizeof(uint) };
                packets[2] = new NativeGpuPoolPacket { data = table, size = (ulong)interpreter.Length * sizeof(char) };
                packets[3] = new NativeGpuPoolPacket { data = &shader, size = sizeof(int) };
                var asked = new NativeGpuPoolProgram
                {
                    structSize = (uint)sizeof(NativeGpuPoolProgram),
                    capacity = (uint)program.Metadata.capacity,
                    customWords = (uint)(program.Metadata.capacity * program.Metadata.customFloatStride),
                    registerWords = (uint)registerCount,
                    packets = packets,
                    packetCount = 4,
                };
                Require(NativeGpuWork.libera_gpu_pools_take(core, &asked, out var place));
                return place;
            }
        }

        static void Require(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("The GPU pools of Core failed: " + result);
        }

        static T At<T>(List<T> list, uint index) where T : class => index < list.Count ? list[(int)index] : null;

        static void Put<T>(List<T> list, uint index, T value) where T : class
        {
            while (list.Count <= index) list.Add(null);
            list[(int)index] = value;
        }

        // One slot's particles dead and custom data zero (a reused slot, a stopped or reset system).
        internal static void Clear(Chunk chunk, int index)
        {
            var pool = chunk.pool;
            chunk.particles.SetData(new LiberaGpuParticle[pool.capacity], 0, index * pool.capacity, pool.capacity);
            if (pool.customStride > 0)
                chunk.custom.SetData(new uint[pool.capacity * pool.customStride], 0, index * pool.capacity * pool.customStride,
                    pool.capacity * pool.customStride);
        }

        // Gives the slot back (the system's storage retired); an emptied chunk waits out the hold.
        internal static void Free(Slot slot)
        {
            if (slot.queued) Flush(slot.chunk);
            Retiring(slot);
            if (NativeGpuWork.libera_gpu_pools_give_back(core, slot.place, Now) != NativeResult.Ok) return; // it was free
            waiting = Read().waiting;
            if (LiberaGpuRetirement.Ended) Trim(true);
        }

        // Frees the chunks empty for the hold, and the pools left without one; at most every quarter second.
        internal static void Trim(bool force = false)
        {
            if (!waiting) return;
            var now = Now;
            if (!force && now - lastTrim < 0.25) return;
            lastTrim = now;
            Require(NativeGpuWork.libera_gpu_pools_trim(core, now, LiberaGpuRetirement.Ended ? 0 : -1, out var freed, out var count));
            for (var index = 0; index < count; ++index)
            {
                var chunk = chunks[(int)freed[index]];
                chunks[(int)freed[index]] = null;
                chunk.Release();
                if (--chunk.pool.chunks != 0) continue;
                chunk.pool.Release();
                pools[chunk.poolIndex] = null;
            }
            var left = Read();
            waiting = left.waiting;
            if (left.pools != 0) return;
            simulations.Clear();
            if (!LiberaGpuRetirement.Ended) return;
            NativeGpuWork.libera_gpu_pools_release(core);
            core = 0;
        }

        // The only stepping system of its pool steps alone at its slot (as a group of one in a player does, #274): a round
        // of one cost its uploads for nothing (1 effect x 1 child was 0.03-0.05 ms slower). Retired systems whose slots
        // wait out the GPU step no more, so they do not count.
        internal static bool Alone(Slot slot) => slot.chunk.pool.stepping <= 1;

        internal static void Retiring(Slot slot)
        {
            if (slot.retiring) return;
            slot.retiring = true;
            --slot.chunk.pool.stepping;
        }

        internal static void BeginScope() => depth++;

        internal static void EndScope()
        {
            if (depth <= 0) throw new InvalidOperationException("GPU pool scope underflow.");
            if (--depth > 0) return;
            FlushAll();
            Trim();
        }

        internal static void FlushAll()
        {
            if (pending.Count == 0) return;
            LiberaGpuWork.Clear(); // an exception may have left some
            while (pending.Count > 0)
            {
                var chunk = pending[pending.Count - 1];
                if (!LiberaGpuWork.Takes(chunk.pool.simulate)) LiberaGpuWork.Run();
                AddSteps(chunk);
            }
            LiberaGpuWork.Run();
        }

        internal static void Queue(Step step)
        {
            var chunk = step.slot.chunk;
            if (step.slot.queued) Flush(chunk); // a second step of one system this scope: the first runs first
            if (chunk.queued.Count == 0) pending.Add(chunk);
            chunk.queued.Add(step);
            step.slot.queued = true;
        }

        // Runs a chunk's queued steps now. While a list is asked for they join it: steps come before the work of a camera.
        internal static void Flush(Chunk chunk)
        {
            var alone = LiberaGpuWork.Empty;
            AddSteps(chunk);
            if (alone) LiberaGpuWork.Run();
        }

        // Both kernels once over the queued slots of a chunk (Core addParticleBatch).
        static void AddSteps(Chunk chunk)
        {
            pending.Remove(chunk);
            var queued = chunk.queued;
            if (queued.Count == 0) return;
            var pool = chunk.pool;
            chunk.registers ??= new ComputeBuffer(Math.Max(1, chunk.slots * pool.capacity * Math.Max(1, pool.registerCount)), 4);
            // By slot, as Core wants them. They mostly are already.
            for (var index = 1; index < queued.Count; ++index)
                for (var at = index; at > 0 && queued[at - 1].slot.index > queued[at].slot.index; --at)
                    (queued[at - 1], queued[at]) = (queued[at], queued[at - 1]);
            ref var batch = ref LiberaGpuWork.AddStepBatch(chunk.work, pool.simulate);
            batch.capacity = (uint)pool.capacity;
            batch.registerWords = (uint)pool.registerCount;
            batch.spawnPerSlot = LiveOnly ? 0u : 1u;
            batch.buffers.particles = LiberaGpuWork.Give(chunk.particles);
            batch.buffers.customData = LiberaGpuWork.Give(chunk.custom);
            batch.buffers.registers = LiberaGpuWork.Give(chunk.registers);
            batch.buffers.worldFields = LiberaGpuWork.Give(LiberaGpuWork.NoWorldFields);
            batch.buffers.events = LiberaGpuWork.Give(LiberaGpuWork.NoEvents);
            batch.buffers.spawnState = LiberaGpuWork.Give(LiberaGpuWork.NoSpawnState);
            batch.buffers.spawnProgram = LiberaGpuWork.Give(pool.instructions[0]);
            batch.buffers.updateProgram = LiberaGpuWork.Give(pool.instructions[1]);
            var black = LiberaGpuWork.Give(Texture2D.blackTexture);
            for (var texture = 0; texture < 4; ++texture) batch.buffers.textures[texture] = black;
            var spawns = false;
            foreach (var step in queued)
            {
                LiberaGpuWork.AddStepMember(step.slot.index, step.values, step.mappings);
                step.slot.queued = false;
                spawns |= step.values.spawnCount != 0;
            }
            queued.Clear();
            PoolDispatches += spawns ? 2 : 1;
        }

        internal struct Totals
        {
            public long pools, chunks, slots, usedSlots, bytes, usedBytes;
            public long allocations; // chunks made since the start
            public bool waiting; // an empty chunk
        }

        internal static Totals Read()
        {
            if (core == 0) return default;
            var totals = new NativeGpuPoolTotals { structSize = (uint)sizeof(NativeGpuPoolTotals) };
            Require(NativeGpuWork.libera_gpu_pools_totals(core, ref totals));
            return new Totals
            {
                pools = (long)totals.pools, chunks = (long)totals.chunks, slots = (long)totals.slots, usedSlots = (long)totals.usedSlots,
                bytes = (long)totals.bytes, usedBytes = (long)totals.usedBytes, allocations = (long)totals.allocations, waiting = totals.waiting != 0,
            };
        }
    }
}
