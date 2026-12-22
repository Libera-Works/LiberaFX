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
    // keeps it); Trim frees it then, and a pool with its last chunk. Main thread only.
    internal static class LiberaGpuPool
    {
        internal const double HoldSeconds = 2.0;
        const long MaximumChunkBytes = 256L * 1024 * 1024;
        const int MaximumChunkThreads = 65535 * 64;
        // The first chunk holds up to 32 slots within 8 MiB: chunks are dispatched one by one, so a pool that started at
        // one slot and doubled split 16 systems over 5 chunks (10 dispatches and uploads where one buffer takes 2).
        const int FirstChunkSlots = 32;
        const long FirstChunkBytes = 8L * 1024 * 1024;
        const int InstanceRows = 8;
        const uint BatchedSpawnCount = 0xfffffffeu;
        const int FirstThreadWord = 29; // row 7.y (#309)
        /// <summary>TracePass of an untraced Spawn dispatch over the spawn ranges only (Core gpu_batch::kLbSpawnRangePass).</summary>
        internal const int SpawnRangePass = -1;

        internal sealed class Pool
        {
            internal readonly string key;
            internal readonly int capacity, customStride, registerCount;
            internal readonly uint[][] packets;
            internal readonly LiberaFxProjectShaders.Interpreter interpreter; // #327: null, or the one the packets' numbers belong to
            internal readonly List<Chunk> chunks = new List<Chunk>();
            internal ComputeShader simulate;
            internal int kernel;
            internal ComputeBuffer[] instructions;
            internal ComputeBuffer volumeStandIn, worldStandIn, traceStandIn, eventsStandIn, spawnStateStandIn;
            internal Pool(string key, int capacity, int customStride, int registerCount, uint[][] packets,
                LiberaFxProjectShaders.Interpreter interpreter)
            {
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
            // Batch scratch, made at the first batch.
            internal ComputeBuffer registers, instances, mappings;
            internal uint[] instanceRows;
            internal Vector4[] mappingRows;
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

        // One queued step: the slot's 8 Instances rows and its 27 Field Mapping rows.
        internal struct Step
        {
            internal Slot slot;
            internal uint spawnStart, spawnCount, spawnTotal, seed;
            internal float deltaTime, time;
            internal int qualityTier;
            internal Vector4 emitterPosition;
            internal Matrix4x4 emitter;
            internal Vector4[] mappings;
        }

        static readonly Dictionary<string, List<Pool>> pools = new Dictionary<string, List<Pool>>(StringComparer.Ordinal);
        static readonly List<Chunk> pending = new List<Chunk>();
        static int depth;
        static bool waiting;
        static double lastTrim;

        /// <summary>Tests: false runs every system on buffers of its own, one dispatch each (as before #278).</summary>
        internal static bool Enabled { get; set; } = true;
        /// <summary>#309 (docs/design/gpu-live-particles.md), tests: false dispatches the simulation over every slot.</summary>
        internal static bool LiveOnly { get; set; } = true;
        internal static bool InScope => depth > 0;
        /// <summary>Simulation dispatches so far (pooled and single), a running count.</summary>
        internal static long SimulationDispatches { get; set; }
        internal static long PoolDispatches { get; set; } // of those, the pool rounds' (#278 timings)
        internal static long SimulationGroups { get; set; } // #309: their thread groups (64 particle slots)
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
        internal static Slot Allocate(LiberaGpuProgram program, int registerCount)
        {
            var metadata = program.Metadata;
            if (!Enabled || metadata.batchFallback != 0 || metadata.constraints != null || metadata.capacity <= 0 ||
                string.IsNullOrEmpty(metadata.contentHash))
                return null;
            var key = metadata.contentHash;
            if (!pools.TryGetValue(key, out var list)) pools.Add(key, list = new List<Pool>());
            Pool pool = null;
            foreach (var candidate in list)
                if (candidate.capacity == metadata.capacity && candidate.customStride == metadata.customFloatStride &&
                    candidate.registerCount == registerCount && ReferenceEquals(candidate.interpreter, program.interpreter) && SamePackets(candidate, program.kernelWords))
                    pool = candidate;
            if (pool == null)
            {
                pool = new Pool(key, metadata.capacity, metadata.customFloatStride, registerCount,
                    new[] { (uint[])program.kernelWords[0].Clone(), (uint[])program.kernelWords[1].Clone() }, program.interpreter);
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
                chunk.particles = new ComputeBuffer(slots * pool.capacity, LiberaGpuLayout.ParticleStride);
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
            if (pool.simulate != null)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(pool.simulate);
                else UnityEngine.Object.DestroyImmediate(pool.simulate);
            }
            foreach (var buffer in pool.instructions ?? Array.Empty<ComputeBuffer>()) buffer?.Release();
            pool.volumeStandIn?.Release(); pool.worldStandIn?.Release(); pool.traceStandIn?.Release();
            pool.eventsStandIn?.Release(); pool.spawnStateStandIn?.Release();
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
                        if (now - chunk.emptySince < HoldSeconds) { stillWaiting = true; continue; }
                        chunk.particles?.Release(); chunk.custom?.Release();
                        chunk.registers?.Release(); chunk.instances?.Release(); chunk.mappings?.Release();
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
            while (pending.Count > 0)
            {
                var chunk = pending[pending.Count - 1];
                Flush(chunk);
            }
        }

        internal static void Queue(Step step)
        {
            var chunk = step.slot.chunk;
            if (step.slot.queued) Flush(chunk); // a second step of one system this scope: the first runs first
            if (chunk.queued.Count == 0) pending.Add(chunk);
            chunk.queued.Add(step);
            step.slot.queued = true;
        }

        // Runs a chunk's queued steps: both kernels once over all its slots.
        internal static void Flush(Chunk chunk)
        {
            pending.Remove(chunk);
            if (chunk.queued.Count == 0) return;
            var pool = chunk.pool;
            EnsureBatch(pool, chunk);
            // The dispatch covers the queued slots' range only (a chunk's free and idle slots take no threads); rows and
            // field mapping rows are counted from its first slot, the particles from _ParticleBase.
            var first = int.MaxValue;
            var last = 0;
            foreach (var step in chunk.queued) { first = Math.Min(first, step.slot.index); last = Math.Max(last, step.slot.index); }
            var count = last - first + 1;
            Array.Clear(chunk.instanceRows, 0, count * InstanceRows * 4);
            foreach (var step in chunk.queued)
            {
                var row = (step.slot.index - first) * InstanceRows * 4;
                var words = chunk.instanceRows;
                words[row] = step.spawnStart;
                words[row + 1] = step.spawnCount;
                words[row + 2] = step.spawnTotal;
                words[row + 3] = step.seed;
                words[row + 4] = Bits(step.deltaTime);
                words[row + 5] = Bits(step.time);
                words[row + 6] = unchecked((uint)step.qualityTier);
                words[row + 7] = Bits(1f); // in this round
                Put(words, row + 8, step.emitterPosition);
                for (var r = 0; r < 4; ++r) Put(words, row + 12 + r * 4, step.emitter.GetRow(r));
                words[row + 28] = (uint)((step.slot.index - first) * LiberaGpuParticleRuntime.FieldMappingRowCount);
                Array.Copy(step.mappings, 0, chunk.mappingRows, (step.slot.index - first) * LiberaGpuParticleRuntime.FieldMappingRowCount,
                    LiberaGpuParticleRuntime.FieldMappingRowCount);
                step.slot.queued = false;
            }
            chunk.queued.Clear();
            // #309: one thread a spawn, the slots' ranges one after another (Core gpu_batch::assignSpawnThreads).
            var spawnThreads = 0;
            for (var slot = 0; slot < count; ++slot)
            {
                var row = slot * InstanceRows * 4;
                chunk.instanceRows[row + FirstThreadWord] = (uint)spawnThreads;
                spawnThreads += (int)Math.Min(chunk.instanceRows[row + 1], (uint)pool.capacity);
            }
            chunk.instances.SetData(chunk.instanceRows, 0, 0, count * InstanceRows * 4);
            chunk.mappings.SetData(chunk.mappingRows, 0, 0, count * LiberaGpuParticleRuntime.FieldMappingRowCount);
            var shader = pool.simulate;
            var kernel = pool.kernel;
            shader.SetBuffer(kernel, "_Particles", chunk.particles);
            shader.SetBuffer(kernel, "_CustomData", chunk.custom);
            shader.SetBuffer(kernel, "_Registers", chunk.registers);
            shader.SetBuffer(kernel, "_Instances", chunk.instances);
            shader.SetBuffer(kernel, "_FieldMappings", chunk.mappings);
            shader.SetInt("_Capacity", pool.capacity);
            shader.SetInt("_SpawnStart", count);
            shader.SetInt("_SpawnCount", unchecked((int)BatchedSpawnCount));
            shader.SetInt("_ParticleBase", first * pool.capacity);
            var threads = count * pool.capacity;
            for (var stage = 0; stage < 2; ++stage)
            {
                var range = stage == 0 && LiveOnly;
                if (range && spawnThreads == 0) continue; // no spawns in this round
                var groups = ((range ? spawnThreads : threads) + 63) / 64;
                shader.SetInt("_TracePass", range ? SpawnRangePass : 0);
                shader.SetBuffer(kernel, "_Instructions", pool.instructions[stage]);
                shader.Dispatch(kernel, groups, 1, 1);
                SimulationGroups += groups;
                SimulationDispatches++;
                PoolDispatches++;
            }
        }

        static uint Bits(float value) => unchecked((uint)BitConverter.SingleToInt32Bits(value));

        static void Put(uint[] words, int at, Vector4 value)
        {
            words[at] = Bits(value.x);
            words[at + 1] = Bits(value.y);
            words[at + 2] = Bits(value.z);
            words[at + 3] = Bits(value.w);
        }

        static void EnsureBatch(Pool pool, Chunk chunk)
        {
            if (pool.simulate == null)
            {
                var source = LiberaFxProjectShaders.Simulation();
                if (source == null)
                    throw new InvalidOperationException("The shared GPU interpreter shader is missing from Resources.");
                pool.simulate = LiberaComputeClone.Of(source);
                pool.kernel = pool.simulate.FindKernel("Simulate");
                pool.instructions = new ComputeBuffer[2];
                for (var stage = 0; stage < 2; ++stage)
                {
                    pool.instructions[stage] = new ComputeBuffer(Math.Max(1, pool.packets[stage].Length / 4), 16);
                    pool.instructions[stage].SetData(pool.packets[stage]);
                }
                pool.volumeStandIn = new ComputeBuffer(1, 16);
                pool.volumeStandIn.SetData(new Vector4[1]);
                pool.worldStandIn = new ComputeBuffer(1, 4);
                pool.worldStandIn.SetData(new uint[1]);
                pool.traceStandIn = new ComputeBuffer(1, 4);
                pool.traceStandIn.SetData(new uint[1]);
                pool.eventsStandIn = new ComputeBuffer(1, LiberaGpuLayout.ParticleStride);
                pool.eventsStandIn.SetData(new byte[LiberaGpuLayout.ParticleStride]);
                pool.spawnStateStandIn = new ComputeBuffer(LiberaGpuParticleRuntime.EventSpawnStateWords, 4);
                pool.spawnStateStandIn.SetData(new uint[LiberaGpuParticleRuntime.EventSpawnStateWords]);
                var shader = pool.simulate;
                var kernel = pool.kernel;
                shader.SetBuffer(kernel, "_VolumeFields", pool.volumeStandIn);
                shader.SetBuffer(kernel, "_WorldFieldData", pool.worldStandIn);
                shader.SetBuffer(kernel, "_Trace", pool.traceStandIn);
                shader.SetBuffer(kernel, "_Events", pool.eventsStandIn);
                shader.SetBuffer(kernel, "_SpawnState", pool.spawnStateStandIn);
                shader.SetInt("_WorldFieldWordCount", 0);
                shader.SetInt("_TraceCount", 0);
                shader.SetInt("_TracePass", 0);
                shader.SetInt("_SpawnTotal", 0);
                for (var slot = 0; slot < 4; ++slot) shader.SetTexture(kernel, "_FlowMap" + slot, Texture2D.blackTexture);
            }
            if (chunk.registers != null) return;
            var threads = chunk.slots * pool.capacity;
            chunk.registers = new ComputeBuffer(Math.Max(1, threads * Math.Max(1, pool.registerCount)), 4);
            chunk.instances = new ComputeBuffer(chunk.slots * InstanceRows, 16);
            chunk.instanceRows = new uint[chunk.slots * InstanceRows * 4];
            chunk.mappings = new ComputeBuffer(chunk.slots * LiberaGpuParticleRuntime.FieldMappingRowCount, 16);
            chunk.mappingRows = new Vector4[chunk.slots * LiberaGpuParticleRuntime.FieldMappingRowCount];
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
