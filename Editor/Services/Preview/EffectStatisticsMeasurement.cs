using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #151: one stage's path at the end of the measurement: batch or interpreter, the reason and the node that caused it
/// (its name when the effect has it), and the particle evaluations on each path.
/// </summary>
public sealed record StatisticsStagePath(CpuBatchFallback Fallback, Guid? Node, string? NodeName, ulong BatchedRuns,
    ulong InterpretedRuns, uint Lanes = 0)
{
    public bool Batched => Fallback == CpuBatchFallback.None;

    /// <summary>"batch path" or "interpreter (reason: ...; node ...)".</summary>
    public string Text() => Fallback switch
    {
        CpuBatchFallback.None => "batch path",
        CpuBatchFallback.NotRun => "not run",
        _ => "interpreter (reason: " + CpuBatchFallbackText.Describe(Fallback) +
             (NodeName is { Length: > 0 } name ? $"; node {name}" : "") + ")"
    };
}

/// <summary>One CPU Particle system's row: the node's name and its statistics at the end of the measurement.</summary>
public sealed record StatisticsSystemRow(Guid SystemId, string Name, uint Scopes, ulong Particles, ulong PeakParticles,
    ulong Capacity, ulong Bytes, ulong DroppedSpawns, ulong DroppedEvents, ulong DroppedSignals,
    StatisticsStagePath? Spawn = null, StatisticsStagePath? Update = null);

/// <summary>A drop, truncation or skip counter, with the limit (and its class) that causes it.</summary>
public sealed record StatisticsCounterRow(string Id, string Kind, string Title, string Source, ulong Value,
    string? LimitId, string? LimitClass);

/// <summary>
/// #128: what an effect costs when the editor runs its compiled package on the native runtime (CPU part only: the
/// editor has no GPU or renderer, so GPU numbers, vertices and engine counters come from engines).
/// </summary>
public sealed record EffectStatisticsReport(double Seconds, int Frames, double AdvanceAverageMs, double AdvanceMaxMs,
    ulong PeakCpuParticles, NativeEffectStatistics Last, IReadOnlyList<StatisticsSystemRow> Systems,
    IReadOnlyList<StatisticsCounterRow> Counters, StatisticsBudget? Budget = null, EffectCpuCostReport? CpuCost = null,
    IReadOnlyList<GpuBatchRow>? GpuBatch = null, IReadOnlyList<MaterialMergeRow>? Unmerged = null,
    IReadOnlyList<GpuUnwrittenRow>? GpuUnwritten = null, IReadOnlyList<GpuInstructionRow>? GpuInstructions = null)
{
    public bool HasDrops => Counters.Any(counter => counter.Value > 0);

    /// <summary>Plain text lines for the Preview panel.</summary>
    public IReadOnlyList<string> Lines()
    {
        static string Bytes(ulong value) => value >= 1 << 20
            ? (value / 1048576d).ToString("0.0", CultureInfo.InvariantCulture) + " MiB"
            : (value / 1024d).ToString("0.0", CultureInfo.InvariantCulture) + " KiB";
        var lines = new List<string>
        {
            string.Format(CultureInfo.InvariantCulture, "{0:0.##} s, {1} frames: CPU {2:0.000} ms a frame (max {3:0.000} ms)",
                Seconds, Frames, AdvanceAverageMs, AdvanceMaxMs),
            string.Format(CultureInfo.InvariantCulture, "CPU particles {0} (peak {1}) of {2}, {3}",
                Last.CpuParticles, PeakCpuParticles, Last.CpuCapacity, Bytes(Last.CpuBytes)),
        };
        if (CpuCost is { } cost) lines.AddRange(cost.Lines()); // #271
        foreach (var system in Systems)
        {
            lines.Add(string.Format(CultureInfo.InvariantCulture,
                "  {0}: {1} (peak {2}) of {3}, {4}{5}", system.Name, system.Particles, system.PeakParticles, system.Capacity,
                Bytes(system.Bytes), system.DroppedSpawns > 0 ? $", dropped {system.DroppedSpawns} spawns" : ""));
            // #151: only stages that left the batch path get a line, so a fast effect stays short.
            if (system.Spawn is { Batched: false, Fallback: not CpuBatchFallback.NotRun } spawn) lines.Add($"    Spawn: {spawn.Text()}");
            if (system.Update is { Batched: false, Fallback: not CpuBatchFallback.NotRun } update) lines.Add($"    Update: {update.Text()}");
        }
        lines.AddRange((GpuInstructions ?? []).Select(row => row.Text())); // #395
        // #274: only GPU systems of templates whose instances run one by one get a line.
        foreach (var row in (GpuBatch ?? []).Where(row => !row.Batched))
            lines.Add($"GPU {row.Name} ({row.TemplateName}): one dispatch per instance ({row.Batch}: {row.Text})");
        // #278: the batched systems keep their particles in the shared GPU pools (one per program content, shared by
        // every effect and package that runs it): each running system takes one slot.
        if ((GpuBatch ?? []).Where(row => row.Batched).ToList() is { Count: > 0 } pooled)
            lines.Add("Shared GPU pools: " + string.Join(", ", pooled.Select(row =>
                $"{row.Name} ({row.TemplateName}) {Bytes((ulong)row.SlotBytes)} a running system")) +
                " (a pool grows by chunks and keeps an emptied chunk 2 s)");
        // #225: named attributes nothing writes: a reader of one sees 0 and finds the reason here.
        lines.AddRange((GpuUnwritten ?? []).Select(row => $"GPU {row.Name}: nothing writes {string.Join(", ", row.Attributes)}, so it is not stored and reads 0"));
        // #300: renderers whose material is each effect's own.
        lines.AddRange((Unmerged ?? []).Select(row => $"Not merged: {row.Name}: {row.Reason}"));
        lines.AddRange(Counters.Where(counter => counter.Value > 0).Select(counter =>
            $"{counter.Title}: {counter.Value}" + (counter.LimitId is { Length: > 0 } limit ? LimitRegistry.Cite(limit) : "")));
        if (Budget is { } budget) lines.AddRange(budget.Lines()); // #233
        return lines;
    }
}

