using UnityEngine;

namespace LiberaFx.Unity
{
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
        }

        void ReleaseEventSpawn()
        {
            spawnState?.Release();
            spawnState = null;
            spawnStateStandIn?.Release();
            spawnStateStandIn = null;
            prepareSpawnKernel = -1;
            eventSpawnInstalled = false;
        }
    }
}
