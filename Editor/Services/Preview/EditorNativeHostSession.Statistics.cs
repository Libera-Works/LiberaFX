using System.Runtime.InteropServices;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #151: what one stage (Spawn or Update) of a CPU Particle system ran on in its last step: the batch path
/// (<see cref="CpuBatchFallback.None"/>) or the interpreter and why, the node that caused it (empty when no single node
/// does) and how many particle evaluations ran on each path.
/// </summary>
public sealed record NativeStagePath(CpuBatchFallback Fallback, Guid Node, ulong BatchedRuns, ulong InterpretedRuns, uint Lanes = 0);

/// <summary>One CPU Particle system of the effect (liberafx/LbInteropStatistics.h LiberaSystemStatistics).</summary>
public sealed record NativeSystemStatistics(Guid SystemId, uint Scopes, ulong Particles, ulong Capacity, ulong Bytes,
    ulong DroppedSpawns, ulong DroppedEvents, ulong DroppedSignals, NativeStagePath? Spawn = null, NativeStagePath? Update = null);

/// <summary>One effect's statistics (LiberaEffectStatistics); Counters follow Editor/Assets/Limits/Limits.json "counters".</summary>
public sealed record NativeEffectStatistics(uint Systems, uint Scopes, ulong CpuParticles, ulong CpuCapacity, ulong CpuBytes,
    ulong AdvanceCount, ulong AdvanceLastNs, ulong AdvanceMaxNs, ulong AdvanceTotalNs,
    ulong GpuCapacity, ulong GpuBytes, ulong GpuTimeNs, bool GpuTimeValid, ulong Vertices, ulong RenderBytes, ulong Instances,
    IReadOnlyList<ulong> Counters, IReadOnlyList<NativeSystemStatistics> SystemList,
    ulong ScheduleWork = 0, ulong ScheduleWeight = 0, ulong ScheduleCostNs = 0, NativeGroupPath? Groups = null);

// #128 limits and costs: the statistics C ABI of the editor's native host (docs/design/limits-and-costs.md).
public sealed partial class EditorNativeHostSession
{
    public bool SupportsStatistics => NativeLibrary.TryGetExport(_library, "libera_spawnable_host_statistics", out _);

    public NativeEffectStatistics ReadStatistics()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var effect = new EffectStatistics
        {
            StructSize = (uint)Marshal.SizeOf<EffectStatistics>(), Counters = new ulong[16], ReservedGroup = new byte[2],
            GroupFallbackNode = new byte[16]
        };
        Check(Fn<ReadEffect>("libera_spawnable_host_statistics")(_handle, ref effect));
        var read = Fn<ReadSystems>("libera_spawnable_host_system_statistics");
        Check(read(_handle, null, (uint)Marshal.SizeOf<SystemStatistics>(), 0, out var count));
        var systems = Enumerable.Range(0, (int)count).Select(_ => new SystemStatistics
        {
            SystemId = new byte[16], ReservedFallback = new byte[5], SpawnFallbackNode = new byte[16], UpdateFallbackNode = new byte[16]
        }).ToArray();
        if (count > 0) Check(read(_handle, systems, (uint)Marshal.SizeOf<SystemStatistics>(), count, out count));
        var list = systems.Take((int)count).Select(system => new NativeSystemStatistics(
            new Guid(system.SystemId, bigEndian: true), system.Scopes, system.Particles, system.Capacity, system.Bytes,
            system.DroppedSpawns, system.DroppedEvents, system.DroppedSignals,
            system.StructSize >= SystemStatisticsPathSize
                ? new NativeStagePath((CpuBatchFallback)system.SpawnFallback, new Guid(system.SpawnFallbackNode, bigEndian: true),
                    system.SpawnBatchedRuns, system.SpawnInterpretedRuns) : null,
            system.StructSize >= SystemStatisticsPathSize
                ? new NativeStagePath((CpuBatchFallback)system.UpdateFallback, new Guid(system.UpdateFallbackNode, bigEndian: true),
                    system.UpdateBatchedRuns, system.UpdateInterpretedRuns, system.UpdateLanes) : null)).ToArray();
        return new(effect.Systems, effect.Scopes, effect.CpuParticles, effect.CpuCapacity, effect.CpuBytes,
            effect.AdvanceCount, effect.AdvanceLastNs, effect.AdvanceMaxNs, effect.AdvanceTotalNs,
            effect.GpuCapacity, effect.GpuBytes, effect.GpuTimeNs, effect.GpuTimeValid != 0, effect.Vertices, effect.RenderBytes, effect.Instances,
            effect.Counters.Take((int)Math.Min(effect.CounterCount, (uint)effect.Counters.Length)).ToArray(), list,
            effect.ScheduleWork, effect.ScheduleWeight, effect.ScheduleCostNs,
            effect.StructSize >= EffectStatisticsGroupSize
                ? new NativeGroupPath((CpuGroupFallback)effect.GroupFallback, new Guid(effect.GroupFallbackNode, bigEndian: true),
                    effect.GroupWorlds, effect.GroupLanes, effect.Groups, effect.SerialGroups) : null);
    }

    // A runtime older than #264 writes 280 bytes and no instance groups.
    private const uint EffectStatisticsGroupSize = 320;

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct EffectStatistics
    {
        public uint StructSize, Systems, Scopes, CounterCount;
        public ulong CpuParticles, CpuCapacity, CpuBytes;
        public ulong AdvanceCount, AdvanceLastNs, AdvanceMaxNs, AdvanceTotalNs;
        public ulong GpuCapacity, GpuBytes, GpuTimeNs, Vertices, RenderBytes, Instances;
        public uint GpuTimeValid, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public ulong[] Counters;
        public ulong ScheduleWork, ScheduleWeight, ScheduleCostNs; // #251 §6a/§6b
        public byte GroupFallback, GroupLanes; // #264
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 2)] public byte[] ReservedGroup;
        public uint GroupWorlds;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] GroupFallbackNode;
        public ulong Groups, SerialGroups;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct SystemStatistics
    {
        public uint StructSize, Scopes;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] SystemId;
        public ulong Particles, Capacity, Bytes, DroppedSpawns, DroppedEvents, DroppedSignals;
        public byte SpawnFallback, UpdateFallback, UpdateLanes;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 5)] public byte[] ReservedFallback;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] SpawnFallbackNode;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] UpdateFallbackNode;
        public ulong SpawnBatchedRuns, SpawnInterpretedRuns, UpdateBatchedRuns, UpdateInterpretedRuns;
    }

    // A runtime older than #151 writes 72 bytes per system and no paths.
    private const uint SystemStatisticsPathSize = 144;

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadEffect(ulong handle, ref EffectStatistics statistics);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadSystems(ulong handle, [In, Out] SystemStatistics[]? systems, uint stride, uint capacity, out uint count);
}
