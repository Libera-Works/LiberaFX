using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

// #187 the Motion graph of the preview: numbers written by hand, the same place for the same time, random places per copy and loop,
// a broken graph, and that no package, list or placed effect ever sees it. Run by --preview-motion.
internal static class PreviewMotionGraphTests
{
    private static readonly PreviewMotion Graph = new() { Kind = PreviewMotionKind.Graph, ScatterCount = 8 };

    public static void Run()
    {
        ReadyMade();
        Random();
        Refused();
        Document();
        NeverExported();
        Mcp();
        Console.WriteLine("  Motion graph: ring, circle, sphere and scatter, random places, refused nodes, document, packages and MCP");
    }

    private static void ReadyMade()
    {
        var ring = PreviewMotionEvaluator.Instances(Graph, 1.5, 0, null);
        Require(ring.Length == 8, "Eight copies play.");
        for (var copy = 0; copy < 8; copy++)
        {
            var angle = copy / 8d * 2 * Math.PI + 1.5 * .8;
            Expect(ring[copy], [1, 0, 0, 2 * Math.Cos(angle), 0, 1, 0, 0, 0, 0, 1, 2 * Math.Sin(angle), 0, 0, 0, 1], $"copy {copy} of the ring");
        }
        foreach (var seconds in new[] { 0, .4, 3.7, 12 })
        {
            var circle = new PreviewMotion { Kind = PreviewMotionKind.Circle, Radius = 3, Speed = 1.25 };
            Expect(One(circle, seconds), Place(3 * Math.Cos(seconds * 1.25), 0, 3 * Math.Sin(seconds * 1.25)), $"the circle at {seconds} s");
            var angle = seconds * 1.25;
            var elevation = Math.Sin(angle * .7) * Math.PI / 2;
            Expect(One(circle with { Kind = PreviewMotionKind.Sphere }, seconds),
                Place(3 * Math.Cos(elevation) * Math.Cos(angle), 3 * Math.Sin(elevation), 3 * Math.Cos(elevation) * Math.Sin(angle)), $"the sphere at {seconds} s");
        }
        // The same time gives the same place, whatever was asked before.
        var first = PreviewMotionEvaluator.Instances(Graph, 2, 3, null);
        PreviewMotionEvaluator.Instances(Graph, 9, 5, null);
        PreviewMotionEvaluator.Instances(Graph, .1, 0, null);
        Require(Same(first, PreviewMotionEvaluator.Instances(Graph, 2, 3, null)), "Scrubbing back shows the same places.");
        // The matrix keeps its rows and columns (Transform's Y angle turns the other way than Yawed's), and a place outside the limit is
        // moved to it.
        var turned = Shot(("rotation", new[] { 0d, -90, 0 }), ("position", new[] { 5000d, 1, 2 }));
        Expect(PreviewMotionEvaluator.Instances(Graph with { ScatterCount = 1 }, 0, 0, null, turned)[0],
            PreviewMotionEvaluator.Yawed(new(1000, 1, 2), Math.PI / 2), "a turn around Y at the limit");
        // A standard module works in it: Wave, a Square, holds the copy at 2 m and then at -2 m.
        var wave = StandardModuleInstance.Create(CpuParticleModuleLibrary.WaveId, Guid.NewGuid(), null, 0, 0, ("Shape", 2), ("Amplitude", 2d));
        var (clock, place) = (Node("Time"), Node("ComposeVector3"));
        var moved = Shot();
        var pose = moved.Nodes.Single(node => node.Kind == Node("Transform").Kind);
        moved = moved with { Nodes = [.. moved.Nodes, wave.Node, clock, place], Connections = [.. moved.Connections, new(clock.Id, wave.Node.Id, wave.In("Time"), GraphNodeDefinition.Find(clock.Kind)!.OutputPorts?.FirstOrDefault()?.Id),
            new(wave.Node.Id, place.Id, "x", wave.Out("Value")), new(place.Id, pose.Id, "position", "value")] };
        Expect(PreviewMotionEvaluator.Instances(Graph, .25, 0, null, moved)[0], Place(2, 0, 0), "a Wave in the graph");
        Expect(PreviewMotionEvaluator.Instances(Graph, .75, 0, null, moved)[0], Place(-2, 0, 0), "a Wave in the graph, half a turn later");
        Expect(PreviewMotionEvaluator.Instances(Graph, 0, 0, null, Unwired())[7], Place(0, 0, 0), "a graph without a wire to its output");
    }

