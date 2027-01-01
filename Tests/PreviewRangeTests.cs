using LiberaFx.Models.Graph;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

// #178 the preview time range: Auto plays until the effect ends (measured on the native runtime), effects that never
// end play on, and a range the user types is saved in the .lfxproj and restored for anyone opening the file.
internal static class PreviewRangeTests
{
    public static void Run()
    {
        Playback();
        Persistence();
        Measurement();
        EverySampleHasALength();
        Console.WriteLine("Preview range (Auto until the effect ends, saved custom range) passed.");
    }

    /// <summary>The Auto range needs a length of every effect: each bundled one can be measured, without an error of the runtime. A limit
    /// of a second is enough, since an effect that goes on has the answer "never ends" (#649).</summary>
    private static void EverySampleHasALength()
    {
        var library = Library();
        var wrong = new List<string>();
        foreach (var name in ParticleSamples.Names)
            try
            {
                var length = EffectLengthMeasurement.Measure(ParticleSamples.Create(name), library, 60, 1);
                if (length.Failure is not null || (length.Kind == EffectLengthKind.Ends ? length.Seconds <= 0 : string.IsNullOrEmpty(length.Reason)))
                    wrong.Add($"{name}: {length}");
            }
            catch (Exception exception) { wrong.Add($"{name}: {exception.GetType().Name} {exception.Message}"); }
        Require(wrong.Count == 0, "Every bundled effect has a length for the Auto range:\n" + string.Join("\n", wrong));
        Console.WriteLine($"Lengths: {ParticleSamples.Names.Count} bundled effects measured.");
    }

    private static void Playback()
    {
        using var playback = new EditorPlayback();
        Require(playback.IsAutoRange && playback.RangeEnd == 120 && !playback.IsEndless,
            "A new playback is Auto and uses 0-2 s until the length is known.");
        var raised = new List<PreviewTimeRange?>();
        playback.UserRangeChanged += (_, range) => raised.Add(range);

        playback.SetAutoLength(new EffectLength(EffectLengthKind.Ends, 1.5));
        Require(playback.RangeStart == 0 && playback.RangeEnd == 90 && raised.Count == 0,
            $"Auto with a 1.5 s effect plays 0-90 frames at 60 fps ({playback.RangeEnd}).");
        playback.Play();
        playback.Advance(2);
        Require(playback.IsPlaying && playback.LoopCount == 1 && Math.Abs(playback.Frame - 30) < 1e-6,
            $"Auto starts over when the effect ends ({playback.LoopCount}, {playback.Frame}).");
        // A length that is not a whole number of frames ends on the first frame at or after it.
        playback.SetAutoLength(new EffectLength(EffectLengthKind.Ends, 1.001));
        Require(playback.RangeEnd == 61 && playback.IsPlaying, $"The last frame covers the end ({playback.RangeEnd}).");

        playback.SetAutoLength(new EffectLength(EffectLengthKind.NeverEnds, Reason: "test"));
        Require(playback.IsEndless && playback.EndText == "∞" && playback.AutoRangeText.EndsWith("∞"),
            "An effect that never ends is endless and shows ∞.");
        playback.StopCommand.Execute(null);
        playback.Play();
        playback.Advance(10);
        Require(Math.Abs(playback.Frame - 600) < 1e-6 && playback.LoopCount == 0 && playback.IsPlaying &&
                Math.Abs(playback.ForwardSeconds - 10) < 1e-9 && playback.RangeEnd >= playback.Frame,
            $"Endless playback never wraps or stops, and the timeline window follows ({playback.Frame}, {playback.RangeEnd}).");

        playback.StopCommand.Execute(null);
        playback.EndText = playback.EndText;
        playback.StartText = playback.StartText;
        Require(playback.IsAutoRange && playback.IsEndless && raised.Count == 0, "Leaving the boxes unchanged keeps Auto.");
        playback.EndText = "1";
        Require(!playback.IsAutoRange && !playback.IsEndless && playback.RangeEnd == 60 &&
                raised.Count == 1 && raised[0] == new PreviewTimeRange(0, 1),
            "Typing an end makes a Custom range and reports it for the document.");
        playback.SetAutoLength(new EffectLength(EffectLengthKind.Ends, 3));
        Require(playback.RangeEnd == 60 && playback.AutoRangeText == "", "A new length does not move a Custom range.");
        playback.FpsText = "30";
        Require(playback.RangeEnd == 30 && Math.Abs(playback.RangeEndSeconds - 1) < 1e-12,
            "A Custom range keeps its seconds when the frame rate changes.");
        playback.FpsText = "60";

        playback.UseAutoRangeCommand.Execute(null);
        Require(playback.IsAutoRange && playback.RangeEnd == 180 && raised.Count == 2 && raised[1] is null,
            "Back to Auto follows the measured length again and reports Auto.");
        playback.ApplyDocumentRange(new PreviewTimeRange(0.5, 2));
        Require(!playback.IsAutoRange && playback.RangeStart == 30 && playback.RangeEnd == 120 && raised.Count == 2,
            "A document range applies without reporting a user edit.");
        playback.ApplyDocumentRange(null);
        Require(playback.IsAutoRange && playback.RangeEnd == 180 && raised.Count == 2, "A document without a range is Auto.");
        playback.EndText = "-5";
        Require(playback.IsAutoRange && raised.Count == 2, "An invalid range is refused and stays Auto.");

        // The Auto check box: off keeps the range on screen as Custom; on goes back to Auto in one click,
        // also for an endless effect (no need to type ∞).
        playback.AutoRange = false;
        Require(!playback.IsAutoRange && playback.RangeEnd == 180 && raised.Count == 3 && raised[2] == new PreviewTimeRange(0, 3),
            "Clearing Auto keeps the measured range as a Custom range.");
        playback.EndText = "1";
        playback.SetAutoLength(new EffectLength(EffectLengthKind.NeverEnds, Reason: "test"));
        playback.AutoRange = true;
        Require(playback.IsAutoRange && playback.IsEndless && playback.EndText == "∞" && raised.Count == 5 && raised[4] is null,
            "Checking Auto returns to the endless range without typing ∞.");
    }

