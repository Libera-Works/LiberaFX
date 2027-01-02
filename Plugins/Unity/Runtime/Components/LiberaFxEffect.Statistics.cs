using System.Collections.Generic;
using Unity.Profiling;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // Limits and costs (#128, docs/design/limits-and-costs.md). The advance of all effects of a frame runs under the "LiberaFX.Advance"
        // profiler marker. When somebody reads the statistics, and else as often as Core says (TakeStatisticsTurn), the component reports
        // its GPU particle slots and the render data builds skipped as not visible. At Core's turns it warns once per
        // counter with the limit behind it. Statistics returns the host's numbers. GPU
        // particles are counted in slots; GPU time is not measured per effect (limit gpu-time-per-effect).
        internal static readonly ProfilerMarker AdvanceMarker = new ProfilerMarker("LiberaFX.Advance");
        private ushort reportedDrops;
        private ulong reportedVisibilitySkips;
        /// <summary>#399: what the GPU systems of this effect read back since the last report.</summary>
        internal readonly LiberaGpuEventSpawnDrops EventSpawnDrops = new LiberaGpuEventSpawnDrops();

        /// <summary>#88 (diagnostics and tests): the Ribbon renderers' generated vertices (position, UV, color as floats) and
        /// where their topologies were built (backend, updates on compute and on the CPU, last fallback reason).</summary>
        internal LiberaFxTopologyStatus TopologyRibbons(List<float> vertices)
        {
            var total = new LiberaFxTopologyStatus { structSize = 32 };
            vertices?.Clear();
            rootRenderScope?.CollectTopologyRibbons(vertices ?? new List<float>(), ref total);
            foreach (var scope in instanceScopes) scope?.CollectTopologyRibbons(vertices ?? new List<float>(), ref total);
            return total;
        }

        /// <summary>#88: the topology backend the playing host was created with (Parent when nothing plays).</summary>
        public LiberaFxTopologyBackend TopologyBackendInUse =>
            host != null && LiberaNative.libera_spawnable_host_topology_backend(host.RuntimeHandle, out var backend) == NativeResult.Ok &&
            backend == 1 ? LiberaFxTopologyBackend.ComputeOnly : LiberaFxTopologyBackend.Parent;

        // The GPU particle slots of everything that plays; what borrows its particles has none of its own.
        private ulong GpuSlots()
        {
            static ulong Of(LiberaFxRenderScope scope)
            {
                var slots = 0ul;
                for (var index = 0; scope != null && index < scope.GpuForDiagnostics.Count; ++index)
                    if (!scope.GpuForDiagnostics[index].Borrows) slots += (ulong)scope.GpuForDiagnostics[index].Capacity;
                return slots;
            }
            var all = Of(rootRenderScope);
            foreach (var scope in instanceScopes) all += Of(scope);
            return all;
        }

        // The sprites and model copies of CPU particles that the last frame drew.
        private ulong DrawnInstances()
        {
            static ulong Of(LiberaFxRenderScope scope)
            {
                var drawn = 0ul;
                for (var index = 0; scope != null && index < scope.CpuRenderersForDiagnostics.Count; ++index)
                    drawn += (ulong)scope.CpuRenderersForDiagnostics[index].Drawn;
                return drawn;
            }
            var all = Of(rootRenderScope);
            foreach (var scope in instanceScopes) all += Of(scope);
            return all;
        }

        // After the frame.
        private void ReportStatistics(NativeSpawnableHost current)
        {
            if (current.TakeStatisticsTurn()) TellLosses(current);
        }

        // What only Unity knows of this play, into the host: before anybody reads the statistics.
        private void CollectStatistics(NativeInstance.NativeSpawnableHostBase current)
        {
            current.ReportEngineStatistics(new NativeEngineStatistics { gpuCapacity = GpuSlots(), instances = DrawnInstances() }); // the quality budget counts it (#233)
            drawVisibility.Totals(out _, out var skipped, out _);
            if (skipped < reportedVisibilitySkips) reportedVisibilitySkips = 0;
            current.AddEngineCount(StatisticsInterop.VisibilitySkips, skipped - reportedVisibilitySkips);
            reportedVisibilitySkips = skipped;
            current.AddEngineCount(StatisticsInterop.GpuEventSpawns, EventSpawnDrops.Take());
        }

        // The messages that wait, and each kind of loss once. Also before the host goes, for what was lost since the last turn.
        private unsafe void TellLosses(NativeSpawnableHost current)
        {
            CollectStatistics(current);
            // #192: why a Point Set is empty, once for each effect asset until it is imported again.
            while (current.NextPointSetMessage(out var text))
                if (playedPackage == null || playedPackage.TellOnce(text))
                    Debug.LogWarning($"LIBERA FX {(playedPackage == null ? name : playedPackage.name)}: {text}", this);
            // #257: the counters only (the full statistics merge every system and allocate).
            const int capacity = 16;
            var counters = stackalloc ulong[capacity];
            if (current.ReadCounters(counters, capacity, out var count) != NativeResult.Ok) return;
            for (var index = 0u; index < count && index < capacity; ++index)
            {
                var value = counters[index];
                if (value == 0 || (reportedDrops & (1 << (int)index)) != 0) continue;
                // #109: warn once per counter when this effect first drops or truncates work; it keeps running.
                reportedDrops |= (ushort)(1 << (int)index);
                var counter = LiberaFxLimits.Counter(index, value);
                if (counter.Kind == "skip" || WarnGroupLimit(current, counter.Id)) continue;
                var cite = counter.Limit.Length == 0 ? "" : $" [limit {counter.Limit}: {counter.LimitClass}]";
                Debug.LogWarning($"LIBERA FX {name}: {counter.Id}: {value}{cite}", this);
            }
        }

        // #376: names the Spawnable Group that left instances out, its limit and the setting; false for another counter.
        private bool WarnGroupLimit(NativeSpawnableHost current, string counter)
        {
            var memory = counter == "groupMemoryRejects";
            if ((!memory && counter != "groupInstanceRejects") || !current.ReadGroupLimit(memory, out var group)) return false;
            Debug.LogWarning($"LIBERA FX {name}: " + StatisticsInterop.GroupLimitText(group,
                memory ? "Memory Budget Bytes Per Template on the component" : "Max Active Per Template on the component"), this);
            return true;
        }

        /// <summary>#376: adds the Spawnable Groups that left new instances out, one entry per group and kind of limit.</summary>
        internal void ReadGroupLimits(List<LiberaFxGroupLimit> groups)
        {
            var current = host;
            if (current == null) return;
            for (var kind = 0; kind < 2; ++kind)
            {
                if (!current.ReadGroupLimit(kind == 1, out var group)) continue;
                var known = groups.FindIndex(item => item.Id == group.Id && item.Memory == group.Memory);
                if (known < 0) groups.Add(group);
                else groups[known] = new LiberaFxGroupLimit(group.Id, group.Name, groups[known].Rejected + group.Rejected, group.Limit, group.Memory);
            }
        }

        /// <summary>#445, #352: set on the effects of the editor's preview: they keep what they had to tell when they end.</summary>
        internal bool KeepsPreviewReport;
        /// <summary>#413: set by an editor's preview before Play: where GPU draws are measured. Null in a game.</summary>
        internal LiberaGpuDrawBoxes DrawBoxes;
        private string keptReport;

        /// <summary>What the preview sends of this effect (docs/design/preview-report.md); null when it never played.</summary>
        internal string PreviewReport => keptReport ?? host?.PreviewReport(NativeResult.Ok);

        private void KeepPreviewReport(NativeInstance.NativeSpawnableHostBase current, NativeResult error)
        {
            if (KeepsPreviewReport && current != null) keptReport = current.PreviewReport(error);
        }

        /// <summary>#263: adds this effect's counters (cumulative, by counter id) to <paramref name="counters"/> and gives
        /// the per-frame limit of valued signal firings; false when nothing plays. What the editor preview sends as its
        /// "statistics" message.</summary>
        internal unsafe bool ReadStatisticsCounters(Dictionary<string, ulong> counters, out uint signalValuesPerFrame)
        {
            signalValuesPerFrame = 0;
            var current = host;
            const int capacity = 16;
            var values = stackalloc ulong[capacity];
            if (current == null) return false;
            CollectStatistics(current);
            if (current.ReadCounters(values, capacity, out var count) != NativeResult.Ok ||
                current.SignalValuesPerFrame(out signalValuesPerFrame) != NativeResult.Ok) return false;
            for (var index = 0u; index < count && index < capacity; ++index)
            {
                var id = LiberaFxLimits.Counter(index, 0).Id;
                counters[id] = (counters.TryGetValue(id, out var sum) ? sum : 0) + values[index];
            }
            return true;
        }

        private string[] unmerged = System.Array.Empty<string>(); // #300, of the played package

        private void SetUnmerged(PlaybackPlan plan)
        {
            var reasons = new List<string>();
            void Add(LiberaFxPreparedScope scope)
            {
                foreach (var reason in scope.unmerged) if (!reasons.Contains(reason)) reasons.Add(reason);
            }
            Add(plan.root);
            foreach (var scope in plan.templates.Values) Add(scope);
            unmerged = reasons.ToArray();
        }

        private readonly List<LiberaFxProjectDraw> projectDraws = new List<LiberaFxProjectDraw>(); // #302, of the played package, one of each name
        private static readonly HashSet<string> warnedRenderers = new HashSet<string>();

        [UnityEngine.RuntimeInitializeOnLoadMethod(UnityEngine.RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void ForgetWarnedRenderers() => warnedRenderers.Clear();

        // Which renderers of the project have no code; warned once per name and run.
        private void SetProjectDraws(PlaybackPlan plan)
        {
            projectDraws.Clear();
            void Add(LiberaFxPreparedScope scope)
            {
                foreach (var draw in scope.projectDraws) if (!projectDraws.Exists(item => item.name == draw.name)) projectDraws.Add(draw);
            }
            Add(plan.root);
            foreach (var scope in plan.templates.Values) Add(scope);
            foreach (var draw in projectDraws)
                if (LiberaRenderers.Find(draw) == null && warnedRenderers.Add(draw.name))
                    Debug.LogWarning("LIBERA FX: Effect '" + name + "': " + LiberaRenderers.Missing(draw), this);
        }

        // Now: one can be registered while the effect plays.
        private string[] MissingRenderers()
        {
            var missing = projectDraws.FindAll(draw => LiberaRenderers.Find(draw) == null);
            return missing.Count == 0 ? System.Array.Empty<string>() : missing.ConvertAll(draw => draw.name).ToArray();
        }

        // When a scope starts: its draws that are left out.
        private static void CountMissingRenderers(NativeSpawnableHost current, LiberaFxPreparedScope scope)
        {
            var missing = 0ul;
            foreach (var draw in scope.projectDraws) if (LiberaRenderers.Find(draw) == null) ++missing;
            if (missing != 0) current.AddEngineCount(StatisticsInterop.RendererMissing, missing);
        }

        private LiberaFxNodePackUse[] nodePacks = System.Array.Empty<LiberaFxNodePackUse>(); // #327, of the played package, each once

        private void SetNodePacks(PlaybackPlan plan)
        {
            var packs = new List<LiberaFxNodePackUse>();
            void Add(LiberaFxPreparedScope scope)
            {
                foreach (var program in scope.gpuPrograms)
                    foreach (var pack in program.program.nodePacks)
                        if (!packs.Exists(item => item.Id == pack.Id)) packs.Add(pack);
            }
            Add(plan.root);
            foreach (var scope in plan.templates.Values) Add(scope);
            nodePacks = packs.ToArray();
            foreach (var pack in nodePacks) LiberaFxProjectShaders.Note(pack, this);
        }

        /// <summary>#128 CPU time, particles, memory and every counter with the limit behind it; null when nothing plays.</summary>
        public LiberaFxEffectStatistics Statistics
        {
            get
            {
                var current = host;
                if (current == null) return null;
                CollectStatistics(current);
                if (current.ReadStatistics(out var statistics) != NativeResult.Ok) return null;
                var counters = new List<LiberaFxStatisticsCounter>((int)statistics.counterCount);
                for (var index = 0u; index < statistics.counterCount && index < 16; ++index)
                {
                    ulong value;
                    unsafe { value = statistics.counters[index]; }
                    counters.Add(LiberaFxLimits.Counter(index, value));
                }
                var apart = new List<string>(unmerged);
                LiberaFxDecalProjectors.AddUnmerged(this, apart);
                var groups = new List<LiberaFxGroupLimit>();
                ReadGroupLimits(groups);
                return new LiberaFxEffectStatistics
                {
                    AdvanceCount = statistics.advanceCount,
                    CpuMsLast = statistics.advanceLastNs / 1e6,
                    CpuMsMax = statistics.advanceMaxNs / 1e6,
                    CpuMsAverage = statistics.advanceCount == 0 ? 0 : statistics.advanceTotalNs / 1e6 / statistics.advanceCount,
                    ScheduleWeight = statistics.scheduleWeight,
                    ScheduleMs = statistics.scheduleCostNs / 1e6,
                    Systems = statistics.systems,
                    CpuParticles = statistics.cpuParticles,
                    CpuCapacity = statistics.cpuCapacity,
                    CpuBytes = statistics.cpuBytes,
                    GpuCapacity = GpuSlots(),
                    Instances = statistics.instances,
                    Unmerged = apart,
                    MissingRenderers = MissingRenderers(),
                    NodePacks = nodePacks,
                    SharedMaterials = LiberaFxSharedMaterials.Count + LiberaFxDecalColors.Count,
                    Counters = counters,
                    GroupLimits = groups
                };
            }
        }
    }
}
