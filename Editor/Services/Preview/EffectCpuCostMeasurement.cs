using System.Globalization;
using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #271: one run of the CPU cost measurement: <see cref="Threads"/> threads (1: the effect alone on one thread; more:
/// the editor's worker threads as its lanes), the measured frames after the warm-up, the whole frame in ms (mean,
/// 95th percentile, max) and the mean of each section a frame (Core/Source/Host/LbCostTiming.h). #298: World Fields are
/// inside Field/Topology, the lingering wind and the Simulation Fields inside World Fields.
/// </summary>
public sealed record CpuCostRun(int Threads, int Frames, double MeanMs, double P95Ms, double MaxMs, double ParticlesMs,
    double ChildrenMs, double FieldTopologyMs, double RestMs, double MeanParticles, ulong PeakParticles,
    double ScheduleMs = 0, double WorldFieldsMs = 0, double LingeringWindMs = 0, double SimulationFieldsMs = 0);

/// <summary>
/// #271: what the effect's CPU side costs on this machine in the native runtime (EffectWorld, steady state after the
/// warm-up), on one thread and on <see cref="Parallel"/>'s threads. Rendering, the GPU and the engine's hand-off are
/// not included. <see cref="CompiledWeight"/> is the #251 estimate the compiler wrote, for comparison.
/// </summary>
public sealed record EffectCpuCostReport(CpuCostRun Single, CpuCostRun? Parallel, double WarmupSeconds, bool WarmupSkipped,
    string Machine, int LogicalCores, ulong CompiledWeight)
{
    public const string Caveat = "Not included: rendering, GPU and the engine's hand-off. Console and other CPUs give " +
        "other numbers: compare before and after on the same, quiet machine.";

    /// <summary>The Statistics card's block: one column a run.</summary>
    public IReadOnlyList<string> Lines()
    {
        var runs = Parallel is { } parallel ? new[] { Single, parallel } : [Single];
        string Row(Func<CpuCostRun, double> value) =>
            string.Join(" | ", runs.Select(run => value(run).ToString("0.0000", CultureInfo.InvariantCulture)));
        var heads = string.Join(" | ", runs.Select(run => run.Threads == 1 ? "1 thread" : $"{run.Threads} threads"));
        var lines = new List<string>
        {
            WarmupSkipped
                ? $"CPU on this machine ({heads}), the whole effect (it ends within the {WarmupSeconds:0.#} s warm-up), {Single.Frames} frames:"
                : $"CPU on this machine ({heads}), steady state after {WarmupSeconds:0.#} s, {Single.Frames} frames:",
            "  ms a frame: " + string.Join(" | ", runs.Select(run => string.Format(CultureInfo.InvariantCulture,
                "{0:0.0000} (p95 {1:0.0000}, max {2:0.0000})", run.MeanMs, run.P95Ms, run.MaxMs))),
            "    Particles: " + Row(run => run.ParticlesMs),
            "    Spawn, Signals and the rest: " + Row(run => run.RestMs),
            "    Spawnable children: " + Row(run => run.ChildrenMs),
            "    Field/Topology: " + Row(run => run.FieldTopologyMs),
        };
        // #298: what the World Fields inside it cost, when the effect has them.
        if (Single.WorldFieldsMs > 0) lines.Add("      World Fields: " + Row(run => run.WorldFieldsMs));
        if (Single.LingeringWindMs >= 0.00005) lines.Add("        Lingering wind: " + Row(run => run.LingeringWindMs));
        if (Single.SimulationFieldsMs > 0) lines.Add("        Simulation Fields: " + Row(run => run.SimulationFieldsMs));
        lines.Add(string.Format(CultureInfo.InvariantCulture, "  CPU particles {0:0} a frame (peak {1})", Single.MeanParticles,
                Single.PeakParticles));
        if (CompiledWeight > 0)
            lines.Add(string.Format(CultureInfo.InvariantCulture,
                "  Compiled weight {0} (#251 estimate): {1:G3} ms per 1000 on one thread here", CompiledWeight,
                Single.MeanMs * 1000 / CompiledWeight));
        lines.Add($"  {Machine}, {LogicalCores} logical cores");
        lines.Add("  " + Caveat);
        return lines;
    }
}

public static class EffectCpuCostMeasurement
{
    public const double WarmupSeconds = 1;
    /// <summary>The most threads (lanes) the parallel run uses, as a game's effect world commonly gets.</summary>
    public const int MaximumLanes = 8;

    private static int _running;

    /// <summary>The threads the parallel run uses on this machine (1: no parallel run).</summary>
    public static int ParallelLanes => Math.Clamp(Environment.ProcessorCount, 1, MaximumLanes);