public static class EffectStatisticsMeasurement
{
    public const double MaximumSeconds = 60;

    /// <summary>
    /// Compiles the effect, plays it from zero for <paramref name="seconds"/> and reads the statistics. #233: with
    /// <paramref name="budgetProfile"/> (.lfxprofile text) it plays inside an effect world with that profile's budget at
    /// <paramref name="qualityTier"/> (null: High) and reports what the budget made of the instance. #271: with
    /// <paramref name="cpuCost"/> it then measures the CPU cost on this machine (EffectCpuCostMeasurement).
    /// </summary>
    public static EffectStatisticsReport Measure(GraphSnapshot root, string nativeLibrary, double seconds = 2,
        double framesPerSecond = 60, string? budgetProfile = null, int? qualityTier = null, bool cpuCost = false)
    {
        if (!double.IsFinite(seconds) || seconds <= 0 || seconds > MaximumSeconds)
            throw new ArgumentException($"seconds must be more than 0 and at most {MaximumSeconds}.");
        if (!double.IsFinite(framesPerSecond) || framesPerSecond is < 1 or > 240)
            throw new ArgumentException("framesPerSecond must be 1..240.");
        var package = SpawnableGroupPackage.Compile(root);
        using var host = new EditorNativeHostSession(package, nativeLibrary);
        if (!host.SupportsStatistics)
            throw new NotSupportedException("The native runtime has no statistics; rebuild liberafx_native.");
        if (qualityTier is { } tier) host.SetQualityTier(tier);
        if (budgetProfile is not null) host.UseBudgetProfile(budgetProfile);
        var budget = new StatisticsBudget.Collector(root.LodLevels?.Budget ?? EffectBudget.Default, budgetProfile is not null);
        var delta = 1 / framesPerSecond;
        var frames = (int)Math.Ceiling(seconds * framesPerSecond);
        var peak = 0UL;
        var peaks = new Dictionary<Guid, ulong>();
        var time = 0.0;
        var played = 0;
        for (; played < frames && host.RootVisible; ++played)
        {
            time += delta;
            host.Advance(time, delta);
            var now = host.ReadStatistics();
            peak = Math.Max(peak, now.CpuParticles);
            budget.Add(host.ReadBudget(), time, now.CpuParticles);
            foreach (var system in now.SystemList)
                peaks[system.SystemId] = Math.Max(peaks.GetValueOrDefault(system.SystemId), system.Particles);
        }
        var last = host.ReadStatistics();
        var names = new Dictionary<Guid, string>();
        Collect(root, names);
        var systems = last.SystemList.Select(system => new StatisticsSystemRow(system.SystemId,
            names.GetValueOrDefault(system.SystemId) ?? system.SystemId.ToString("D"), system.Scopes, system.Particles,
            peaks.GetValueOrDefault(system.SystemId), system.Capacity, system.Bytes, system.DroppedSpawns,
            system.DroppedEvents, system.DroppedSignals, Path(system.Spawn, names), Path(system.Update, names))).ToArray();
        var gpuBatch = GpuBatchReport.Read(package, nativeLibrary, names); // #274
        var unmerged = MaterialMergeReport.Read(package, nativeLibrary, names); // #300
        var cost = cpuCost
            ? EffectCpuCostMeasurement.Measure(package, nativeLibrary, seconds, framesPerSecond, budgetProfile, qualityTier)
            : null;
        return new(time, played,
            last.AdvanceCount == 0 ? 0 : last.AdvanceTotalNs / (double)last.AdvanceCount / 1e6, last.AdvanceMaxNs / 1e6,
            peak, last, systems, Counters(last.Counters), budget.Build(), cost, gpuBatch, unmerged,
            GpuUnwrittenReport.Read(package, names), GpuInstructionReport.Read(package, names));
    }

    /// <summary>The counters with their registry entries (engine counters read 0 in the editor).</summary>
    public static IReadOnlyList<StatisticsCounterRow> Counters(IReadOnlyList<ulong> values) =>
        LimitRegistry.Counters.Select(counter =>
        {
            var limit = counter.Limit.Length > 0 ? LimitRegistry.Find(counter.Limit) : null;
            return new StatisticsCounterRow(counter.Id, counter.Kind, counter.Title, counter.Source,
                counter.Index < values.Count ? values[counter.Index] : 0, limit?.Id, limit?.Class);
        }).ToArray();

    private static StatisticsStagePath? Path(NativeStagePath? path, IReadOnlyDictionary<Guid, string> names) =>
        path is null ? null : new(path.Fallback, path.Node == Guid.Empty ? null : path.Node,
            path.Node == Guid.Empty ? null : names.GetValueOrDefault(path.Node), path.BatchedRuns, path.InterpretedRuns, path.Lanes);

    private static void Collect(GraphSnapshot graph, Dictionary<Guid, string> names)
    {
        foreach (var node in graph.Nodes)
        {
            names.TryAdd(node.Id, node.Name);
            if (node.ChildGraph is { } child) Collect(child, names);
        }
    }
}
