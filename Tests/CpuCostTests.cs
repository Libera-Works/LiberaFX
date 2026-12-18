using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Timeline;

namespace LiberaFx.Tests;

// #271: the effect's CPU cost on this machine, measured in the editor's native runtime (EffectWorld, steady state after
// the warm-up) on one thread and on several, with its sections; the Statistics card's block, the MCP report and the
// timeline hold that keeps engine previews still while it runs. Times are not compared with fixed numbers (this
// machine's load varies): only that they are there and add up.
internal static class CpuCostTests
{
    public static void Run()
    {
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        var report = EffectStatisticsMeasurement.Measure(LoadSample("CpuFountain"), library, 0.5, cpuCost: true);
        var cost = report.CpuCost ?? throw new Exception("CPU cost: no report with cpuCost.");
        var single = cost.Single;
        Require(single.Threads == 1 && single.Frames == 30 && !cost.WarmupSkipped, "one thread, 30 frames after the warm-up");
        Require(single.MeanMs > 0 && single.P95Ms > 0 && single.MaxMs >= single.P95Ms, "frame times");
        Require(single.ParticlesMs > 0 && single.MeanParticles > 0 && single.PeakParticles > 0, "the fountain's particles take time");
        Require(single.ParticlesMs + single.ChildrenMs + single.FieldTopologyMs <= single.MeanMs + 1e-9 &&
                Math.Abs(single.ParticlesMs + single.ChildrenMs + single.FieldTopologyMs + single.RestMs - single.MeanMs) < 1e-6,
            "the sections and the rest add up to the frame");
        if (EffectCpuCostMeasurement.ParallelLanes > 1)
            Require(cost.Parallel is { Frames: 30, MeanMs: > 0, ParticlesMs: > 0 } parallel &&
                    parallel.Threads == EffectCpuCostMeasurement.ParallelLanes, "the parallel run");
        Require(cost.LogicalCores == Environment.ProcessorCount && cost.Machine.Length > 0, "the machine");
        Require(cost.CompiledWeight == report.Last.ScheduleWeight, "the compiled weight is the #251 estimate");
        Require(single.ScheduleMs > 0, "the effect world measured the schedule time");

        var lines = report.Lines();
        Require(lines.Any(line => line.StartsWith("CPU on this machine (1 thread", StringComparison.Ordinal)) &&
                lines.Any(line => line.Contains("Spawn, Signals and the rest")) &&
                lines.Any(line => line.Contains("Spawnable children")) && lines.Any(line => line.Contains("Field/Topology")) &&
                lines.Any(line => line.Contains("Not included: rendering, GPU")), "the card's block: " + string.Join("; ", lines));
        var json = JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(report));
        Require(json.Contains("\"cpuCost\":{\"single\":{\"threads\":1") && json.Contains("\"restMs\"") &&
                json.Contains("\"compiledWeight\"") && json.Contains("\"caveat\"") && !json.Contains("\"measuredMs\":0,") && !json.Contains("\"measuredMs\":0}"),
            "MCP cpuCost and schedule.measuredMs: " + json);

        // An effect that ends within the warm-up is measured over its whole life.
        var burst = EffectStatisticsMeasurement.Measure(LoadSample("ReferenceHitImpact"), library, 0.5, cpuCost: true).CpuCost!;
        Require(burst.WarmupSkipped && burst.Single.Frames is > 0 and < 30 && burst.Single.MeanMs > 0,
            "ReferenceHitImpact (0.35 s) is measured over its whole life: " + string.Join("; ", burst.Lines()));
        Require(burst.Lines()[0].Contains("the whole effect"), "the card says the warm-up was skipped");

        // Spawnable children: Fireworks starts child instances, so their spawn and retirement take time.
        var fireworks = EffectStatisticsMeasurement.Measure(LoadSample("Fireworks"), library, 2, cpuCost: true).CpuCost!;
        Require(fireworks.Single.ChildrenMs > 0, "Fireworks' children take time: " + string.Join("; ", fireworks.Lines()));

