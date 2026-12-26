namespace LiberaFx.Services.Preview;

/// <summary>
/// #151: why a CPU Particle stage ran on the interpreter instead of the batch path (liberafx/engine/Host/LbStatistics.h
/// CpuBatchFallback, the C ABI's LIBERA_CPU_BATCH_FALLBACK_*). <see cref="None"/> is the batch path.
/// </summary>
public enum CpuBatchFallback : byte
{
    None = 0, NotRun = 1, Disabled = 2, GameIo = 3, EnumSelect = 4, Logical = 5, BranchGuard = 6, StatefulNode = 7,
    CustomNodeState = 8, ParticleRead = 9, Operation = 10, SignalFlow = 11, BoundCustomInput = 12, Columns = 13,
    OutOfMemory = 14, SpawnNeedsUpdate = 15, Events = 16, ValueError = 17, TimeContext = 18
}

public static class CpuBatchFallbackText
{
    /// <summary>The stable name (the runtime's cpuBatchFallbackName): batch, enumSelect, ...</summary>
    public static string Id(CpuBatchFallback value) => value switch
    {
        CpuBatchFallback.None => "batch",
        _ when Enum.IsDefined(value) => char.ToLowerInvariant(value.ToString()[0]) + value.ToString()[1..],
        _ => "unknown"
    };

    /// <summary>What the creator can read: why the stage runs on the interpreter (empty for the batch path).</summary>
    public static string Describe(CpuBatchFallback value) => value switch
    {
        CpuBatchFallback.None => "",
        CpuBatchFallback.NotRun => "the stage has not run yet",
        CpuBatchFallback.Disabled => "batching is turned off by the host",
        CpuBatchFallback.GameIo => "a Game I/O port the batch path cannot place",
        CpuBatchFallback.EnumSelect => "an Enum Select whose choice can change for a reason other than Current Phase",
        CpuBatchFallback.Logical => "a Logical node (Loop Clock, Signal Capture, or Previous Value with a Reset)",
        CpuBatchFallback.BranchGuard => "a node in an Enum Select branch whose choice can change for a reason other than Current Phase",
        CpuBatchFallback.StatefulNode => "a node with per-particle state",
        CpuBatchFallback.CustomNodeState => "a custom node with state, set-up or clean-up",
        CpuBatchFallback.ParticleRead => "a particle node the batch path does not take yet",
        CpuBatchFallback.Operation => "an operation without a batch kernel",
        CpuBatchFallback.SignalFlow => "a Signal node the batch path does not take, or a very long Signal flow",
        CpuBatchFallback.BoundCustomInput => "a Particle Input is bound to a custom node's input",
        CpuBatchFallback.Columns => "the stage needs more than 4096 value columns",
        CpuBatchFallback.OutOfMemory => "out of memory while building the batch plan",
        CpuBatchFallback.SpawnNeedsUpdate => "Spawn runs in blocks only when Update does",
        CpuBatchFallback.Events => "particle events or signals arrived this step",
        CpuBatchFallback.ValueError => "a wrong value (for example a rotation of only zeros) had a block of this step run again",
        CpuBatchFallback.TimeContext => "the step's time or quality was refused",
        _ => "unknown reason"
    };
}

/// <summary>
/// #264: how the CPU particle worlds of one Spawnable template's instances advanced together (a group) in the last frame
/// (liberafx/engine/Host/LbStatistics.h CpuGroupFallback, the C ABI's LIBERA_CPU_GROUP_FALLBACK_*). <see cref="None"/> is the
/// game's threads.
/// </summary>
public enum CpuGroupFallback : byte
{
    None = 0, NotRun = 1, Disabled = 2, OneThread = 3, Small = 4, ProjectCustomNode = 5, PhaseTimers = 6
}

/// <summary>#264: the last frame's instance groups (LiberaEffectStatistics group fields).</summary>
public sealed record NativeGroupPath(CpuGroupFallback Fallback, Guid Node, uint Worlds, uint Lanes, ulong Groups, ulong SerialGroups);

public static class CpuGroupFallbackText
{
    /// <summary>The stable name (the runtime's cpuGroupFallbackName): threads, oneThread, ...</summary>
    public static string Id(CpuGroupFallback value) => value switch
    {
        CpuGroupFallback.None => "threads",
        _ when Enum.IsDefined(value) => char.ToLowerInvariant(value.ToString()[0]) + value.ToString()[1..],
        _ => "unknown"
    };

    /// <summary>What the creator can read: why the group's worlds advanced one after another (empty on threads).</summary>
    public static string Describe(CpuGroupFallback value) => value switch
    {
        CpuGroupFallback.None => "",
        CpuGroupFallback.NotRun => "no two instances of one Spawnable have advanced together yet",
        CpuGroupFallback.Disabled => "instance groups are turned off by the host",
        CpuGroupFallback.OneThread => "the game gave one thread",
        CpuGroupFallback.Small => "too few particles to be worth a second thread",
        CpuGroupFallback.ProjectCustomNode => "a project custom node not declared worker-safe (workerSafe in its policy)",
        CpuGroupFallback.PhaseTimers => "a phase-timer build (benchmarks)",
        _ => "unknown reason"
    };
}
