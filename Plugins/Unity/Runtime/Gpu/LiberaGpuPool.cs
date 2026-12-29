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
    // Inside a world scope (LiberaFxSharedSimulation's completions: BeginScope / EndScope) what the systems do is put off: their
    // steps, and with a fixed step the copy before and the mix after them. At the end of the scope, or before anything else
    // touches the particles of one of them, all of it runs in the order that Core gives (gpu_batch::StepOrder): the steps of a
    // chunk that show the same textures as one batch, once per kernel. A system that is needed at once steps at its slot.
    //
    // Trim frees the chunks that were empty for the hold time. At the end (LiberaGpuRetirement.Ended) an empty one goes at once.
    // Main thread only.
    internal static unsafe class LiberaGpuPool
    {
        internal sealed class Pool
        {
            internal readonly int capacity, customStride, registerCount;
            internal readonly uint particleLayout;
            internal readonly ComputeShader simulate; // shared, not owned
            internal readonly ComputeBuffer[] instructions = new ComputeBuffer[2];
            internal int chunks;
            internal Pool(LiberaGpuProgram program, int registerCount, ComputeShader simulate)
            {
                capacity = program.Metadata.capacity;
                customStride = program.Metadata.customFloatStride;
                particleLayout = program.Metadata.particleLayout;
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
            internal long list; // the last list with a batch of it
            internal Chunk(Pool pool, int poolIndex, int slots)
            {
                this.pool = pool;
                this.poolIndex = poolIndex;
                this.slots = slots;
                particles = LiberaGpuLayout.NewParticles(slots * pool.capacity, pool.particleLayout);
                particles.SetData(new Vector4[particles.count]);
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
            internal int waiting; // how many entries of its system are put off
            internal long list, blend; // the last list with something of it, and with its mix
            internal Slot(Chunk chunk, in NativeGpuPoolSlot place)
            {
                this.chunk = chunk;
                this.place = place;
                index = (int)place.slot;
            }
            internal int ParticleBase => index * chunk.pool.capacity;
        }

        enum Work { Step, Copy, Blend }

        // One entry of the plan, in the order of the report. Its place in rows and shown: its index times their number for a system.
        struct Entry
        {
            internal Slot slot;
            internal LiberaGpuParticleRuntime runtime;
            internal Work work;
            internal double blend;
            internal NativeGpuWorkStepValues values;
        }

        const int Rows = LiberaGpuParticleRuntime.FieldMappingRowCount, Textures = LiberaGpuParticleRuntime.MaxTextureSlots;
        static Entry[] entries = new Entry[16];
        static NativeGpuStepEntry[] reported = new NativeGpuStepEntry[16];
        static Vector4[] rows = new Vector4[16 * Rows];
        static Texture[] shown = new Texture[16 * Textures];
        static int count;
        static long list = 1; // the one that is being asked for
        static readonly List<Entry> after = new List<Entry>(); // what is copied for the draws once it has run

        static ulong core; // Core's pools; 0: not made
        // By Core's numbers; null: a number that is free.
        static readonly List<Pool> pools = new List<Pool>();
        static readonly List<Chunk> chunks = new List<Chunk>();
        static readonly List<ComputeShader> simulations = new List<ComputeShader>(); // Core tells them apart by their index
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
                    LiberaNative.libera_gpu_pools_drop(core, &place);
                    throw;
                }
                Put(pools, place.pool, chunk.pool);
                Put(chunks, place.chunk, chunk);
                ++chunk.pool.chunks;
            }
            return new Slot(chunk, place);
        }

        // One pool for the same program, on the same shader (the project's interpreter has numbers of its own, #327).
        static NativeGpuPoolSlot Take(LiberaGpuProgram program, int registerCount, ComputeShader simulate)
        {
            if (core == 0)
            {
                Require(LiberaNative.libera_gpu_pools_create(out core));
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
                packets[0] = new NativeGpuPoolPacket { data = (IntPtr)spawn, size = (ulong)program.kernelWords[0].Length * sizeof(uint) };
                packets[1] = new NativeGpuPoolPacket { data = (IntPtr)update, size = (ulong)program.kernelWords[1].Length * sizeof(uint) };
                packets[2] = new NativeGpuPoolPacket { data = (IntPtr)table, size = (ulong)interpreter.Length * sizeof(char) };
                packets[3] = new NativeGpuPoolPacket { data = (IntPtr)(&shader), size = sizeof(int) };
                var asked = new NativeGpuPoolProgram
                {
                    structSize = (uint)sizeof(NativeGpuPoolProgram),
                    capacity = (uint)program.Metadata.capacity,
                    particleLayout = program.Metadata.particleLayout,
                    customWords = (uint)(program.Metadata.capacity * program.Metadata.customFloatStride),
                    registerWords = (uint)registerCount,
                    packets = packets,
                    packetCount = 4,
                };
                Require(LiberaNative.libera_gpu_pools_take(core, &asked, out var place));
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
            var rows = pool.capacity * LiberaGpuLayout.Rows(pool.particleLayout);
            chunk.particles.SetData(new Vector4[rows], 0, index * rows, rows);
            if (pool.customStride > 0)
                chunk.custom.SetData(new uint[pool.capacity * pool.customStride], 0, index * pool.capacity * pool.customStride,
                    pool.capacity * pool.customStride);
        }

        // Gives the slot back (the system's storage retired); an emptied chunk waits out the hold.
        internal static void Free(Slot slot)
        {
            if (slot.waiting != 0) FlushAll();
            var place = slot.place;
            if (LiberaNative.libera_gpu_pools_give_back(core, &place, Now) != NativeResult.Ok) return; // it was free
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
            Require(LiberaNative.libera_gpu_pools_trim(core, now, LiberaGpuRetirement.Ended ? 0 : -1, out var freed, out var count));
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
            LiberaNative.libera_gpu_pools_release(core);
            core = 0;
        }

        internal static void BeginScope() => depth++;

        internal static void EndScope()
        {
            if (depth <= 0) throw new InvalidOperationException("GPU pool scope underflow.");
            if (--depth > 0) return;
            FlushAll();
            Trim();
        }

        /// <summary>A step, for later. rows: the Field Mapping rows, and textures: what the slots show now; both are copied.</summary>
        internal static void AddStep(LiberaGpuParticleRuntime runtime, Slot slot, in NativeGpuWorkStepValues values, Vector4[] mappings, Texture[] textures)
        {
            var at = Add(new Entry { slot = slot, runtime = runtime, work = Work.Step, values = values });
            Array.Copy(mappings, 0, rows, at * Rows, Rows);
            for (var index = 0; index < Textures; ++index)
            {
                var texture = textures[index] ? textures[index] : Texture2D.blackTexture;
                shown[at * Textures + index] = texture;
                reported[at].textures[index] = (uint)texture.GetHashCode(); // the object identity; GetInstanceID is an error on Unity 7.0
            }
        }

        /// <summary>#250: the particles as they are now become the previous step.</summary>
        internal static void AddCopy(LiberaGpuParticleRuntime runtime, Slot slot) => Add(new Entry { slot = slot, runtime = runtime, work = Work.Copy });

        /// <summary>#250: the drawn particles, mixed by blend, or a copy of the last step with 1.</summary>
        internal static void AddBlend(LiberaGpuParticleRuntime runtime, Slot slot, double blend) =>
            Add(new Entry { slot = slot, runtime = runtime, work = Work.Blend, blend = blend });

        static int Add(in Entry entry)
        {
            if (count == entries.Length)
            {
                Array.Resize(ref entries, count * 2);
                Array.Resize(ref reported, count * 2);
                Array.Resize(ref rows, count * 2 * Rows);
                Array.Resize(ref shown, count * 2 * Textures);
            }
            var place = entry.slot.place;
            entries[count] = entry;
            // A slot has one system, so the two numbers of the slot are its number.
            reported[count] = new NativeGpuStepEntry
            {
                system = (ulong)place.chunk << 32 | place.slot, step = entry.work == Work.Step ? 1u : 0u, pool = place.pool, chunk = place.chunk, slot = place.slot
            };
            ++entry.slot.waiting;
            return count++;
        }

        /// <summary>Runs everything that was put off, before something touches the particles of a system that has slot.waiting.</summary>
        internal static void FlushAll()
        {
            if (count == 0) return;
            LiberaGpuWork.Clear(); // an exception may have left some
            after.Clear();
            ++list;
            try
            {
                fixed (NativeGpuStepEntry* first = reported)
                {
                    Require(LiberaNative.libera_gpu_pools_plan_steps(core, first, (uint)count, out var runs, out var runCount, out var order));
                    for (var run = runs; run < runs + runCount; ++run)
                        if (run->batch != 0) AddBatch(order + run->first, (int)run->count);
                        else RunAlone((int)order[run->first]);
                }
                RunList();
            }
            finally
            {
                for (var index = 0; index < count; ++index) entries[index].slot.waiting = 0;
                Array.Clear(entries, 0, count); // no references to what is gone
                Array.Clear(shown, 0, count * Textures);
                count = 0;
                after.Clear();
            }
        }

        static void RunList()
        {
            LiberaGpuWork.Run();
            foreach (var entry in after) entry.runtime.CopyDrawn(entry.blend);
            after.Clear();
            ++list;
        }

        // One list holds a system, and a chunk, once: a second step of it reads what the first one wrote.
        static void RunAlone(int index)
        {
            ref var entry = ref entries[index];
            var slot = entry.slot;
            switch (entry.work)
            {
                case Work.Copy:
                    if (slot.list == list) RunList();
                    entry.runtime.CopyPrevious();
                    return;
                case Work.Step:
                    if (slot.list == list || !LiberaGpuWork.Takes(slot.chunk.pool.simulate)) RunList();
                    entry.runtime.AddWaitingStep(entry.values, rows, index * Rows, shown, index * Textures, slot.waiting > 1);
                    break;
                default: // a list has the mixes after the steps
                    if (slot.blend == list) RunList();
                    if (entry.runtime.AddDrawn(entry.blend)) after.Add(entry);
                    slot.blend = list;
                    break;
            }
            slot.list = list;
        }

        // Both kernels once over the slots of a chunk (Core addParticleBatch), which come in ascending order.
        static void AddBatch(uint* order, int members)
        {
            var chunk = entries[order[0]].slot.chunk;
            var pool = chunk.pool;
            var used = chunk.list == list || !LiberaGpuWork.Takes(pool.simulate);
            for (var index = 0; index < members && !used; ++index) used = entries[order[index]].slot.list == list;
            if (used) RunList();
            chunk.list = list;
            chunk.registers ??= new ComputeBuffer(Math.Max(1, chunk.slots * pool.capacity * Math.Max(1, pool.registerCount)), 4);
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
            for (var texture = 0; texture < Textures; ++texture) batch.buffers.textures[texture] = LiberaGpuWork.Give(shown[order[0] * Textures + texture]);
            var spawns = false;
            for (var index = 0; index < members; ++index)
            {
                ref var entry = ref entries[order[index]];
                LiberaGpuWork.AddStepMember(entry.slot.index, entry.values, rows, (int)order[index] * Rows);
                entry.slot.list = list;
                spawns |= entry.values.spawnCount != 0;
            }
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
            Require(LiberaNative.libera_gpu_pools_totals(core, ref totals));
            return new Totals
            {
                pools = (long)totals.pools, chunks = (long)totals.chunks, slots = (long)totals.slots, usedSlots = (long)totals.usedSlots,
                bytes = (long)totals.bytes, usedBytes = (long)totals.usedBytes, allocations = (long)totals.allocations, waiting = totals.waiting != 0,
            };
        }
    }
}