    private static void Random()
    {
        var scattered = PreviewMotionGraph.ReadyMade(new PreviewMotion { Kind = PreviewMotionKind.Scatter, ScatterSize = new(3, 1, 2), ScatterSeed = 70000 })!;
        double[][] Loop(GraphSnapshot graph, long loop) => PreviewMotionEvaluator.Instances(Graph, 1, loop, null, graph);
        var places = Enumerable.Range(0, 4).SelectMany(loop => Loop(scattered, loop)).Select(matrix => matrix[3]).ToArray();
        Require(places.Distinct().Count() == 32, "Each copy has its own place, and another one in each loop.");
        // To keep the places, wire Index into Seed.
        var copy = Node(PreviewMotionGraph.CopyKind);
        var kept = scattered with
        {
            Nodes = [.. scattered.Nodes, copy],
            Connections = [.. scattered.Connections, .. scattered.Nodes.Where(node => ParticleRandomLowering.IsRandom(node.Kind))
                .Select(node => new GraphConnectionSnapshot(copy.Id, node.Id, "seed", "index"))]
        };
        Require(Same(Loop(kept, 0), Loop(kept, 6)) && Loop(kept, 0).Select(matrix => matrix[3]).Distinct().Count() == 8,
            "With Index wired into Seed each copy keeps its place in every loop.");
    }

    private static void Refused()
    {
        foreach (var kind in new[] { "PreviousValue", "LoopClock", "Signal", "InputProperty", "OwnerMatrix", "RenderParticle", "EffectAge", "PointSetSample" })
        {
            var node = Node(kind);
            var graph = PreviewMotionGraph.CreateDefault();
            graph = graph with { Nodes = [.. graph.Nodes, node] };
            try { PreviewMotionCompilation.Compile(graph); }
            catch (InvalidDataException ex)
            {
                Require(NodeAvailability.TryGetNode(ex, out var id, out _) && id == node.Id && ex.Message.Contains("Motion graph"),
                    $"{kind}: the message names the node and the place ({ex.Message}).");
                continue;
            }
            throw new InvalidOperationException(kind + " must not be usable in the Motion graph.");
        }
    }

    private static void Document()
    {
        var graph = Workspace();
        using var playback = new EditorPlayback();
        Require(graph.MotionGraph is null, "A new effect has no Motion graph.");
        graph.SetRootPreviewMotion(new() { Kind = PreviewMotionKind.Circle, Radius = 5, ScatterCount = 6 });
        Require(graph.EnterPreviewMotion() && graph.IsPreviewMotionGraph && graph.MotionGraph is not null &&
                graph.PreviewMotion is { Kind: PreviewMotionKind.Graph, ScatterCount: 1 }, "Edit as graph opens the circle as a graph with one copy.");
        void Apply() => playback.ApplyDocumentMotion(graph.PreviewMotion, graph.MotionGraph);
        Apply();
        Require(playback.MotionProblem is null && Math.Abs(EditorPlayback.PreviewInstances(playback.Snapshot)[0][3] - 5) < 1e-5, "The graph plays the circle's radius.");
        var radius = graph.Nodes.Single(node => node.Name.StartsWith("Radius", StringComparison.Ordinal));
        graph.SetParameter(radius, "value", JsonSerializer.SerializeToElement(7d));
        Apply();
        Require(Math.Abs(EditorPlayback.PreviewInstances(playback.Snapshot)[0][3] - 7) < 1e-5, "An edit in the graph moves the preview.");
        // A graph that cannot run: the last good one goes on, and the panel says why.
        var good = graph.CreateSnapshot();
        var broken = PreviewMotionGraph.With(good, graph.MotionGraph! with { Nodes = [.. graph.MotionGraph!.Nodes, Node("LoopClock")] });
        playback.ApplyDocumentMotion(good.PreviewMotion, PreviewMotionGraph.Find(broken)!.ChildGraph);
        Require(playback.HasMotionProblem && playback.HasMotionProblemNode && Math.Abs(EditorPlayback.PreviewInstances(playback.Snapshot)[0][3] - 7) < 1e-5,
            $"A broken graph leaves the last places standing ({playback.MotionProblem}).");
        Apply();
        Require(!playback.HasMotionProblem, "A repaired graph has no message.");
        playback.ApplyDocumentMotion(good.PreviewMotion, PreviewMotionGraph.Find(broken)!.ChildGraph, otherDocument: true);
        Require(Math.Abs(EditorPlayback.PreviewInstances(playback.Snapshot)[0][3] - 7) > 1, "Another document never plays the graph of this one.");

        // An edit of the motion leaves the effect playing; an edit of the effect does not.
        var edited = graph.CreateSnapshot();
        graph.SetParameter(radius, "value", JsonSerializer.SerializeToElement(8d));
        graph.SetRootPreviewMotion(graph.PreviewMotion! with { ScatterCount = 3 });
        var moved = PreviewMotionGraph.Strip(graph.CreateSnapshot());
        Require(PreviewHost.SameEffect(PreviewMotionGraph.Strip(edited), moved) && !PreviewHost.SameEffect(moved, moved with { WarmupTime = 1 }),
            "Only an edit of the effect sends the effect again.");

        // Another choice keeps the graph; the canvas of the effect never shows the container.
        graph.NavigateToGraph(0);
        graph.SetRootPreviewMotion(graph.PreviewMotion! with { Kind = PreviewMotionKind.Stationary });
        Require(graph.MotionGraph is not null && graph.Nodes.All(node => !PreviewMotionGraph.Is(node.Definition.Kind)), "Another choice keeps the graph.");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        Require(GraphSnapshot.ContentEquals(PreviewMotionGraph.Find(loaded)!.ChildGraph!, graph.MotionGraph!), "The file keeps the graph.");
        while (graph.PreviewMotion?.Kind != PreviewMotionKind.Circle) graph.History.Undo();
        Require(graph.MotionGraph is null, "Undo takes the graph away again.");
        var container = PreviewMotionGraph.Container(PreviewMotionGraph.CreateDefault());
        Throws(() => GraphLayers.Validate(new([container, container with { Id = Guid.NewGuid() }], [])), "Two Motion graphs");
        Throws(() => GraphLayers.Validate(new([Node("SpawnableGroup") with { ChildGraph = new([container], []) }], [])), "A Motion graph inside a group");
    }

