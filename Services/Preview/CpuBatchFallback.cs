namespace LiberaFx.Services.Preview;

/// <summary>
/// #151: why a CPU Particle stage ran on the interpreter instead of the batch path (liberafx/LbStatistics.h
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
        CpuBatchFallback.GameIo => "the stage sends values to the game (Game I/O outputs, Signal ports)",
        CpuBatchFallback.EnumSelect => "Enum Select",
        CpuBatchFallback.Logical => "a Logical node",
        CpuBatchFallback.BranchGuard => "a node that runs on one branch only (branch guard)",
        CpuBatchFallback.StatefulNode => "a node with per-particle state (Phase Time, Current Phase, Branch Time)",
        CpuBatchFallback.CustomNodeState => "a custom node with state, set-up or clean-up",
        CpuBatchFallback.ParticleRead => "the stage reads other particles, a Field or the scene",
        CpuBatchFallback.Operation => "an operation without a batch kernel",
        CpuBatchFallback.SignalFlow => "the Signal flow branches, merges or reaches a node twice",
        CpuBatchFallback.BoundCustomInput => "a Particle Input is bound to a custom node's input",
        CpuBatchFallback.Columns => "the stage needs more than 4096 value columns",
        CpuBatchFallback.OutOfMemory => "out of memory while building the batch plan",
        CpuBatchFallback.SpawnNeedsUpdate => "Spawn runs in blocks only when Update does",
        CpuBatchFallback.Events => "particle events or signals arrived this step",
        CpuBatchFallback.ValueError => "a value error (for example a division by zero) stopped the batch path",
        CpuBatchFallback.TimeContext => "the step's time or quality was refused",
        _ => "unknown reason"
    };
}
