using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // #128 limits and costs (docs/design/limits-and-costs.md, liberafx/Statistics.h).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeEffectStatistics
    {
        public uint structSize, systems, scopes, counterCount;
        public ulong cpuParticles, cpuCapacity, cpuBytes;
        public ulong advanceCount, advanceLastNs, advanceMaxNs, advanceTotalNs;
        public ulong gpuCapacity, gpuBytes, gpuTimeNs, vertices, renderBytes, instances;
        public uint gpuTimeValid, reserved;
        public fixed ulong counters[16];
        public ulong scheduleWork, scheduleWeight, scheduleCostNs; // #251 §6a/§6b
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeEngineStatistics
    {
        public uint structSize, gpuTimeValid;
        public ulong gpuCapacity, gpuBytes, gpuTimeNs, vertices, renderBytes, instances;
    }

    /// <summary>One counter of an effect (drops, truncations, skips) and the limit that caused it.</summary>
    public readonly struct LiberaFxStatisticsCounter
    {
        public LiberaFxStatisticsCounter(string id, ulong value, string kind, string limit, string limitClass)
        {
            Id = id; Value = value; Kind = kind; Limit = limit; LimitClass = limitClass;
        }

        public string Id { get; }
        public ulong Value { get; }
        /// <summary>drop, truncation or skip.</summary>
        public string Kind { get; }
        /// <summary>The limit id in Limits.json ("" when none).</summary>
        public string Limit { get; }
        /// <summary>temporary limit, feature not available yet or real constraint.</summary>
        public string LimitClass { get; }
    }

    /// <summary>#153 the prepared playback pools (docs/site/engine-integration.md#prepared-playback); see
    /// LiberaFxPreparedPools.Statistics.</summary>
    public sealed class LiberaFxPreparedPoolStatistics
    {
        public uint Pools { get; internal set; }
        /// <summary>Hosts prepared (playing + idle), playing and idle.</summary>
        public ulong Hosts { get; internal set; }
        public ulong Active { get; internal set; }
        public ulong Idle { get; internal set; }
        /// <summary>Growth steps taken, and acquires refused at the pool maximum or the memory budget.</summary>
        public ulong Growths { get; internal set; }
        public ulong Exhausted { get; internal set; }
        /// <summary>Core's estimate of the prepared hosts' bytes; the packages they share are not counted.</summary>
        public ulong ReservedBytes { get; internal set; }
        /// <summary>The profile's preparedPoolMemoryMiB in bytes; 0 = no budget.</summary>
        public ulong MemoryBudgetBytes { get; internal set; }
        /// <summary>Hosts freed by TrimPreparedPools and the automatic shrinking (preparedPoolIdleTrimSeconds).</summary>
        public ulong Trimmed { get; internal set; }
        /// <summary>The most hosts prepared, and in use, at once (summed over pools): a guide to the starting capacity.</summary>
        public ulong PeakHosts { get; internal set; }
        public ulong PeakActive { get; internal set; }
    }

    /// <summary>#128 limits and costs of one playing effect (docs/site/limits-and-costs.md).</summary>
    public sealed class LiberaFxEffectStatistics
    {
        public ulong AdvanceCount { get; internal set; }
        /// <summary>Core CPU time of the last advance, the slowest and the average, in milliseconds.</summary>
        public double CpuMsLast { get; internal set; }
        public double CpuMsMax { get; internal set; }
        public double CpuMsAverage { get; internal set; }
        /// <summary>#251: what the shared effect world orders this effect by over the worker threads: the compiled cost
        /// weight from the package (first frames; 0 = none) and the measured advance time inside the world (smoothed ms;
        /// 0 until measured).</summary>
        public ulong ScheduleWeight { get; internal set; }
        public double ScheduleMs { get; internal set; }
        public uint Systems { get; internal set; }
        public ulong CpuParticles { get; internal set; }
        public ulong CpuCapacity { get; internal set; }
        public ulong CpuBytes { get; internal set; }
        /// <summary>Sprite and model instances submitted in the last frame.</summary>
        public ulong Instances { get; internal set; }
        public ulong RenderBytes { get; internal set; }
        /// <summary>#300: renderers whose material is this effect's own, so their draws do not merge with the same effect's
        /// other instances, and why (an engine material parameter animated by the graph).</summary>
        public IReadOnlyList<string> Unmerged { get; internal set; } = Array.Empty<string>();
        /// <summary>#302: the project renderers this effect names and nobody registered. Their draws are left out.</summary>
        public IReadOnlyList<string> MissingRenderers { get; internal set; } = Array.Empty<string>();
        /// <summary>#300: materials LIBERA FX shares, over every effect in the process: one per template, not per effect.</summary>
        public int SharedMaterials { get; internal set; }
        /// <summary>#327: the project's node packs whose shader functions this effect runs (docs/design/shared-contracts.md 8.8).</summary>
        public IReadOnlyList<LiberaFxNodePackUse> NodePacks { get; internal set; } = Array.Empty<LiberaFxNodePackUse>();
        public IReadOnlyList<LiberaFxStatisticsCounter> Counters { get; internal set; } = Array.Empty<LiberaFxStatisticsCounter>();
        /// <summary>#376: the Spawnable Groups that left new instances out (empty while everything fits).</summary>
        public IReadOnlyList<LiberaFxGroupLimit> GroupLimits { get; internal set; } = Array.Empty<LiberaFxGroupLimit>();
    }

    /// <summary>#376: a Spawnable Group that left new instances out, and the limit it reached.</summary>
    public readonly struct LiberaFxGroupLimit
    {
        public LiberaFxGroupLimit(string id, string name, ulong rejected, ulong limit, bool memory)
        {
            Id = id; Name = name; Rejected = rejected; Limit = limit; Memory = memory;
        }

        public string Id { get; }
        /// <summary>The group's name with its owners ("Rocket / Burst"), or its id when the package has no name for it.</summary>
        public string Name { get; }
        public ulong Rejected { get; }
        /// <summary>Live instances, or bytes when Memory is set.</summary>
        public ulong Limit { get; }
        public bool Memory { get; }
    }

    /// <summary>#327: a node pack of the project whose shader functions an effect runs.</summary>
    public sealed class LiberaFxNodePackUse
    {
        internal string notice = "";
        public string Id { get; internal set; } = "";
        /// <summary>The pack's version when the effect was exported, and in this game's shaders.</summary>
        public string ExportedVersion { get; internal set; } = "";
        public string Version { get; internal set; } = "";
        /// <summary>The functions are not the ones of the export: the effect plays with the ones in the game. A new version alone is no change.</summary>
        public bool Changed => notice.Length != 0;
    }

    /// <summary>One entry of the limit registry (Editor/Assets/Limits/Limits.json in the editor).</summary>
    public readonly struct LiberaFxLimit
    {
        public LiberaFxLimit(string id, string limitClass, string title, string value)
        {
            Id = id; LimitClass = limitClass; Title = title; Value = value;
        }

        public string Id { get; }
        public string LimitClass { get; }
        public string Title { get; }
        public string Value { get; }
    }

    public static unsafe class LiberaFxLimits
    {
        public static string ClassName(uint value) => value switch
        {
            0 => "temporary limit",
            1 => "feature not available yet",
            _ => "real constraint"
        };

        /// <summary>Every limit of the runtime's registry.</summary>
        public static IReadOnlyList<LiberaFxLimit> All()
        {
            var count = StatisticsInterop.libera_limit_count();
            var list = new List<LiberaFxLimit>((int)count);
            for (var index = 0u; index < count; ++index)
            {
                if (StatisticsInterop.libera_limit_info(index, out var id, out var limitClass, out var title, out var value) != NativeResult.Ok)
                    continue;
                list.Add(new LiberaFxLimit(Marshal.PtrToStringAnsi(id), ClassName(limitClass), Marshal.PtrToStringAnsi(title),
                    Marshal.PtrToStringAnsi(value)));
            }
            return list;
        }

        internal static LiberaFxStatisticsCounter Counter(uint index, ulong value)
        {
            if (StatisticsInterop.libera_statistics_counter_info(index, out var id, out var kind, out var limit, out _) != NativeResult.Ok)
                return new LiberaFxStatisticsCounter(index.ToString(), value, "", "", "");
            var limitId = Marshal.PtrToStringAnsi(limit) ?? "";
            var limitClass = "";
            if (limitId.Length != 0)
                foreach (var entry in All())
                    if (entry.Id == limitId) { limitClass = entry.LimitClass; break; }
            return new LiberaFxStatisticsCounter(Marshal.PtrToStringAnsi(id), value, Marshal.PtrToStringAnsi(kind), limitId, limitClass);
        }
    }

    // liberafx/Statistics.h LiberaInstanceLimitReport (#376).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeInstanceLimitReport
    {
        public fixed byte containerId[16];
        public ulong rejected, limit;
    }

    internal static unsafe class StatisticsInterop
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        public const uint VisibilitySkips = 6;
        public const uint RendererMissing = 12; // #302
        public const uint FluidDrops = 5;
        public const uint GpuEventSpawns = 13; // #399
        public const uint MaxInstancesPerGroup = 4096; // Core's kLbMaxInstancesPerGroup

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_statistics(ulong host, NativeEffectStatistics* statistics);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_counters(ulong host, ulong* counters, uint capacity, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_report_engine_statistics(ulong host, NativeEngineStatistics* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_add_engine_count(ulong host, uint counter, ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_instance_limit_report(ulong host, uint memory,
            out NativeInstanceLimitReport report);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_group_name(ulong host, byte* containerId,
            byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_preview_report(ulong host, int error,
            byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_limit_count();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_limit_info(uint index, out IntPtr id, out uint limitClass, out IntPtr title, out IntPtr value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_statistics_counter_info(uint counter, out IntPtr id, out IntPtr kind, out IntPtr limit, out byte engine);
    }

    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            internal NativeResult ReadStatistics(out NativeEffectStatistics statistics)
            {
                var values = new NativeEffectStatistics { structSize = (uint)sizeof(NativeEffectStatistics) };
                var result = StatisticsInterop.libera_spawnable_host_statistics(Alive, &values);
                statistics = values;
                return result;
            }

            /// <summary>#257: only the counters (no per-system numbers, nothing allocated): read every frame.</summary>
            internal NativeResult ReadCounters(ulong* counters, uint capacity, out uint count) =>
                StatisticsInterop.libera_spawnable_host_counters(Alive, counters, capacity, out count);

            /// <summary>#376: the Spawnable Group that left most instances out at this kind of limit; false when none did.</summary>
            internal bool ReadGroupLimit(bool memory, out LiberaFxGroupLimit group)
            {
                group = default;
                if (StatisticsInterop.libera_spawnable_host_instance_limit_report(Alive, memory ? 1u : 0u, out var report) != NativeResult.Ok)
                    return false;
                var id = new System.Text.StringBuilder(36);
                for (var index = 0; index < 16; ++index)
                {
                    if (index == 4 || index == 6 || index == 8 || index == 10) id.Append('-');
                    id.Append(report.containerId[index].ToString("x2"));
                }
                group = new LiberaFxGroupLimit(id.ToString(), GroupName(report.containerId) ?? id.ToString(), report.rejected, report.limit, memory);
                return true;
            }

            private string GroupName(byte* containerId)
            {
                if (StatisticsInterop.libera_spawnable_host_copy_group_name(Alive, containerId, null, 0, out var size) != NativeResult.Ok || size == 0)
                    return null;
                var text = new byte[size];
                fixed (byte* destination = text)
                    if (StatisticsInterop.libera_spawnable_host_copy_group_name(Alive, containerId, destination, size, out size) != NativeResult.Ok)
                        return null;
                return System.Text.Encoding.UTF8.GetString(text, 0, (int)size);
            }

            /// <summary>#445, #352: what the editor's preview shows of this effect (docs/design/preview-report.md), or null.</summary>
            internal string PreviewReport(NativeResult error)
            {
                if (StatisticsInterop.libera_spawnable_host_copy_preview_report(Alive, (int)error, null, 0, out var size) != NativeResult.Ok || size == 0)
                    return null;
                var text = new byte[size];
                fixed (byte* destination = text)
                    if (StatisticsInterop.libera_spawnable_host_copy_preview_report(Alive, (int)error, destination, size, out size) != NativeResult.Ok)
                        return null;
                return System.Text.Encoding.UTF8.GetString(text, 0, (int)size);
            }

            internal NativeResult ReportEngineStatistics(NativeEngineStatistics values)
            {
                values.structSize = (uint)sizeof(NativeEngineStatistics);
                return StatisticsInterop.libera_spawnable_host_report_engine_statistics(Alive, &values);
            }

            internal NativeResult AddEngineCount(uint counter, ulong count) =>
                StatisticsInterop.libera_spawnable_host_add_engine_count(Alive, counter, count);
        }
    }
}
