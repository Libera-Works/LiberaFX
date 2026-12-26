using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>#399: children of GPU Event Points that were not born because one step asked for more than the capacity, of all
    /// GPU systems of one playing effect. The effect hands them to the statistics every frame.</summary>
    internal sealed class LiberaGpuEventSpawnDrops
    {
        ulong waiting;
        internal void Add(uint count) => waiting += count;
        internal ulong Take()
        {
            var count = waiting;
            waiting = 0;
            return count;
        }
    }

    // #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per event of a GPU Event Points set, on the
    // GPU. SpawnState (16 words, LbGpuEventSpawn.h) keeps the ring; PrepareSpawn (1 thread) decides each step's range
    // from the installed set's count and the host's own count, and Simulate reads it (SpawnCount 0xffffffff).
    public sealed partial class LiberaGpuParticleRuntime
    {
        internal const int EventSpawnStateWords = 16;
        const uint EventSpawnFromState = 0xffffffffu, EventSpawnTakeEvents = 0x80000000u;
        ComputeBuffer spawnState, spawnStateStandIn;
        uint eventSpawnSet, eventSpawnPerEvent;
        int prepareSpawnKernel = -1;
        bool eventSpawnInstalled;
        DropReader dropReader;

        // Brings the running total of one SpawnState back, 2-3 frames late: one read at a time, only after a step that took
        // events, and never waited for. A restarted system has a new one, so a read of the old state changes nothing in it.
        sealed class DropReader
        {
            const int DroppedOffset = 5 * sizeof(uint);
            readonly LiberaGpuEventSpawnDrops drops;
            readonly Action<AsyncGPUReadbackRequest> received;
            uint seen;
            bool pending;
            internal bool Wanted;

            internal DropReader(LiberaGpuEventSpawnDrops drops)
            {
                this.drops = drops;
                received = Received;
            }

            internal void Read(ComputeBuffer state)
            {
                if (!Wanted || pending) return;
                Wanted = false;
                pending = true;
                AsyncGPUReadback.Request(state, sizeof(uint), DroppedOffset, received);
            }

            void Received(AsyncGPUReadbackRequest request)
            {
                pending = false;
                if (request.hasError) return;
                var total = request.GetData<uint>()[0];
                drops.Add(unchecked(total - seen));
                seen = total;
            }
        }

        /// <summary>#399: where this system counts the children it had no room for. Null: it does not read them back.</summary>
        internal LiberaGpuEventSpawnDrops EventSpawnDrops { get; set; }

        /// <summary>The program's event spawn (perEvent 0: none). Called once after Configure.</summary>
        internal void ConfigureEventSpawn(uint set, uint perEvent)
        {
            RejectSelectedMutation();
            ReleaseEventSpawn();
            eventSpawnSet = set;
            eventSpawnPerEvent = perEvent;
            if (perEvent == 0) return;
            spawnState = new ComputeBuffer(EventSpawnStateWords, sizeof(uint));
            prepareSpawnKernel = simulate.FindKernel("PrepareSpawn");
            ResetEventSpawn();
        }

        /// <summary>#290: after Finish no event is taken any more, so no child is born.</summary>
        internal bool EventSpawnEnded { get; set; }

        internal bool HasEventSpawn => spawnState != null;

        /// <summary>Tests: reads SpawnState back (16 words).</summary>
        internal uint[] ReadSpawnStateForTest()
        {
            var words = new uint[EventSpawnStateWords];
            spawnState?.GetData(words);
            return words;
        }

        void ResetEventSpawn()
        {
            eventSpawnInstalled = false;
            dropReader = null;
            if (spawnState == null) return;
            var words = new uint[EventSpawnStateWords];
            words[6] = eventSpawnSet;
            words[7] = eventSpawnPerEvent;
            spawnState.SetData(words);
        }

        // The SpawnState binding every Simulate dispatch takes: the system's own, or a stand-in nobody reads.
        ComputeBuffer SpawnStateBinding
        {
            get
            {
                if (spawnState != null) return spawnState;
                if (spawnStateStandIn == null)
                {
                    spawnStateStandIn = new ComputeBuffer(EventSpawnStateWords, sizeof(uint));
                    spawnStateStandIn.SetData(new uint[EventSpawnStateWords]);
                }
                return spawnStateStandIn;
            }
        }

        // Before the Spawn packet: PrepareSpawn with SpawnCount = the host's count (bit 31 on the first step after the
        // install), then SpawnCount 0xffffffff so Simulate reads the range from SpawnState.
        void PrepareEventSpawn(uint hostCount)
        {
            if (spawnState == null) return;
            var take = eventSpawnInstalled && !EventSpawnEnded ? EventSpawnTakeEvents : 0u;
            eventSpawnInstalled = false;
            simulate.SetInt(SpawnCountId, unchecked((int)(hostCount | take)));
            simulate.SetBuffer(prepareSpawnKernel, SpawnStateId, spawnState);
            simulate.SetBuffer(prepareSpawnKernel, WorldFieldDataId, worldFieldData != null && worldFieldWordCount != 0 ? worldFieldData : worldFieldStandIn);
            simulate.Dispatch(prepareSpawnKernel, 1, 1, 1);
            simulate.SetInt(SpawnCountId, unchecked((int)EventSpawnFromState));
            if (EventSpawnDrops == null || !SystemInfo.supportsAsyncGPUReadback) return;
            dropReader ??= new DropReader(EventSpawnDrops);
            dropReader.Wanted |= take != 0;
            dropReader.Read(spawnState);
        }

        void ReleaseEventSpawn()
        {
            spawnState?.Release();
            spawnState = null;
            spawnStateStandIn?.Release();
            spawnStateStandIn = null;
            prepareSpawnKernel = -1;
            eventSpawnInstalled = false;
            dropReader = null;
        }
    }
}
