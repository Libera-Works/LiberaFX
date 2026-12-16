using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #231 Hide or Stop (docs/design/quality-lod.md §8.1): a Spawnable Group or CPU / GPU Particle row set to Stop writes
// the tiers it is off at into the root render configuration ("simulationStops"); Hide (the default) writes nothing.
public static partial class QualityLodTests
{
    private static void Stops()
    {
        QualityLevels.Presets = [];
        // Hide (the default): nothing about the simulation reaches the package, even with rows off at some tiers.
        var graph = Document(out var debris, out var chunks, "[true,false,[0],true,true]");
        Require(!ScopeLevels(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)), null).TryGetProperty(DrawLevelsLowering.StopsProperty, out _),
            "Hide rows write no simulationStops.");

        // Debris stops where it is off (Medium); a band list (High) is not off: LOD never stops a simulation.
        graph = DrawLevelsEdits.SetStop(graph, debris.Id, true);
        // Chunks (inside Debris) stops too: off where its group is off, and on Low where its own row is off.
        graph = DrawLevelsEdits.SetStop(graph, chunks.Id, true);
        graph = DrawLevelsEdits.SetTierOn(graph, chunks.Id, 0, false);
        var smoke = graph.Nodes.Single(node => node.Name == "Smoke");
        // Smoke's cards are off on Low, its draw row is on everywhere: as a Stop row it never stops.
        graph = DrawLevelsEdits.SetStop(graph, smoke.Id, true);
        var stops = ScopeLevels(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)), null).GetProperty(DrawLevelsLowering.StopsProperty);
        var expected = $"[{{\"kind\":\"spawnable\",\"container\":\"{debris.Id:D}\",\"tiers\":2}}," +
            $"{{\"kind\":\"cpu\",\"container\":\"{debris.Id:D}\",\"system\":\"{chunks.Id:D}\",\"tiers\":3}}]";
        Require(stops.GetRawText() == expected, "Stop rows write the tiers they are off at: " + stops.GetRawText());

        // Back to Hide: nothing is written.
        graph = DrawLevelsEdits.SetStop(DrawLevelsEdits.SetStop(graph, debris.Id, false), chunks.Id, false);
        Require(!ScopeLevels(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)), null).TryGetProperty(DrawLevelsLowering.StopsProperty, out _),
            "Rows back on Hide write no simulationStops.");

        // Only rows that simulate have the setting.
        var card = DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).First(place => place.Row.Kind == DrawLevelsRowKind.Card).Row.Node;
        Rejected(() => DrawLevelsEdits.SetStop(graph, card.Id, true), "only draws", "Stop on a renderer card");
        Require(DrawLevels.CanStop(debris) && DrawLevels.CanStop(chunks) && !DrawLevels.CanStop(card), "Groups and particles can stop, cards cannot.");
    }
}

// #231 in the native runtime (--quality-stop; LIBERAFX_PREVIEW_NATIVE_LIBRARY): a Stop row follows the host's tier at
// each advance, nothing is replayed when it comes back, and the same tier sequence plays the same frames.
public static partial class QualityLodTests
{
    public static void RunNative()
    {
        RenderTargets.ResetCurrent();
        var presets = QualityLevels.Presets;
        try
        {
            NativeCpuStop();
            NativeGroupStop();
            NativeFade();
        }
        finally { QualityLevels.Presets = presets; }
        Console.WriteLine("Quality Stop: CPU systems and Spawnable Groups stop and resume with the tier, deterministically.");
    }

    // The CPU fountain, its CPU Particle set to Stop and off on Low.
    private static void NativeCpuStop()
    {
        QualityLevels.Presets = [];
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj");
        using var stream = new MemoryStream(File.ReadAllBytes(path));
        var root = LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        var system = DrawLevelsTree.Walk(DrawLevelsTree.Build(root)).First(place => place.Row.Node.Kind.Value == "CpuParticle").Row.Node;
        root = DrawLevelsEdits.SetTierOn(DrawLevelsEdits.SetStop(root, system.Id, true), system.Id, 0, false);
        var package = SpawnableGroupPackage.Compile(root);
        ulong[] Play(int[] tiers)
        {
            using var host = new LiberaFx.Services.Preview.EditorNativeHostSession(package, LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            var counts = new ulong[tiers.Length];
            for (var frame = 0; frame < tiers.Length; frame++)
            {
                host.SetQualityTier(tiers[frame]);
                host.Advance((frame + 1) / 60.0, 1 / 60.0);
                counts[frame] = (ulong)host.ReadStatistics().SystemList.Where(item => item.SystemId == system.Id).Sum(item => (long)item.Particles);
            }
            return counts;
        }
        // Low 30 frames, High 60, Low 10, High 30.
        var sequence = Enumerable.Repeat(0, 30).Concat(Enumerable.Repeat(2, 60)).Concat(Enumerable.Repeat(0, 10)).Concat(Enumerable.Repeat(2, 30)).ToArray();
        var counts = Play(sequence);
        Require(counts.Take(30).All(count => count == 0), "A CPU system stopped at Low has no particles: " + string.Join(",", counts.Take(30)));
        Require(counts[89] > 0, "Back at High it simulates.");
        Require(counts.Skip(90).Take(10).All(count => count == 0), "Stopping again clears it at once.");
        // No catch-up: the first frame back holds at most what one frame spawns (well under the 60-frame count).
        Require(counts[100] < counts[89] / 4 + 1 && counts[129] > 0, $"It resumes empty, without a burst: {counts[100]} vs {counts[89]}.");
        Require(Play(sequence).SequenceEqual(counts), "The same tier sequence gives the same frames.");
    }

    // Debris (a Spawnable Group) set to Stop and off on Medium.
    private static void NativeGroupStop()
    {
        QualityLevels.Presets = [];
        var graph = Document(out var debris, out _, "[true,false,true,true,true]");
        graph = DrawLevelsEdits.SetStop(graph, debris.Id, true);
        var spawn = graph.Nodes.Single(node => node.Kind == GraphNodeKind.InputSignal);
        using var host = new LiberaFx.Services.Preview.EditorNativeHostSession(
            SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)), LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        var time = 0.0;
        void Frame(int tier)
        {
            host.SetQualityTier(tier);
            time += 1 / 60.0;
            host.Advance(time, 1 / 60.0);
        }
        Frame(1);
        host.SendSignal(spawn.Id);
        Frame(1);
        Require(host.ActiveCount == 0, "A Spawnable Group stopped at Medium drops its spawns.");
        // #254: the dropped spawn is counted in the effect statistics (counter qualityStopSpawns, Limits.json order).
        var counterIndex = LiberaFx.Models.Graph.LimitRegistry.Counters.Select((counter, index) => (counter, index))
            .Single(item => item.counter.Id == "qualityStopSpawns").index;
        Require(host.ReadStatistics().Counters[counterIndex] == 1, "A spawn dropped while stopped is counted.");
        Frame(2);
        Require(host.ActiveCount == 0, "Nothing is replayed when it comes back.");
        host.SendSignal(spawn.Id);
        Frame(2);
        Require(host.ActiveCount == 1, "At High it spawns.");
        Frame(1);
        Require(host.ActiveCount == 0, "Turning off ends its running instances.");
    }
}