    private static void NeverExported()
    {
        foreach (var name in new[] { "DirectRubberBand", "CpuPointAttributes", "GpuGalaxy" }.Where(LiberaFx.Services.Samples.ParticleSamples.Names.Contains))
        {
            var plain = LiberaFx.Services.Samples.ParticleSamples.Create(name);
            var moved = PreviewMotionGraph.With(plain, PreviewMotionGraph.CreateDefault()) with { PreviewMotion = Graph };
            Require(ReferenceEquals(PreviewMotionGraph.Strip(plain), plain) && PreviewMotionGraph.Strip(moved).Nodes.SequenceEqual(plain.Nodes), "Strip takes the container out.");
            Require(Package(plain).SequenceEqual(Package(moved)), name + ": the package is the same with and without a Motion graph.");
            var id = Guid.NewGuid();
            Require(GraphSnapshot.ContentEquals(LiberaFx.Services.Assets.EffectNodeAssets.ToTemplate(plain, id, name) with { PreviewMotion = null },
                LiberaFx.Services.Assets.EffectNodeAssets.ToTemplate(moved, id, name) with { PreviewMotion = null }), name + ": a placed effect has no Motion graph.");
        }
    }

    private static void Mcp()
    {
        var graph = Workspace();
        using var playback = new EditorPlayback();
        JsonElement Call(string? kind = null, int? count = null, bool? asGraph = null)
        {
            var task = LiberaFx.Services.Mcp.PreviewMotionMcpTools.PreviewMotion(new ActiveGraphProvider(graph), playback, kind, scatterCount: count, asGraph: asGraph);
            Dispatcher.UIThread.RunJobs();
            return JsonDocument.Parse(task.GetAwaiter().GetResult()).RootElement.Clone();
        }
        var answer = Call("graph", 3);
        Require(answer.GetProperty("kind").GetString() == "graph" && answer.GetProperty("instances").GetArrayLength() == 3 &&
                answer.GetProperty("graphNodeId").GetGuid() == PreviewMotionGraph.Find(graph.CreateSnapshot())!.Id, $"MCP makes the graph and names its node ({answer}).");
        graph.History.Undo();
        Require(graph.MotionGraph is null && graph.PreviewMotion is null, "That is one undo step.");
        Require(Call("circle", asGraph: true).GetProperty("instances").GetArrayLength() == 1 && graph.PreviewMotion?.Kind == PreviewMotionKind.Graph, "MCP turns a circle into a graph.");
        Throws(() => Call("path", asGraph: true), "A path as a graph");
    }

    private static GraphWorkspaceViewModel Workspace()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(GraphDefaults.CreateEffect());
        return graph;
    }

    private static GraphNodeSnapshot Node(string kind)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static GraphSnapshot Shot(params (string Id, double[] Value)[] values)
    {
        var graph = Unwired();
        var transform = Node("Transform") with { Parameters = values.Select(item => new NodeParameterSnapshot(item.Id, "vector3", JsonSerializer.SerializeToElement(item.Value))).ToArray() };
        return graph with { Nodes = [.. graph.Nodes, transform], Connections = [new(transform.Id, graph.Nodes[0].Id, "matrix", "value")] };
    }

    private static GraphSnapshot Unwired() =>
        new([PreviewMotionGraph.CreateDefault().Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind)], []);

    private static byte[] Package(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
    private static double[] One(PreviewMotion motion, double seconds) => PreviewMotionEvaluator.Instances(motion, seconds, 0, null).Single();
    private static double[] Place(double x, double y, double z) => [1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1];
    private static bool Same(double[][] left, double[][] right) => left.Zip(right).All(pair => pair.First.SequenceEqual(pair.Second));

    private static void Expect(double[] actual, double[] wanted, string what) => Require(actual.Zip(wanted).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5),
        $"{what}: {string.Join(", ", actual)} instead of {string.Join(", ", wanted)}.");

    private static void Throws(Action action, string what)
    {
        try { action(); }
        catch (Exception ex) when (ex is InvalidDataException or ModelContextProtocol.McpException) { return; }
        throw new InvalidOperationException(what + " must be refused.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