    private static void Persistence()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(GraphDefaults.CreateEffect());
        var before = graph.CreateSnapshot();
        Require(graph.PreviewRange is null, "A new effect is Auto.");
        graph.SetRootPreviewRange(new PreviewTimeRange(0, 1));
        var after = graph.CreateSnapshot();
        Require(graph.PreviewRange == new PreviewTimeRange(0, 1) && !GraphSnapshot.ContentEquals(before, after) &&
                !GraphSnapshot.EquivalentIgnoringIds(before, after), "The range is document content.");
        Require(Throws(() => graph.SetRootPreviewRange(new PreviewTimeRange(1, 1))) &&
                Throws(() => graph.SetRootPreviewRange(new PreviewTimeRange(0, double.NaN))) &&
                graph.PreviewRange == new PreviewTimeRange(0, 1), "Empty or non-finite ranges are refused.");

        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        var json = System.Text.Encoding.UTF8.GetString(stream.ToArray());
        Require(json.Contains("\"PreviewRange\"") && json.Contains("\"format\": 1"),
            "The range is saved in the .lfxproj (format version 1).");
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        Require(loaded.Graph.PreviewRange == new PreviewTimeRange(0, 1), "Opening the file restores the range.");

        graph.History.Undo();
        Require(graph.PreviewRange is null, "Undo restores Auto.");
        graph.History.Redo();
        Require(graph.PreviewRange == new PreviewTimeRange(0, 1), "Redo restores the range.");
        graph.SetRootPreviewRange(null);
        using var autoStream = new MemoryStream();
        new ProjectFileService().SaveAsync(autoStream, graph).GetAwaiter().GetResult();
        autoStream.Position = 0;
        Require(ProjectDocumentReader.LoadAsync(autoStream).GetAwaiter().GetResult().Graph.PreviewRange is null,
            "An Auto document loads as Auto.");

