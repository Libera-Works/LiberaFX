using System.Collections.Generic;
using Unity.Profiling;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxSpawnableComponent
    {
        // Limits and costs (#128, docs/design/limits-and-costs.md). Each advance runs under the "LiberaFX.Advance"
        // profiler marker. After it the component reports the render data builds skipped as not visible, warns once per
        // counter with the limit behind it, and GetEffectStatistics() returns the host's numbers. GPU programs run on
        // their LiberaGpuParticleRuntime (Capacity there); GPU time is not measured per effect (limit gpu-time-per-effect).
        private static readonly ProfilerMarker AdvanceMarker = new ProfilerMarker("LiberaFX.Advance");
        private byte reportedDrops;
        private ulong reportedVisibilitySkips;

        private void ReportStatistics(NativeSpawnableHost current)
        {
            GetDrawVisibility(out _, out var skipped, out _);
            if (skipped < reportedVisibilitySkips) reportedVisibilitySkips = 0;
            current.AddEngineCount(StatisticsInterop.VisibilitySkips, skipped - reportedVisibilitySkips);
            reportedVisibilitySkips = skipped;
            if (current.ReadStatistics(out var statistics) != NativeResult.Ok) return;
            for (var index = 0u; index < statistics.counterCount && index < 8; ++index)
            {
                ulong value;
                unsafe { value = statistics.counters[index]; }
                if (value == 0 || (reportedDrops & (1 << (int)index)) != 0) continue;
                // #109: warn once per counter when this effect first drops or truncates work; it keeps running.
                reportedDrops |= (byte)(1 << (int)index);
                var counter = LiberaFxLimits.Counter(index, value);
                if (counter.Kind == "skip") continue;
                var cite = counter.Limit.Length == 0 ? "" : $" [limit {counter.Limit}: {counter.LimitClass}]";
                Debug.LogWarning($"LIBERA FX {name}: {counter.Id}: {value}{cite}", this);
            }
        }

        /// <summary>#128 CPU time, particles, memory and every counter with the limit behind it; null when nothing plays.</summary>
        public LiberaFxEffectStatistics GetEffectStatistics()
        {
            var current = host;
            if (current == null || current.ReadStatistics(out var statistics) != NativeResult.Ok) return null;
            var counters = new List<LiberaFxStatisticsCounter>((int)statistics.counterCount);
            for (var index = 0u; index < statistics.counterCount && index < 16; ++index)
            {
                ulong value;
                unsafe { value = statistics.counters[index]; }
                counters.Add(LiberaFxLimits.Counter(index, value));
            }
            return new LiberaFxEffectStatistics
            {
                AdvanceCount = statistics.advanceCount,
                CpuMsLast = statistics.advanceLastNs / 1e6,
                CpuMsMax = statistics.advanceMaxNs / 1e6,
                CpuMsAverage = statistics.advanceCount == 0 ? 0 : statistics.advanceTotalNs / 1e6 / statistics.advanceCount,
                Systems = statistics.systems,
                CpuParticles = statistics.cpuParticles,
                CpuCapacity = statistics.cpuCapacity,
                CpuBytes = statistics.cpuBytes,
                Instances = statistics.instances,
                RenderBytes = statistics.renderBytes,
                Counters = counters
            };
        }
    }
}