        // #298: World Fields show their part of Field/Topology, with Simulation Fields and the lingering wind inside it.
        var puff = EffectStatisticsMeasurement.Measure(LoadSample("FieldVortexPuff"), library, 0.5, cpuCost: true).CpuCost!;
        Require(puff.Single.SimulationFieldsMs > 0 && puff.Single.WorldFieldsMs >= puff.Single.SimulationFieldsMs &&
                puff.Single.FieldTopologyMs >= puff.Single.WorldFieldsMs && puff.Lines().Any(line => line.Contains("Simulation Fields")) &&
                puff.Single.ParticlesMs + puff.Single.ChildrenMs + puff.Single.FieldTopologyMs <= puff.Single.MeanMs + 1e-9,
            "FieldVortexPuff's Simulation Field takes time: " + string.Join("; ", puff.Lines()));
        var explosion = EffectStatisticsMeasurement.Measure(LoadSample("FieldExplosion"), library, 0.5, cpuCost: true).CpuCost!;
        Require(explosion.Single.LingeringWindMs > 0 && explosion.Single.WorldFieldsMs >= explosion.Single.LingeringWindMs &&
                explosion.Single.SimulationFieldsMs == 0, "FieldExplosion leaves wind: " + string.Join("; ", explosion.Lines()));
        Require(!lines.Any(line => line.Contains("World Fields")), "an effect without World Fields has no such line");

        // Without cpuCost nothing is measured twice.
        Require(EffectStatisticsMeasurement.Measure(LoadSample("CpuFountain"), library, 0.1).CpuCost is null, "cpuCost is opt-in");

        CardAndHold(lines);
        Console.WriteLine("CPU cost (CpuFountain):" + Environment.NewLine + string.Join(Environment.NewLine, cost.Lines()));
        Console.WriteLine("CPU cost (Fireworks):" + Environment.NewLine + string.Join(Environment.NewLine, fireworks.Lines().Take(6)));
    }

    // The card shows the block; the hold pauses the timeline, refuses Play, shows its text in the transport and plays
    // on afterwards.
    private static void CardAndHold(IReadOnlyList<string> lines)
    {
        var main = new MainViewModel();
        var pane = new PreviewPaneView { DataContext = new PreviewPaneViewModel(main) };
        var transport = new PlaybackTransport { DataContext = main.Playback, ShowFrameTools = true };
        var host = new Window { Width = 900, Height = 900, Content = new StackPanel { Children = { transport, pane } } };
        try
        {
            host.Show();
            foreach (var line in lines) main.StatisticsLines.Add(line);
            Dispatcher.UIThread.RunJobs();
            var texts = pane.GetVisualDescendants().OfType<SelectableTextBlock>().Select(block => block.Text ?? "").ToArray();
            Require(texts.Any(text => text.StartsWith("CPU on this machine", StringComparison.Ordinal)) &&
                    texts.Any(text => text.Contains("Spawnable children")), "the card lists the CPU block");

            var holdText = transport.FindControl<TextBlock>("HoldText")!;
            Require(!holdText.IsVisible, "no hold text while the timeline is free");
            main.Playback.Play();
            var hold = main.Playback.Hold("Timeline.HoldMeasuring");
            Dispatcher.UIThread.RunJobs();
            Require(!main.Playback.IsPlaying && holdText.IsVisible && (holdText.Text ?? "").Length > 0,
                "the hold pauses the timeline and says so");
            main.Playback.Play();
            Require(!main.Playback.IsPlaying, "Play does nothing while the timeline is held");
            var refused = false;
            try { main.Playback.Hold("Timeline.HoldMeasuring"); }
            catch (InvalidOperationException) { refused = true; }
            Require(refused, "a second hold is refused");
            hold.Dispose();
            hold.Dispose();
            Dispatcher.UIThread.RunJobs();
            Require(main.Playback.IsPlaying && !holdText.IsVisible, "the timeline plays on after the hold");
            main.Playback.Pause();
        }
        finally
        {
            if (host.IsVisible) host.Close();
            main.DisposeStorageFiles();
        }
    }

    private static GraphSnapshot LoadSample(string name)
    {
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj");
        using var stream = new MemoryStream(File.ReadAllBytes(path));
        RenderTargets.ResetCurrent();
        return ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new Exception("CPU cost: " + message);
    }
}