    /// <summary>
    /// Plays the package in a native effect world on one thread, then on <see cref="ParallelLanes"/> threads: each run
    /// warms up for <see cref="WarmupSeconds"/> (not counted), then times <paramref name="seconds"/> of frames. One
    /// measurement at a time (InvalidOperationException otherwise).
    /// </summary>
    public static EffectCpuCostReport Measure(SpawnableGroupPackage package, string nativeLibrary, double seconds = 2,
        double framesPerSecond = 60, string? budgetProfile = null, int? qualityTier = null)
    {
        if (!double.IsFinite(seconds) || seconds <= 0 || seconds > EffectStatisticsMeasurement.MaximumSeconds)
            throw new ArgumentException($"seconds must be more than 0 and at most {EffectStatisticsMeasurement.MaximumSeconds}.");
        if (Interlocked.Exchange(ref _running, 1) != 0)
            throw new InvalidOperationException("A CPU cost measurement is already running.");
        try
        {
            var skipped = false;
            var single = Run(package, nativeLibrary, 1, WarmupSeconds, seconds, framesPerSecond, budgetProfile, qualityTier);
            if (single is null)
            {
                // The effect ends within the warm-up: measure its whole life instead.
                skipped = true;
                single = Run(package, nativeLibrary, 1, 0, seconds, framesPerSecond, budgetProfile, qualityTier)!;
            }
            var lanes = ParallelLanes;
            var parallel = lanes < 2 ? null
                : Run(package, nativeLibrary, lanes, skipped ? 0 : WarmupSeconds, seconds, framesPerSecond, budgetProfile, qualityTier);
            ulong weight;
            using (var host = new EditorNativeHostSession(package, nativeLibrary))
                weight = host.SupportsStatistics ? host.ReadStatistics().ScheduleWeight : 0;
            return new(single, parallel, WarmupSeconds, skipped, MachineName(), Environment.ProcessorCount, weight);
        }
        finally
        {
            Volatile.Write(ref _running, 0);
        }
    }

    // One run; null when the effect ended during a warm-up.
    private static CpuCostRun? Run(SpawnableGroupPackage package, string library, int lanes, double warmup,
        double seconds, double framesPerSecond, string? budgetProfile, int? qualityTier)
    {
        using var host = new EditorNativeHostSession(package, library);
        if (!host.SupportsCostTiming || !host.SupportsStatistics)
            throw new NotSupportedException("The native runtime has no CPU cost timing; rebuild liberafx_native.");
        if (qualityTier is { } tier) host.SetQualityTier(tier);
        host.UseEffectWorld(lanes);
        if (budgetProfile is not null) host.UseBudgetProfile(budgetProfile);
        var delta = 1 / framesPerSecond;
        var time = 0.0;
        var warmupFrames = (int)Math.Ceiling(warmup * framesPerSecond);
        for (var frame = 0; frame < warmupFrames && host.RootVisible; ++frame)
        {
            time += delta;
            host.Advance(time, delta);
        }
        if (!host.RootVisible) return null;
        var frames = (int)Math.Ceiling(seconds * framesPerSecond);
        var times = new List<double>(frames);
        var particles = 0.0;
        var peak = 0UL;
        host.SetCostTiming(true);
        for (var frame = 0; frame < frames && host.RootVisible; ++frame)
        {
            time += delta;
            host.Advance(time, delta);
            times.Add(host.LastAdvanceSeconds * 1e3);
            var live = host.ReadStatistics().CpuParticles;
            particles += live;
            peak = Math.Max(peak, live);
        }
        var cost = host.ReadCostTiming();
        host.SetCostTiming(false);
        // #251 §6a: the smoothed advance time the effect world measured, what a game's world orders the effect by.
        var scheduleMs = host.ReadStatistics().ScheduleCostNs / 1e6;
        var count = Math.Max(times.Count, 1);
        double PerFrame(ulong ns) => ns / 1e6 / count;
        var mean = times.Count == 0 ? 0 : times.Average();
        var sorted = times.Order().ToArray();
        var p95 = sorted.Length == 0 ? 0 : sorted[Math.Clamp((int)Math.Ceiling(sorted.Length * 0.95) - 1, 0, sorted.Length - 1)];
        var particlesMs = PerFrame(cost.ParticlesNs);
        var childrenMs = PerFrame(cost.ChildrenNs);
        var fieldMs = PerFrame(cost.FieldTopologyNs);
        return new(lanes, times.Count, mean, p95, sorted.Length == 0 ? 0 : sorted[^1], particlesMs, childrenMs, fieldMs,
            Math.Max(0, mean - particlesMs - childrenMs - fieldMs), particles / count, peak, scheduleMs,
            PerFrame(cost.WorldFieldsNs), PerFrame(cost.LingeringWindNs), PerFrame(cost.SimulationFieldsNs));
    }

    /// <summary>The CPU's name where the system says it, else the architecture.</summary>
    public static string MachineName()
    {
        try
        {
            if (OperatingSystem.IsWindows())
            {
                using var key = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\CentralProcessor\0");
                if (key?.GetValue("ProcessorNameString") is string name && name.Trim().Length > 0) return name.Trim();
            }
            else if (OperatingSystem.IsLinux() && File.Exists("/proc/cpuinfo"))
            {
                var line = File.ReadLines("/proc/cpuinfo").FirstOrDefault(text => text.StartsWith("model name", StringComparison.Ordinal));
                if (line?.Split(':', 2) is [_, var model] && model.Trim().Length > 0) return model.Trim();
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException) { }
        return RuntimeInformation.ProcessArchitecture.ToString() + " CPU";
    }
}