        // MCP: set custom, read it back, then go back to Auto (each one undo step).
        using var playback = new EditorPlayback();
        string Mcp(string? mode, double? start = null, double? end = null)
        {
            var task = LiberaFx.Services.Mcp.PreviewRangeMcpTools.PreviewRange(
                new ActiveGraphProvider(graph), playback, mode, start, end);
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            return task.GetAwaiter().GetResult();
        }
        var set = Mcp("custom", 0.25, 1.5);
        Require(set.Contains("\"mode\":\"custom\"") && graph.PreviewRange == new PreviewTimeRange(0.25, 1.5) &&
                playback.RangeStart == 15 && playback.RangeEnd == 90, $"MCP sets a custom range ({set}).");
        var auto = Mcp("auto");
        Require(auto.Contains("\"mode\":\"auto\"") && graph.PreviewRange is null && playback.IsAutoRange, $"MCP goes back to Auto ({auto}).");
        graph.History.Undo();
        Require(graph.PreviewRange == new PreviewTimeRange(0.25, 1.5), "An MCP change is one undo step.");
        Require(Throws(() => Mcp("custom", 2, 1)) && Throws(() => Mcp("loop")), "MCP refuses a bad range or mode.");
        graph.SetRootPreviewRange(null);

        var bad = json.Replace("\"End\": 1", "\"End\": -1");
        Require(bad != json && Throws(() => ProjectDocumentReader.LoadAsync(
                new MemoryStream(System.Text.Encoding.UTF8.GetBytes(bad))).GetAwaiter().GetResult()),
            "A file with an invalid range does not load.");
    }

    // The notes about values are a list, which a record compares by its place in memory.
    private static bool Same(EffectLength left, EffectLength right) =>
        left with { Values = null } == right with { Values = null } && Notes(left).SequenceEqual(Notes(right));
    private static IEnumerable<string> Notes(EffectLength length) => (length.Values ?? []).Select(value => $"{value.Note}: {string.Join(", ", value.Nodes)}");

    private static void Measurement()
    {
        var library = Library();
        // A burst that ends: the length is positive, the same every time and frame-exact at the measured rate.
        var ends = ParticleSamples.Create(EndingSample);
        var first = EffectLengthMeasurement.Measure(ends, library, 60);
        var second = EffectLengthMeasurement.Measure(ends, library, 60);
        Require(first.Kind == EffectLengthKind.Ends && first.Seconds > 0 && first.Seconds < EffectLengthMeasurement.MaximumSeconds &&
                Same(first, second), $"{EndingSample} ends at the same time every run ({first}).");
        Require(Math.Abs(first.Seconds * 60 - Math.Round(first.Seconds * 60)) < 1e-6, "The length is a whole frame.");
        var at30 = EffectLengthMeasurement.Measure(ends, library, 30);
        Require(at30.Kind == EffectLengthKind.Ends && Math.Abs(at30.Seconds - first.Seconds) <= 1 / 30.0 + 1e-9,
            $"Another frame rate gives the same length within a frame ({at30.Seconds} vs {first.Seconds}).");

        // #368: the second rocket of Fireworks waits 0.7 s in a Delay, rises 1.2 s and bursts for 2.5 s; then the effect is over.
        var fireworks = EffectLengthMeasurement.Measure(ParticleSamples.Create("Fireworks"), library, 60);
        Require(fireworks.Kind == EffectLengthKind.Ends && Math.Abs(fireworks.Seconds - 4.4) < .05,
            $"Fireworks ends by itself after its second rocket ({fireworks}).");

        // AutoDestroyWhenIdle decides whether the engine destroys the instance, not whether the effect visibly ends.
        var kept = EffectLengthMeasurement.Measure(ends with { AutoDestroyWhenIdle = false }, library, 60);
        Require(Same(kept, first), $"AutoDestroyWhenIdle off gives the same length ({kept}).");
        var reference = EffectLengthMeasurement.Measure(ParticleSamples.Create("ReferenceExplosion"), library, 60);
        Require(Same(reference, new(EffectLengthKind.Ends, 4)), $"ReferenceExplosion (AutoDestroyWhenIdle off) ends at 4 s ({reference}).");
        var continuous = EffectLengthMeasurement.Measure(ParticleSamples.Create(ContinuousSample), library, 60, 3);
        Require(continuous.Kind == EffectLengthKind.NeverEnds && continuous.Reason!.Contains("3 s"),
            $"A continuous emitter does not end within the limit ({continuous}).");

        // A new document holds nothing with a length: its range is not the one step after which Core ends it (#369), or a
        // seek made before the first node is measured would be held at the first frame. A Life Time is a length.
        var blank = new GraphWorkspaceViewModel(new UndoRedoManager());
        var empty = EffectLengthMeasurement.Measure(blank.CreateSnapshot(), library, 60);
        var playback = new EditorPlayback();
        playback.SetAutoLength(empty);
        playback.TimeSeconds = .25;
        Require(empty.Kind == EffectLengthKind.NeverEnds && Math.Abs(playback.TimeSeconds - .25) < 1e-9,
            $"An empty effect does not hold the timeline at its first frame ({empty}, {playback.TimeSeconds}).");
        blank.CreateNode(new LiberaFx.Models.Graph.GraphNodeKind("LifeTime"));
        var life = EffectLengthMeasurement.Measure(blank.CreateSnapshot(), library, 60);
        Require(life.Kind == EffectLengthKind.Ends && life.Seconds > 0.1, $"A Life Time alone is a length ({life}).");

        // GPU particles: last spawn + longest lifetime; a rate forever or a fluid has no end.
        var debris = EffectLengthMeasurement.Measure(LiberaFx.Tests.CollideFixtures.Debris(), library, 60);
        Require(Same(debris, new(EffectLengthKind.Ends, 3)), $"A GPU burst with Lifetime 3 ends at 3 s ({debris}).");
        var morph = EffectLengthMeasurement.Measure(ParticleSamples.Place(LiberaFx.Tests.MorphFixtures.GpuLogoMorph(), "GpuLogoMorph"), library, 60);
        Require(morph.Kind == EffectLengthKind.Ends && morph.Seconds >= 6, $"The GPU logo morph ends after its 6 s lifetime ({morph}).");
        var rate = EffectLengthMeasurement.Measure(ParticleSamples.Create(GpuSample), library, 60);
        Require(rate.Kind == EffectLengthKind.NeverEnds && rate.Reason!.Contains("rate forever"),
            $"GPU particles spawning at a rate never end ({rate}).");
        var hosted = EffectLengthMeasurement.Measure(LiberaFx.Tests.TwinFixtures.GpuCameraDustAhead(), library, 60);
        Require(hosted.Kind == EffectLengthKind.NeverEnds && hosted.Reason!.Contains("rate forever"),
            $"GPU particles fed at a rate by an Emission card never end ({hosted}).");
        var longLived = EffectLengthMeasurement.Measure(LiberaFx.Tests.TwinFixtures.GpuGlowTrails(), library, 60);
        Require(longLived.Kind == EffectLengthKind.NeverEnds, $"GpuGlowTrails never ends ({longLived}).");
        var fluid = EffectLengthMeasurement.Measure(ParticleSamples.Create("FluidSmoke"), library, 60);
        Require(fluid.Kind == EffectLengthKind.NeverEnds && fluid.Reason!.Contains("fluid"), $"A fluid has no lifetime ({fluid}).");
        using var cancel = new CancellationTokenSource();
        cancel.Cancel();
        Require(Throws(() => EffectLengthMeasurement.Measure(ParticleSamples.Create(ContinuousSample), library, 60, 3, cancel.Token)),
            "A measurement can be cancelled.");
    }

    private const string EndingSample = "HitMarkBasic";
    private const string ContinuousSample = "CpuFountain";
    private const string GpuSample = "GpuCurlTurbulence";

    private static string Library() =>
        Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath();

    private static bool Throws(Action action)
    {
        try { action(); return false; }
        catch (Exception ex) when (ex is InvalidDataException or ArgumentException or OperationCanceledException or
            InvalidOperationException or System.Text.Json.JsonException or ModelContextProtocol.McpException) { return true; }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
