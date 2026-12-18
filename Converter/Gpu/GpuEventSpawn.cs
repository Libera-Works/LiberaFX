namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): the C# twin of the GpuParticle PrepareSpawn kernel and of
/// Core's gpu::event_spawn::prepare. SpawnState is 16 words: head, this step's start and count, births, the steps that
/// took events, dropped children, the set, K, events taken.
/// </summary>
public static class GpuEventSpawn
{
    public const int StateWords = 16;
    public const uint MaxPerEvent = 1024;
    public const uint MaxEvents = 65536;
    /// <summary>SpawnCount on Simulate: read the range from SpawnState[1], [2].</summary>
    public const uint FromState = 0xffffffffu;
    /// <summary>SpawnCount bit 31 on PrepareSpawn: the first step after the scope installed this frame's Event Points.</summary>
    public const uint TakeEvents = 0x80000000u;
    public const int Head = 0, Start = 1, Count = 2, Births = 3, Takes = 4, Dropped = 5, Set = 6, PerEvent = 7, Events = 8;

    public static uint[] InitialState(uint set, uint perEvent)
    {
        var state = new uint[StateWords];
        state[Set] = set;
        state[PerEvent] = perEvent;
        return state;
    }

    public static void Prepare(uint[] state, uint installedEvents, uint spawnCount, uint capacity)
    {
        ArgumentNullException.ThrowIfNull(state);
        if (state.Length != StateWords) throw new ArgumentException("SpawnState holds 16 words.", nameof(state));
        if (capacity == 0) return;
        unchecked
        {
            var events = 0u;
            if ((spawnCount & TakeEvents) != 0)
            {
                events = Math.Min(installedEvents, MaxEvents);
                state[Takes]++;
            }
            var perEvent = Math.Min(state[PerEvent], MaxPerEvent);
            var want = events * perEvent + Math.Min(spawnCount & ~TakeEvents, capacity);
            var count = Math.Min(want, capacity);
            var head = state[Head] % capacity;
            state[Start] = head;
            state[Count] = count;
            state[Head] = (head + count) % capacity;
            state[Births] += count;
            state[Dropped] += want - count;
            state[Events] += events;
        }
    }
}
