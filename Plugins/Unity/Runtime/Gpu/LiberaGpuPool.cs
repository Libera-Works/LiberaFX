using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #278 (docs/design/gpu-children.md §8): the shared GPU particle pools. Every batchable GPU system (Core gpu_batch
    // fallback none) keeps its particles and custom data in a slot of the pool of its
    // program content: the same program in any effect or package. A pool is a list of chunks, buffers that never move
    // or grow (a full pool adds a chunk as large as all its chunks so far), so the bindings made to a chunk stay valid.
    // Slot s of a chunk holds particles [s × Capacity, (s + 1) × Capacity); every pass that reads them adds the
    // ParticleBase constant (_ParticleBase, _LiberaParticleBase in the sprite materials).
    //
    // Inside a world scope (LiberaFxSharedSimulation's completions: BeginScope / EndScope) the systems' steps are queued
    // and each chunk with queued steps runs once per kernel for all its slots (gpu-particle Instances mode: 8 rows a slot,
    // a zero row leaves a slot alone). Out of a scope, or for a system that cannot join (simulation textures, World Field
    // data), a step dispatches alone at its slot's base.
    //
    // A chunk whose last slot goes stays for HoldSeconds (a game that spawns and destroys the same effect every few frames
    // keeps it); Trim frees it then, and a pool with its last chunk. At the end (LiberaGpuRetirement.Ended) it does not stay.
    // Main thread only.
    internal static class LiberaGpuPool
    {
        internal const double HoldSeconds = 2.0;
        const long MaximumChunkBytes = 256L * 1024 * 1024;
        const int MaximumChunkThreads = 65535 * 64;
        // The first chunk holds up to 32 slots within 8 MiB: chunks are dispatched one by one, so a pool that started at
        // one slot and doubled split 16 systems over 5 chunks (10 dispatches and uploads where one buffer takes 2).
        const int FirstChunkSlots = 32;
        const long FirstChunkBytes = 8L * 1024 * 1024;

        internal sealed class Pool
        {
            internal readonly string key;
            internal readonly int capacity, customStride, registerCount;
            internal readonly uint[][] packets;
            internal readonly string interpreter; // #327: null, or the table of the one the packets' numbers belong to
            internal readonly List<Chunk> chunks = new List<Chunk>();
            internal readonly ComputeShader simulate; // shared, not owned
            internal ComputeBuffer[] instructions;
            internal Pool(string key, int capacity, int customStride, int registerCount, uint[][] packets,
                string interpreter, ComputeShader simulate)
            {
                this.simulate = simulate;
                this.interpreter = interpreter;
                this.key = key;
                this.capacity = capacity;
                this.customStride = customStride;
                this.registerCount = registerCount;
                this.packets = packets;
            }
            internal long SlotBytes => (long)capacity * LiberaGpuLayout.ParticleStride + (long)Math.Max(1, capacity * customStride) * 4;
        }

        internal sealed class Chunk
        {
            internal readonly Pool pool;
            internal readonly int slots;
            internal readonly bool[] used;
            internal ComputeBuffer particles, custom;
            internal int live;
            internal int retiring; // of the live slots, those whose system retired (freed after the GPU is done)
            internal double emptySince = -1;
            internal ComputeBuffer registers; // for the whole chunk, made at the first batch
            internal readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the rows of its batches
            internal readonly List<Step> queued = new List<Step>();
            internal Chunk(Pool pool, int slots)
            {
                this.pool = pool;
                this.slots = slots;
                used = new bool[slots];
            }
        }

        internal sealed class Slot
        {
            internal readonly Chunk chunk;
            internal readonly int index;
            internal bool queued, retiring;
            internal Slot(Chunk chunk, int index)
            {
                this.chunk = chunk;
                this.index = index;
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

        static readonly Dictionary<string, List<Pool>> pools = new Dictionary<string, List<Pool>>(StringComparer.Ordinal);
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
        /// <summary>Chunks created so far, a running count.</summary>
        internal static long Allocations { get; private set; }

        static double Now => Time.realtimeSinceStartupAsDouble;

        static bool SamePackets(Pool pool, uint[][] packets)
        {
            if (pool.packets.Length != packets.Length) return false;
            for (var stage = 0; stage < packets.Length; ++stage)
            {
                var a = pool.packets[stage];
                var b = packets[stage];
                if (a.Length != b.Length) return false;
                for (var i = 0; i < a.Length; ++i)
                    if (a[i] != b[i]) return false;
            }
            return true;
        }

        // A slot for a system of this program, its particles dead and its custom data zero; null when the program
        // cannot be pooled or the chunk would pass the bounds.
        internal static Slot Allocate(LiberaGpuProgram program, int registerCount, ComputeShader simulate)
        {
            var metadata = program.Metadata;
            if (!Enabled || metadata.batchFallback != 0 || metadata.constraints.Length != 0 || metadata.capacity <= 0 ||
                string.IsNullOrEmpty(metadata.contentHash))
                return null;
            var key = metadata.contentHash;
            if (!pools.TryGetValue(key, out var list)) pools.Add(key, list = new List<Pool>());
            Pool pool = null;
            foreach (var candidate in list)
                if (candidate.capacity == metadata.capacity && candidate.customStride == metadata.customFloatStride &&
                    candidate.registerCount == registerCount && candidate.interpreter == program.interpreter && ReferenceEquals(candidate.simulate, simulate) && SamePackets(candidate, program.kernelWords))
                    pool = candidate;
            if (pool == null)
            {
                pool = new Pool(key, metadata.capacity, metadata.customFloatStride, registerCount,
                    new[] { (uint[])program.kernelWords[0].Clone(), (uint[])program.kernelWords[1].Clone() }, program.interpreter, simulate);
                list.Add(pool);
            }
            Chunk chunk = null;
            var index = -1;
            foreach (var candidate in pool.chunks)
            {
                if (candidate.live == candidate.slots) continue;
                chunk = candidate;
                index = Array.IndexOf(candidate.used, false);
                break;
            }
            if (chunk == null)
            {
                var existing = 0;
                foreach (var candidate in pool.chunks) existing += candidate.slots;
                var first = (int)Math.Max(1, Math.Min(FirstChunkSlots, FirstChunkBytes / Math.Max(1, pool.SlotBytes)));
                var slots = Math.Max(first, existing);
                slots = Math.Min(slots, Math.Max(1, MaximumChunkThreads / pool.capacity));
                slots = (int)Math.Min(slots, Math.Max(1, MaximumChunkBytes / pool.SlotBytes));
                if ((long)slots * pool.capacity > MaximumChunkThreads)
                {
                    if (pool.chunks.Count == 0) Forget(pool);
                    return null;
                }
                chunk = new Chunk(pool, slots);
                chunk.particles = LiberaGpuLayout.NewParticles(slots * pool.capacity);
                chunk.particles.SetData(new LiberaGpuParticle[slots * pool.capacity]);
                var customWords = Math.Max(1, slots * pool.capacity * pool.customStride);
                chunk.custom = new ComputeBuffer(customWords, 4);
                chunk.custom.SetData(new uint[customWords]);
                pool.chunks.Add(chunk);
                Allocations++;
                index = 0;
            }
            else Clear(chunk, index);
            chunk.used[index] = true;
            chunk.live++;
            chunk.emptySince = -1;
            return new Slot(chunk, index);
        }

        static void Forget(Pool pool)
        {
            if (!pools.TryGetValue(pool.key, out var list)) return;
            list.Remove(pool);
            if (list.Count == 0) pools.Remove(pool.key);
            foreach (var buffer in pool.instructions ?? Array.Empty<ComputeBuffer>()) buffer?.Release();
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
            var chunk = slot.chunk;
            if (slot.queued) Flush(chunk);
            if (!chunk.used[slot.index]) return;
            chunk.used[slot.index] = false;
            if (slot.retiring) --chunk.retiring;
            if (--chunk.live == 0)
            {
                chunk.emptySince = Now;
                waiting = true;
                if (LiberaGpuRetirement.Ended) Trim(true);
            }
        }

        // Frees the chunks empty for the hold, and the pools left without one; at most every quarter second.
        internal static void Trim(bool force = false)
        {
            if (!waiting) return;
            var now = Now;
            if (!force && now - lastTrim < 0.25) return;
            lastTrim = now;
            var stillWaiting = false;
            var emptied = new List<Pool>();
            foreach (var list in pools.Values)
                foreach (var pool in list)
                {
                    for (var i = pool.chunks.Count - 1; i >= 0; --i)
                    {
                        var chunk = pool.chunks[i];
                        if (chunk.live != 0 || chunk.emptySince < 0) continue;
                        if (!LiberaGpuRetirement.Ended && now - chunk.emptySince < HoldSeconds) { stillWaiting = true; continue; }
                        chunk.particles?.Release(); chunk.custom?.Release();
                        chunk.registers?.Release();
                        chunk.work.Dispose();
                        pool.chunks.RemoveAt(i);
                    }
                    if (pool.chunks.Count == 0) emptied.Add(pool);
                }
            foreach (var pool in emptied) Forget(pool);
            waiting = stillWaiting;
        }

        // The only stepping system of its pool steps alone at its slot (as a group of one in a player does, #274): a round
        // of one cost its uploads for nothing (1 effect x 1 child was 0.03-0.05 ms slower). Retired systems whose slots
        // wait out the GPU step no more, so they do not count.
        internal static bool Alone(Slot slot)
        {
            var live = 0;
            foreach (var chunk in slot.chunk.pool.chunks) live += chunk.live - chunk.retiring;
            return live <= 1;
        }

        internal static void Retiring(Slot slot)
        {
            if (slot.retiring || !slot.chunk.used[slot.index]) return;
            slot.retiring = true;
            ++slot.chunk.retiring;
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
            EnsureBatch(pool, chunk);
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
            unsafe
            {
                for (var texture = 0; texture < 4; ++texture) batch.buffers.textures[texture] = black;
            }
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

        static void EnsureBatch(Pool pool, Chunk chunk)
        {
            if (pool.instructions == null)
            {
                pool.instructions = new ComputeBuffer[2];
                for (var stage = 0; stage < 2; ++stage)
                {
                    pool.instructions[stage] = new ComputeBuffer(Math.Max(1, pool.packets[stage].Length / 4), 16);
                    pool.instructions[stage].SetData(pool.packets[stage]);
                }
            }
            chunk.registers ??= new ComputeBuffer(Math.Max(1, chunk.slots * pool.capacity * Math.Max(1, pool.registerCount)), 4);
        }

        internal struct Totals
        {
            public long pools, chunks, slots, usedSlots, bytes, usedBytes, allocations;
        }

        internal static Totals Read()
        {
            var totals = new Totals { allocations = Allocations };
            foreach (var list in pools.Values)
                foreach (var pool in list)
                {
                    totals.pools++;
                    foreach (var chunk in pool.chunks)
                    {
                        totals.chunks++;
                        totals.slots += chunk.slots;
                        totals.usedSlots += chunk.live;
                        totals.bytes += chunk.slots * pool.SlotBytes;
                        totals.usedBytes += chunk.live * pool.SlotBytes;
                    }
                }
            return totals;
        }
    }
}
