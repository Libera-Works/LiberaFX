using LiberaFx.Services.Assets;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #82 W3-1: Ribbon renderer draws a ◆ topology by name; the Topology Graph picks
// Effect producers by Source name. Engines see the same package as before.
public static partial class TopologyLayerTests
{
    public static void Run()
    {
        VerifyLowering();
        VerifyMigration();
        VerifyWorkspace();
        VerifyParticles();
        VerifyRestoredRules();
        VerifyGpuParticles();
        VerifyGpuRibbonMaterials();
        MaterialParameterFixtures.VerifyGpuRibbonSamples();
        MaterialParameterFixtures.VerifyGpuRibbonAttributes();
        VerifyParticleRibbonRenderer();
        VerifyParticleTopologyGraph();
        VerifyInterpolate();
        VerifyGroups();
        TopologyDrawMatrixTests.Run();
        Console.WriteLine("Topology: ◆ names, lowering, errors, wired Point Lists, save/load, Add Node, particle Trail/Chain, GPU particle topologies and particle Topology Graphs passed.");
    }

    private static (GraphSnapshot Graph, GraphNodeSnapshot Draw, GraphNodeSnapshot List) Legacy()
    {
        var draw = Node(RibbonRendererCompiler.CpuTypeId);
        var list = Node(RibbonRendererCompiler.ListId) with { Name = "Sword" };
        var position = Node(GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.FloatX3).TypeId.ToString());
        return (new GraphSnapshot([draw, list, position],
            [new(list.Id, draw.Id, TopologyLayer.DrawPort), new(position.Id, list.Id, "position0")]), draw, list);
    }

    private static GraphSnapshot Named(string drawName = "Trail", string sourceName = "Sword", string producerName = "Sword",
        (GraphSnapshot Graph, GraphNodeSnapshot Draw, GraphNodeSnapshot List)? from = null)
    {
        var (legacy, draw, list) = from ?? Legacy();
        var nodes = legacy.Nodes.Select(node =>
            node.Id == draw.Id ? node with { Parameters = [.. node.Parameters ?? [], Text(TopologyLayer.DrawParameter, drawName)] } :
            node.Id == list.Id ? node with { Parameters = [Text(TopologyLayer.ProducerParameter, producerName)] } : node).ToArray();
        var source = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, sourceName));
        var output = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, "Trail"));
        var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
        var container = new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
            ChildGraph: new GraphSnapshot([source, output], [new(source.Id, output.Id, TopologyLayer.DrawPort)]));
        return new GraphSnapshot([.. nodes, container], legacy.Connections.Where(edge => edge.TargetPortId != TopologyLayer.DrawPort).ToArray());
    }

    private static void VerifyLowering()
    {
        var original = Legacy();
        var expected = EffectBinary.Compile(RibbonTestGraphs.Direct(original.Graph));
        var named = Named(from: original);
        Require(TopologyLayer.Names(named).SequenceEqual(["Trail"]) && TopologyLayer.Contains(named), "The document lists its ◆ topologies.");
        Require(EffectBinary.Compile(RibbonTestGraphs.Direct(named)).AsSpan().SequenceEqual(expected), "A named topology compiles to the same package as the wired draw.");
        var lowered = TopologyLayer.Lower(named);
        Require(ReferenceEquals(TopologyLayer.Lower(GraphLayers.StripLayers(lowered)), GraphLayers.StripLayers(lowered)) ||
                GraphSnapshot.ContentEquals(TopologyLayer.Lower(GraphLayers.StripLayers(lowered)), GraphLayers.StripLayers(lowered)),
            "Lowering twice (a nested compile) changes nothing.");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Named(drawName: "Missing"))), "not in this effect's World Topology graph");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Named(sourceName: "Shield"))), "has that Source name");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Named(sourceName: ""))), "needs a Source name");
        var doubled = Named();
        var container = GraphLayers.Find(doubled, GraphLayer.Topology)!;
        var extra = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, "Trail"));
        doubled = doubled with { Nodes = doubled.Nodes.Select(node => node.Id == container.Id
            ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, extra] } } : node).ToArray() };
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(doubled)), "Two Topology Outputs");
        var both = Named();
        var drawId = both.Nodes.Single(node => node.Kind == RibbonRendererSchema.CpuKind).Id;
        var listId = both.Nodes.Single(node => TopologyLayer.IsProducer(node.Kind)).Id;
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(both with { Connections = [.. both.Connections, new(listId, drawId, TopologyLayer.DrawPort)] })),
            "both names topology");
    }

    // ribbon-renderer-plan / #155: a Point List wired to a Direct Draw's Points pin for its Direct Ribbon Renderer is
    // first-class (a rope, a beam) and stays wired.
    private static void VerifyMigration()
    {
        var (legacy, draw, list) = Legacy();
        var card = draw with { Name = "Direct Ribbon Renderer", ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(draw) };
        var direct = Node(DirectDrawSchema.Kind) with { ChildGraph = new GraphSnapshot([card], []) };
        var authored = new GraphSnapshot([.. legacy.Nodes.Where(node => node.Id != draw.Id), direct],
            legacy.Connections.Select(edge => edge.TargetNodeId == draw.Id
                ? edge with { TargetNodeId = direct.Id, TargetPortId = RibbonRendererSchema.PointsPin(card.Id) } : edge).ToArray());
        Require(EffectBinary.Compile(RibbonTestGraphs.Direct(authored)).AsSpan().SequenceEqual(EffectBinary.Compile(RibbonTestGraphs.Direct(legacy))),
            "A Direct Ribbon Renderer compiles as its card drawn from the Direct Draw's scope.");
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(authored);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        Require(loaded.Graph.Connections.Any(edge => edge.SourceNodeId == list.Id && edge.TargetNodeId == direct.Id &&
                    edge.TargetPortId == RibbonRendererSchema.PointsPin(card.Id)) && TopologyLayer.Names(loaded.Graph).Count == 0,
            "A wired Direct Ribbon Renderer saves and reloads wired, without a Topology Graph.");
        Require(GraphNodeDefinition.Find(RibbonRendererSchema.CpuKind)!.InputPorts!.Single(port => port.Id == TopologyLayer.DrawPort) is { Hidden: false },
            "The Ribbon renderer shows its Points input.");
    }

    private static void VerifyWorkspace()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(RibbonTestGraphs.Direct(Named()));
        Require(workspace.TopologyNames().SequenceEqual(["Trail"]), "The workspace lists the Topology Graph's names.");
        var entry = NodeCatalogViewModel.BuildEntries(workspace, null, null).Single(item => item.Preset?.Kind == NamedNodePreset.Topology);
        Require(entry.Name == "◆ Trail" && entry.KindName == DirectDrawSchema.Kind.Value && entry.CanCreate,
            "Add Node shows ◆ Trail as a Direct Draw with a Direct Ribbon Renderer.");
        Require(NamedNodePreset.Parse(entry.DragIdentifier[NodeCatalogEntryViewModel.PresetPrefix.Length..]) == entry.Preset, "Drag identifiers round-trip.");
        var created = workspace.CreatePresetNode(entry.Preset!);
        var card = workspace.CreateSnapshot().Nodes.Single(node => node.Id == created.Id).ChildGraph!.Nodes
            .Single(node => node.Kind == RibbonRendererSchema.CpuKind);
        Require(TopologyLayer.Text(card, TopologyLayer.DrawParameter) == "Trail" && card.ChildGraph is not null &&
                card.Name == "Direct Ribbon Renderer",
            "◆ Trail places a Direct Draw whose Direct Ribbon Renderer draws that topology.");
        Require(!created.VisibleInputPorts.Any(port => port.Id == RibbonRendererSchema.PointsPin(card.Id)),
            "The card's Points pin is hidden while it names a topology.");
        try { workspace.CreateTopologyDrawNode("Missing"); throw new InvalidOperationException("An unknown topology was placed."); }
        catch (InvalidOperationException error) when (error.Message.Contains("not in this effect's World Topology graph", StringComparison.Ordinal)) { }

        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        Require(Format(stream) == LiberaFx.Models.FormatVersions.Project, "Named topologies save as format 1.");
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        Require(SavedGraph.Same(loaded.Graph, workspace.CreateSnapshot()), "Save and load keep the topology names.");
    }

    // W3-2: a CPU particle system as the Source, Trail / Chain in the Topology Graph.
    private static GraphSnapshot Particles(GraphNodeSnapshot rule, string sourceName = "Sparks", bool withRule = true)
    {
        var sample = BundledSamples.Open("CpuFountain");
        var system = sample.Nodes.First(node => TopologyLayer.IsParticleProducer(node.Kind));
        var nodes = sample.Nodes.Select(node => node.Id == system.Id
            ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != TopologyLayer.ProducerParameter), Text(TopologyLayer.ProducerParameter, sourceName)] }
            : node).ToList();
        nodes.Add(Node(RibbonRendererCompiler.CpuTypeId, Text(TopologyLayer.DrawParameter, "Wake")));
        var source = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, "Sparks"));
        var output = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, "Wake"));
        var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
        GraphConnectionSnapshot[] wires = withRule
            ? [new(source.Id, rule.Id, TopologyLayer.DrawPort), new(rule.Id, output.Id, TopologyLayer.DrawPort)]
            : [new(source.Id, output.Id, TopologyLayer.DrawPort)];
        nodes.Add(new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
            ChildGraph: new GraphSnapshot(withRule ? [source, rule, output] : [source, output], wires)));
        return sample with { Nodes = nodes };
    }

    // ribbon-renderer-plan: a Ribbon renderer card inside its particle.
    private static GraphSnapshot AsRibbonRenderer(GraphSnapshot graph, string? topology = null)
    {
        if (graph.Nodes.SingleOrDefault(node => RibbonRendererSchema.Is(node.Kind)) is not { } draw) return graph; // already inside
        if (topology is not null)
            draw = draw with { Parameters = [.. draw.Parameters!.Where(p => p.Id != TopologyLayer.DrawParameter), Text(TopologyLayer.DrawParameter, topology)] };
        var particle = graph.Nodes.First(node => GraphLayers.IsParticle(node.Kind));
        return graph with
        {
            Nodes = graph.Nodes.Where(node => node.Id != draw.Id).Select(node => node.Id == particle.Id
                ? node with { ChildGraph = (node.ChildGraph ?? new GraphSnapshot([], [])) is var child ? child with { Nodes = [.. child.Nodes, draw] } : null } : node).ToArray(),
            Connections = graph.Connections.Where(edge => edge.TargetNodeId != draw.Id).ToArray()
        };
    }

    private static void VerifyParticleRibbonRenderer()
    {
        var trail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(24)));
        var outside = Particles(trail);
        var inside = AsRibbonRenderer(outside);
        GraphValidator.ValidateDocument(inside);
        var ribbon = RibbonNode(inside).GetProperty("ribbon");
        Require(ribbon.GetProperty("topology").GetProperty("rule").GetString() == "trail" &&
                ribbon.GetProperty("sourceNodeId").GetGuid() == inside.Nodes.First(node => TopologyLayer.IsParticleProducer(node.Kind)).Id,
            "A CPU particle's Ribbon renderer draws its ◆ topology.");
        var empty = AsRibbonRenderer(outside, "");
        GraphValidator.ValidateDocument(empty);
        var package = SpawnableGroupPackageBinary.Deserialize(EffectBinary.Compile(RibbonTestGraphs.Direct(empty)));
        using (var scene = JsonDocument.Parse(package.RootRenderConfiguration))
            Require(!scene.RootElement.TryGetProperty("cpuParticles", out var drawn) ||
                    drawn.EnumerateArray().All(node => !(node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon")),
                "A Ribbon renderer without a topology draws nothing (and compiles).");
        var gpu = AsRibbonRenderer(GpuParticles(Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(16)))));
        GraphValidator.ValidateDocument(gpu);
        Require(GpuTopologyDraws(gpu, out _).EnumerateArray().Single().GetProperty("rule").GetString() == "trail",
            "A GPU particle's Ribbon renderer builds its ◆ topology on the GPU.");

        // Editor: a Ribbon renderer is added into the particle's own graph, the same card where the particle runs on the GPU.
        foreach (var sample in new[] { "CpuFountain", "GpuCurlTurbulence" })
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(BundledSamples.Open(sample));
            var particle = workspace.Nodes.First(node => GraphLayers.IsParticle(node.Definition.Kind));
            var inner = workspace.WorkspaceAtPath([particle.Id]);
            var kind = RibbonRendererSchema.CpuKind;
            var added = inner.CreateNode(kind, 720, 80);
            var saved = workspace.CreateSnapshot().Nodes.Single(node => node.Id == particle.Id);
            Require(saved.ChildGraph!.Nodes.Any(node => node.Id == added.Id && node.Kind == kind) &&
                    TopologyLayer.Text(saved.ChildGraph.Nodes.Single(node => node.Id == added.Id), TopologyLayer.DrawParameter) == "",
                $"{sample}: a Ribbon renderer is added inside the particle with no topology.");
            GraphValidator.ValidateDocument(workspace.CreateSnapshot());
            SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(workspace.CreateSnapshot()));
        }
    }

    private static JsonElement RibbonNode(GraphSnapshot graph)
    {
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)); // a package that is read again has no values that are the usual ones
        using var scene = JsonDocument.Parse(package.RootRenderConfiguration);
        return scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Single(node => node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon").Clone();
    }

    private static void VerifyParticles()
    {
        var trail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(24)),
            new NodeParameterSnapshot("maxAge", "float", JsonSerializer.SerializeToElement(0.75)));
        var graph = Particles(trail);
        var system = graph.Nodes.First(node => TopologyLayer.IsParticleProducer(node.Kind));
        var ribbon = RibbonNode(graph).GetProperty("ribbon");
        var topology = ribbon.GetProperty("topology");
        Require(ribbon.GetProperty("sourceKind").GetString() == "particles" && ribbon.GetProperty("sourceNodeId").GetGuid() == system.Id,
            "A particle Source draws the system's particles.");
        Require(topology.GetProperty("rule").GetString() == "trail" && topology.GetProperty("trailPoints").GetInt32() == 24 &&
                topology.GetProperty("maxAge").GetDouble() == 0.75 && topology.GetProperty("maxParticles").GetInt32() > 0,
            "The Trail settings reach the engine.");
        Require(topology.GetProperty("tailWidth").GetDouble() == 0 && topology.GetProperty("tailAlpha").GetDouble() == 0 &&
                topology.GetProperty("subdivisions").GetInt32() == 1, "A Trail is thin and faint at its tail by default.");
        var chain = Node(TopologyLayer.ChainKind, new NodeParameterSnapshot("maxSegment", "float", JsonSerializer.SerializeToElement(2.5)));
        topology = RibbonNode(Particles(chain)).GetProperty("ribbon").GetProperty("topology");
        Require(topology.GetProperty("rule").GetString() == "chain" && topology.GetProperty("maxSegment").GetDouble() == 2.5,
            "The Chain settings reach the engine.");
        // Lines of N points: without them the text of the render configuration is that of a Chain of before.
        GraphNodeSnapshot Lines(int points) => Node(TopologyLayer.ChainKind, new NodeParameterSnapshot("pointsPerLine", "int", JsonSerializer.SerializeToElement(points)));
        topology = RibbonNode(Particles(Lines(32))).GetProperty("ribbon").GetProperty("topology");
        Require(topology.GetProperty("rule").GetString() == "chain" && topology.GetProperty("trailPoints").GetInt32() == 32, "The points per line reach the engine.");
        Require(RibbonNode(Particles(Lines(0))).GetProperty("ribbon").GetProperty("topology").GetRawText() == RibbonNode(Particles(Node(TopologyLayer.ChainKind))).GetProperty("ribbon").GetProperty("topology").GetRawText(),
            "0 points per line is the Chain without them.");
        foreach (var bad in new[] { -1, 1, 65537 }) Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Particles(Lines(bad)))), "2 to 65536 points per line");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Particles(trail, withRule: false))), "put a Trail, Chain or Radial");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Particles(trail, sourceName: "Other"))), "has that Source name");
        // Point lists are already lines: a rule there is an error.
        var original = Legacy();
        var named = Named(from: original);
        var container = GraphLayers.Find(named, GraphLayer.Topology)!;
        var graphNodes = container.ChildGraph!;
        var output = graphNodes.Nodes.Single(node => node.Kind == TopologyLayer.OutputKind);
        var source = graphNodes.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var ruled = container with { ChildGraph = new GraphSnapshot([source, chain, output],
            [new(source.Id, chain.Id, TopologyLayer.DrawPort), new(chain.Id, output.Id, TopologyLayer.DrawPort)]) };
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(named with { Nodes = named.Nodes.Select(node => node.Id == container.Id ? ruled : node).ToArray() })),
            "already lines");
    }

    // topology-ops-restore T1: Spatial, Shortest Path, Neighbor Propagation, Sequential, Filter and Merge on CPU particles.
    private static void VerifyRestoredRules()
    {
        NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        var spatial = RibbonNode(Particles(Node(TopologyLayer.SpatialKind, Number("radius", 30), Number("maxNeighbors", 6))))
            .GetProperty("ribbon").GetProperty("topology");
        Require(spatial.GetProperty("rule").GetString() == "spatial" && spatial.GetProperty("radius").GetDouble() == 30 &&
                spatial.GetProperty("maxNeighbors").GetInt32() == 6 && spatial.GetProperty("passes").GetInt32() == 0 &&
                spatial.GetProperty("filterLength").GetDouble() == 0, "The Spatial settings reach the engine.");
        var path = RibbonNode(Particles(Node(TopologyLayer.ShortestPathKind, Number("maxDistance", 80), Number("metric", 1), Number("falloff", 2))))
            .GetProperty("ribbon").GetProperty("topology");
        Require(path.GetProperty("rule").GetString() == "shortestPath" && path.GetProperty("maxDistance").GetDouble() == 80 &&
                path.GetProperty("metric").GetInt32() == 1 && path.GetProperty("falloff").GetInt32() == 2 &&
                path.GetProperty("radius").GetDouble() == 100, "The Shortest Path settings reach the engine.");
        var spread = RibbonNode(Particles(Node(TopologyLayer.PropagationKind, Number("aggregate", 1), Number("passes", 3),
                Number("blendWeight", 0.25), new NodeParameterSnapshot("includeSelf", "bool", JsonSerializer.SerializeToElement(false)))))
            .GetProperty("ribbon").GetProperty("topology");
        Require(spread.GetProperty("rule").GetString() == "propagation" && spread.GetProperty("aggregate").GetInt32() == 1 &&
                spread.GetProperty("passes").GetInt32() == 3 && spread.GetProperty("blendWeight").GetDouble() == 0.25 &&
                spread.GetProperty("includeSelf").GetInt32() == 0, "The Neighbor Propagation settings reach the engine.");
        var sequential = RibbonNode(Particles(Node(TopologyLayer.SequentialKind))).GetProperty("ribbon").GetProperty("topology");
        Require(sequential.GetProperty("rule").GetString() == "sequential" && sequential.GetProperty("radius").GetDouble() == 0,
            "Sequential reaches the engine.");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Particles(Node(TopologyLayer.SpatialKind, Number("maxNeighbors", 65))))), "1 to 64 neighbours");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(Particles(Node(TopologyLayer.PropagationKind, Number("passes", 5))))), "1 to 4 passes");

        // Source -> Spatial -> Merge.a, Source -> Chain -> Merge.b, Merge -> Filter -> Output: two draws, both filtered.
        var merged = Merged(20, 12, out var With);
        var package = SpawnableGroupPackageBinary.Deserialize(EffectBinary.Compile(RibbonTestGraphs.Direct(merged)));
        using var scene = JsonDocument.Parse(package.RootRenderConfiguration);
        var ribbons = scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Where(node => node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon")
            .Select(node => node.GetProperty("ribbon").GetProperty("topology")).ToArray();
        Require(ribbons.Length == 2 && ribbons.Select(item => item.GetProperty("rule").GetString()).OrderBy(rule => rule).SequenceEqual(["chain", "spatial"]) &&
                ribbons.All(item => item.GetProperty("filterLength").GetDouble() == 12), "A Merge draws each branch; the Filter applies to both.");
        Require(EffectBinary.Compile(RibbonTestGraphs.Direct(merged)).AsSpan().SequenceEqual(EffectBinary.Compile(RibbonTestGraphs.Direct(merged))), "Merged draws get deterministic ids.");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(With(false))), "needs both A and B");
    }

    // #409: `rules` between the Source and the Output of `graph`'s Topology Graph, one below the other.
    private static GraphSnapshot Below(GraphSnapshot graph, params GraphNodeSnapshot[] rules)
    {
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.TopologyKind);
        var source = layer.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var output = layer.ChildGraph.Nodes.Single(node => node.Kind == TopologyLayer.OutputKind);
        GraphNodeSnapshot[] path = [source, .. rules, output];
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != layer.Id ? node : layer with
            {
                ChildGraph = new GraphSnapshot(path, path.Zip(path.Skip(1), (above, below) => new GraphConnectionSnapshot(above.Id, below.Id, TopologyLayer.DrawPort)).ToArray())
            }).ToArray()
        };
    }

    private static GraphNodeSnapshot Interpolate(int pieces, int curve = 0) => Node(TopologyLayer.InterpolateKind,
        new NodeParameterSnapshot("pieces", "int", JsonSerializer.SerializeToElement(pieces)),
        new NodeParameterSnapshot("curve", GraphNodeDefinition.Find(TopologyLayer.InterpolateKind)!.Parameters.Single(item => item.Id == "curve").Type,
            JsonSerializer.SerializeToElement(curve)));

    // #409 Interpolate: pieces and curve reach the runtime, and the wrong places say what to do.
    private static void VerifyInterpolate()
    {
        var trail = Node(TopologyLayer.TrailKind);
        var filter = Node(TopologyLayer.FilterKind, new NodeParameterSnapshot("maxLength", "float", JsonSerializer.SerializeToElement(5d)));
        var graph = Particles(trail);
        JsonElement Topology(params GraphNodeSnapshot[] rules) => RibbonNode(Below(graph, rules)).GetProperty("ribbon").GetProperty("topology");
        Require(Topology(trail).GetProperty("subdivisions").GetInt32() == 1 && !Topology(trail).TryGetProperty("curve", out _), "Without Interpolate nothing is added.");
        var defaults = Topology(trail, Node(TopologyLayer.InterpolateKind));
        Require(defaults.GetProperty("subdivisions").GetInt32() == 4 && !defaults.TryGetProperty("curve", out _), "Interpolate: 4 pieces along a Catmull-Rom curve by default.");
        var soft = Topology(trail, filter, Interpolate(64, 1));
        Require(soft.GetProperty("subdivisions").GetInt32() == 64 && soft.GetProperty("curve").GetInt32() == 1 && soft.GetProperty("filterLength").GetDouble() == 5,
            "A Filter above Interpolate cuts before the B-spline.");
        Reject(() => Topology(trail, Interpolate(4), filter), "put the Filter above Interpolate");
        Reject(() => Topology(trail, Interpolate(4), Interpolate(2)), "two Interpolate nodes");
        Reject(() => Topology(trail, Interpolate(1)), "2 to 64 pieces");
        Reject(() => Topology(trail, Interpolate(65)), "2 to 64 pieces");
        // Interpolate is the one way to make a line round: no rule has a Smoothing of its own.
        foreach (var kind in new[] { TopologyLayer.TrailKind, TopologyLayer.ChainKind, TopologyLayer.RadialKind, TopologyLayer.SequentialKind, TopologyLayer.PointOrderKind,
                     TopologyLayer.SpatialKind, TopologyLayer.ShortestPathKind, TopologyLayer.PropagationKind })
            Require(GraphNodeDefinition.Find(kind)!.Parameters.All(item => item.Id != "smoothing"), $"{kind} has no Smoothing.");
        // Below a Merge it applies to both branches; above it, to one.
        var merged = Merged(radius: 3, maxLength: 5, out _);
        var layer = merged.Nodes.Single(node => node.Kind == GraphLayers.TopologyKind);
        GraphSnapshot Insert(string target, string port)
        {
            var added = Interpolate(8);
            var child = layer.ChildGraph!;
            var below = child.Nodes.Single(node => node.Kind.Value == target);
            var edge = child.Connections.Single(item => item.TargetNodeId == below.Id && item.TargetPortId == port);
            return merged with
            {
                Nodes = merged.Nodes.Select(node => node.Id != layer.Id ? node : layer with
                {
                    ChildGraph = child with
                    {
                        Nodes = [.. child.Nodes, added],
                        Connections = [.. child.Connections.Where(item => item != edge), edge with { TargetNodeId = added.Id, TargetPortId = TopologyLayer.DrawPort },
                            new GraphConnectionSnapshot(added.Id, below.Id, port)]
                    }
                }).ToArray()
            };
        }
        Require(TopologyLayer.Resolve(Insert("TopologyOutput", TopologyLayer.DrawPort)).Values.Single().Select(route => route.Pieces).SequenceEqual([8, 8]),
            "Interpolate below a Merge applies to both branches.");
        Reject(() => TopologyLayer.Resolve(Insert("TopologyMerge", "a")), "put the Filter above Interpolate"); // the Merge's Filter is below
        // The most points: the rule's times the pieces, and on the GPU their memory.
        foreach (var gpu in new[] { false, true })
        {
            var rule = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(64)));
            var system = (gpu ? GpuParticles(rule, 1024) : graph).Nodes.First(node => gpu ? TopologyLayer.IsGpuParticleProducer(node.Kind) : TopologyLayer.IsParticleProducer(node.Kind));
            if (!gpu) system = system with { Parameters = [.. system.Parameters!.Where(item => item.Id != "capacity"), new NodeParameterSnapshot("capacity", "int", JsonSerializer.SerializeToElement(1024))] };
            var added = Interpolate(4);
            var made = TopologyLayer.Interpolations(system, new GraphSnapshot([rule, added], [new(rule.Id, added.Id, TopologyLayer.DrawPort)])).Single();
            Require(made.NodeId == added.Id && made.Points == 1024 * 65 * 4 && made.GpuBytes == (gpu ? 1024L * 65 * 4 * 52 : 0), "The card's number of points.");
        }
        // The GPU: every curve and up to 64 pieces, as long as the points of the worst case fit.
        var chain = Node(TopologyLayer.ChainKind);
        var drawn = GpuTopologyDraws(Below(GpuParticles(chain, 1024), chain, Interpolate(64, 1)), out _)[0];
        Require(drawn.GetProperty("subdivisions").GetInt32() == 64 && drawn.GetProperty("curve").GetInt32() == 1, "A GPU B-spline of 64 pieces.");
        Require(!GpuTopologyDraws(Below(GpuParticles(chain, 1024), chain, Interpolate(4)), out _)[0].TryGetProperty("curve", out _), "Catmull-Rom is not written.");
        var longTrail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(63)));
        GpuTopologyDraws(Below(GpuParticles(longTrail, 1024), longTrail, Interpolate(16)), out _); // 1024 x 64 x 16: just as many as may be
        Reject(() => GpuTopologyDraws(Below(GpuParticles(longTrail, 1024), longTrail, Interpolate(17)), out _), "at most 1,048,576");
        // #452: the Render Graph's registers count for every one of these points, and the message names the node that brings them.
        GraphSnapshot Turned(int pieces, int copies = 1)
        {
            var lines = Below(GpuParticles(longTrail, 1024), longTrail, Interpolate(pieces) with { Name = "Rounder" });
            GraphSnapshot? Facing() => RenderGraphOrientationTests.RibbonFacing(RenderGraphOrientationLowering.RibbonCamera, kind: RibbonRendererSchema.GpuKindName).ChildGraph;
            return lines with { Nodes = [.. lines.Nodes.Select(node => node.ChildGraph is { } child && child.Nodes.FirstOrDefault(card => card.Kind == RibbonRendererSchema.GpuKind) is { } ribbon
                ? node with { ChildGraph = Copies(child, ribbon with { ChildGraph = Facing() }) } : node)] };
            GraphSnapshot Copies(GraphSnapshot child, GraphNodeSnapshot ribbon)
            {
                var more = Enumerable.Range(1, copies - 1).Select(_ => ribbon with { Id = Guid.NewGuid(), ChildGraph = Facing() }).ToArray();
                return child with
                {
                    Nodes = [.. child.Nodes.Select(card => card.Id == ribbon.Id ? ribbon : card), .. more],
                    Connections = [.. child.Connections, .. more.SelectMany(copy => child.Connections.Where(edge => edge.TargetNodeId == ribbon.Id).Select(edge => edge with { TargetNodeId = copy.Id }))]
                };
            }
        }
        Require(GpuTopologyDraws(Turned(2), out _)[0].TryGetProperty("renderGraph", out _), "A Render Graph over 131,072 points fits.");
        GpuTopologyDraws(Turned(16), out _); // one of 1,048,576 points too, but not four
        Reject(() => LiberaFx.Services.Assets.EnginePackageExport.Compile(RibbonTestGraphs.Direct(Turned(16, 4)) with { TargetEngines = ["Godot"] }, "Big"), "The Interpolate node 'Rounder' gives Ribbon renderer");
        Reject(() => LiberaFx.Services.Assets.EnginePackageExport.Compile(RibbonTestGraphs.Direct(Turned(16, 4)) with { TargetEngines = ["Godot"] }, "Big"), "up to 1,048,576 points");
    }

    // CPU particles drawn as Spatial (A) merged with a Chain (B), then filtered; `broken(false)` leaves B unconnected.
    private static GraphSnapshot Merged(double radius, double maxLength, out Func<bool, GraphSnapshot> broken)
    {
        NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        var graph = Particles(Node(TopologyLayer.ChainKind));
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.TopologyKind);
        var child = layer.ChildGraph!;
        var source = child.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var chain = child.Nodes.Single(node => node.Kind == TopologyLayer.ChainKind);
        var output = child.Nodes.Single(node => node.Kind == TopologyLayer.OutputKind);
        var near = Node(TopologyLayer.SpatialKind, Number("radius", radius));
        var merge = Node(TopologyLayer.MergeKind);
        var filter = Node(TopologyLayer.FilterKind, Number("maxLength", maxLength));
        GraphSnapshot With(bool complete) => graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? layer with
            {
                ChildGraph = complete
                    ? new GraphSnapshot([source, chain, near, merge, filter, output],
                    [
                        new(source.Id, near.Id, TopologyLayer.DrawPort), new(source.Id, chain.Id, TopologyLayer.DrawPort),
                        new(near.Id, merge.Id, "a"), new(chain.Id, merge.Id, "b"),
                        new(merge.Id, filter.Id, TopologyLayer.DrawPort), new(filter.Id, output.Id, TopologyLayer.DrawPort)
                    ])
                    : new GraphSnapshot([source, chain, merge, output],
                        [new(source.Id, chain.Id, TopologyLayer.DrawPort), new(chain.Id, merge.Id, "a"), new(merge.Id, output.Id, TopologyLayer.DrawPort)])
            } : node).ToArray()
        };
        broken = With;
        return With(true);
    }

    // GPU particles drawn as `rule` -> Filter(maxLength) -> Output.
    // #186: every Ribbon renderer card of the graph (at the root or in a particle) with Loop on.
    internal static GraphSnapshot Looped(GraphSnapshot graph)
    {
        GraphNodeSnapshot Loop(GraphNodeSnapshot node) => RibbonRendererSchema.Is(node.Kind)
            ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != "loop"),
                new NodeParameterSnapshot("loop", "bool", JsonSerializer.SerializeToElement(true))] }
            : node.ChildGraph is { } child ? node with { ChildGraph = child with { Nodes = child.Nodes.Select(Loop).ToArray() } } : node;
        return graph with { Nodes = graph.Nodes.Select(Loop).ToArray() };
    }

    /// <summary>#479: <paramref name="graph"/> with one burst of <paramref name="count"/> GPU particles and the Point Set Ball, evenly spread points.</summary>
    // The GPU particles of a graph are `count` born at once, with a ball next to them; box: a box whose corners are merged (#479).
    internal static GraphSnapshot OnBall(GraphSnapshot graph, uint count, bool box = false)
    {
        var system = CardEmission.With(graph.Nodes.First(node => TopologyLayer.IsGpuParticleProducer(node.Kind)), 0, count);
        var ball = new GraphBuilder();
        var model = ball.AddProcedural("ProceduralModel", "Even ball", new ProceduralRecipe
        {
            Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "EvenSphere"), Size = [2, 2, 2], SegmentsU = 2, SegmentsV = 1
        });
        if (box) model = ball.AddProcedural("ProceduralModel", "Box", new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Box"), Size = [2, 2, 2], SegmentsU = 1, SegmentsV = 1 });
        ball.Wire(model, ball.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", "Ball"), ("mergeDistance", "float", box ? .01d : 0d)), "model", "value");
        graph = GraphLayers.Ensure(graph, GraphLayer.Attribute, out var layer); // the sample may have shapes there already
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([.. node.ChildGraph?.Nodes ?? [], .. ball.Graph.Nodes], [.. node.ChildGraph?.Connections ?? [], .. ball.Graph.Connections]) } :
                node.Id == system.Id ? system : node)]
        };
    }

    private static GraphSnapshot GpuFiltered(GraphNodeSnapshot rule, double maxLength)
    {
        var graph = GpuParticles(rule);
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.TopologyKind);
        var child = layer.ChildGraph!;
        var output = child.Nodes.Single(node => node.Kind == TopologyLayer.OutputKind);
        var filter = Node(TopologyLayer.FilterKind, new NodeParameterSnapshot("maxLength", "float", JsonSerializer.SerializeToElement(maxLength)));
        var toOutput = child.Connections.Single(edge => edge.TargetNodeId == output.Id);
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? layer with
            {
                ChildGraph = child with
                {
                    Nodes = [.. child.Nodes, filter],
                    Connections = [.. child.Connections.Where(edge => edge != toOutput),
                        toOutput with { TargetNodeId = filter.Id, TargetPortId = TopologyLayer.DrawPort },
                        new(filter.Id, output.Id, TopologyLayer.DrawPort)]
                }
            } : node).ToArray()
        };
    }

    // W6-2: a GPU particle system as the Source; its program builds and draws the strips.
    internal static GraphSnapshot GpuParticles(GraphNodeSnapshot rule, uint capacity = 2048, GraphSnapshot? of = null)
    {
        var sample = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(of ?? BundledSamples.Open("GpuCurlTurbulence"));
        var system = sample.Nodes.First(node => TopologyLayer.IsGpuParticleProducer(node.Kind));
        var state = LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(system);
        state = state with { Program = state.Program with { Capacity = capacity } };
        var nodes = sample.Nodes.Select(node => node.Id == system.Id
            ? CardEmission.WithState(node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != TopologyLayer.ProducerParameter), Text(TopologyLayer.ProducerParameter, "Sparks")] }, state)
            : node).ToList();
        // #155: the GPU particle's own GPU Ribbon Renderer card draws the topology.
        var draw = Node(RibbonRendererCompiler.GpuTypeId, Text(TopologyLayer.DrawParameter, "Wake"),
            new NodeParameterSnapshot("width", "float", JsonSerializer.SerializeToElement(4.0)),
            // #133: a Ribbon renderer of GPU particles is a Fixed box (Auto is a compile error).
            Text(RendererBounds.ModeParameterId, RendererBounds.Fixed));
        draw = draw with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(draw) };
        var index = nodes.FindIndex(node => node.Id == system.Id);
        var child = nodes[index].ChildGraph ?? new GraphSnapshot([], []);
        nodes[index] = nodes[index] with { ChildGraph = child with { Nodes = [.. child.Nodes, draw] } };
        var source = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, "Sparks"));
        var output = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, "Wake"));
        var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
        nodes.Add(new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
            ChildGraph: new GraphSnapshot([source, rule, output],
                [new(source.Id, rule.Id, TopologyLayer.DrawPort), new(rule.Id, output.Id, TopologyLayer.DrawPort)])));
        // Root GPU systems never auto-idle in Unreal (Finish or Stop ends them).
        return sample with { Nodes = nodes, AutoDestroyWhenIdle = false };
    }

    internal static JsonElement GpuTopologyDraws(GraphSnapshot graph, out JsonElement renderNodes)
    {
        var package = SpawnableGroupPackageBinary.Deserialize(EffectBinary.Compile(RibbonTestGraphs.Direct(graph)));
        using var scene = JsonDocument.Parse(package.RootRenderConfiguration.Length == 0 ? "{}"u8.ToArray() : package.RootRenderConfiguration);
        renderNodes = scene.RootElement.TryGetProperty("cpuParticles", out var drawn) ? drawn.Clone() : JsonDocument.Parse("[]").RootElement.Clone();
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        return programs.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("topologyDraws").Clone();
    }

    private static void VerifyGpuParticles()
    {
        var trail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(16)),
            new NodeParameterSnapshot("maxAge", "float", JsonSerializer.SerializeToElement(0.5)));
        var draws = GpuTopologyDraws(GpuParticles(trail), out var renderNodes);
        Require(renderNodes.EnumerateArray().All(node => !(node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon")),
            "A Ribbon renderer of GPU particles leaves the render configuration.");
        var draw = draws.EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "trail" && draw.GetProperty("trailPoints").GetInt32() == 16 &&
                draw.GetProperty("maxAge").GetDouble() == 0.5 && !draw.TryGetProperty("additive", out _) &&
                draw.GetProperty("width").GetDouble() == 4 && draw.GetProperty("material").GetString() == RibbonRendererCompiler.DefaultMaterial &&
                draw.GetProperty("tailWidth").GetDouble() == 0 && draw.GetProperty("cameraFacing").GetBoolean(),
            "The GPU program carries the Trail and the draw's settings.");
        var chain = Node(TopologyLayer.ChainKind, new NodeParameterSnapshot("maxSegment", "float", JsonSerializer.SerializeToElement(1.5)));
        draw = GpuTopologyDraws(GpuParticles(chain), out _).EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "chain" && draw.GetProperty("maxSegment").GetDouble() == 1.5, "A GPU Chain reaches the program.");
        GraphNodeSnapshot Lines(int points) => Node(TopologyLayer.ChainKind, new NodeParameterSnapshot("pointsPerLine", "int", JsonSerializer.SerializeToElement(points)));
        draw = GpuTopologyDraws(GpuParticles(Lines(8), capacity: 256), out _).EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "chain" && draw.GetProperty("trailPoints").GetInt32() == 8, "The points per line of a GPU Chain reach the program.");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(GpuParticles(Lines(48), capacity: 256))), "such as 288 instead of 256");
        var radial = Node(TopologyLayer.RadialKind, new NodeParameterSnapshot("center", "vector3", JsonSerializer.SerializeToElement(new[] { 0.0, 2.0, 0.0 })));
        draw = GpuTopologyDraws(GpuParticles(radial), out _).EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "radial" && draw.GetProperty("center")[1].GetDouble() == 2, "A GPU Radial reaches the program.");
        // topology-ops-restore T2: the restored rules run on the GPU too.
        NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        draw = GpuTopologyDraws(GpuParticles(Node(TopologyLayer.SpatialKind, Number("radius", 3), Number("maxNeighbors", 6))), out _)
            .EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "spatial" && draw.GetProperty("radius").GetDouble() == 3 &&
                draw.GetProperty("maxNeighbors").GetInt32() == 6 && draw.GetProperty("trailPoints").GetInt32() == 0,
            "A GPU Spatial reaches the program.");
        draw = GpuTopologyDraws(GpuParticles(Node(TopologyLayer.ShortestPathKind, Number("maxDistance", 9), Number("falloff", 1))), out _)
            .EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "shortestPath" && draw.GetProperty("maxDistance").GetDouble() == 9 &&
                draw.GetProperty("falloff").GetInt32() == 1 && draw.GetProperty("passes").GetInt32() == 0,
            "A GPU Shortest Path reaches the program; the number of its passes is Core's (#650).");
        draw = GpuTopologyDraws(GpuParticles(Node(TopologyLayer.PropagationKind, Number("passes", 3), Number("aggregate", 2))), out _)
            .EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "propagation" && draw.GetProperty("passes").GetInt32() == 3 &&
                draw.GetProperty("aggregate").GetInt32() == 2 && draw.GetProperty("includeSelf").GetBoolean(),
            "A GPU Neighbor Propagation reaches the program.");
        draw = GpuTopologyDraws(GpuParticles(Node(TopologyLayer.SequentialKind)), out _).EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "sequential", "A GPU Sequential reaches the program.");
        draw = GpuTopologyDraws(GpuFiltered(Node(TopologyLayer.ChainKind), 0.75), out _).EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "chain" && draw.GetProperty("filterLength").GetDouble() == 0.75,
            "A Filter applies to a GPU draw.");
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(GpuParticles(Node(TopologyLayer.SpatialKind), capacity: TopologyLayer.GpuNeighbourMaxCapacity + 1))),
            $"capacity of up to {TopologyLayer.GpuNeighbourMaxCapacity}");
        var longTrail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(64)));
        Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(GpuParticles(longTrail, capacity: 65536))), "capacity × Trail points");
        // A Direct Ribbon Renderer (CPU card) may draw a GPU particles' topology too: the GPU program builds it.
        var gpu = GpuParticles(trail);
        var system = gpu.Nodes.First(node => TopologyLayer.IsGpuParticleProducer(node.Kind));
        var gpuCard = system.ChildGraph!.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
        var ribbonDraw = Node(RibbonRendererCompiler.CpuTypeId, Text(TopologyLayer.DrawParameter, "Wake"),
            Text(RendererBounds.ModeParameterId, RendererBounds.Fixed));
        var direct = gpu with { Nodes = [.. gpu.Nodes.Select(node => node.Id != system.Id ? node : node with
            { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Where(item => item.Id != gpuCard.Id).ToArray() } }), ribbonDraw] };
        draw = GpuTopologyDraws(direct, out _).EnumerateArray().Single();
        Require(draw.GetProperty("rule").GetString() == "trail",
            "A Direct Ribbon Renderer of GPU particles is built by the GPU program.");
        var value = Node(GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.Float).TypeId.ToString());
        Require(!draw.TryGetProperty("lookNodeIds", out _), "A GPU ribbon without a wire has its Width and Tint in the program.");
        draw = GpuTopologyDraws(direct with { Nodes = [.. direct.Nodes, value], Connections = [.. direct.Connections, new(value.Id, ribbonDraw.Id, "width")] }, out _).EnumerateArray().Single();
        Require(draw.GetProperty("lookNodeIds").GetArrayLength() == 2, "A wire to the Width of a GPU ribbon names the nodes that the engines read (#562).");
    }

    // A World Topology route moved into the particle's own Topology Graph (Sources = this particle).
    private static GraphSnapshot IntoParticle(GraphSnapshot graph, Func<GraphNodeKind, bool> isSystem)
    {
        var layer = GraphLayers.Find(graph, GraphLayer.Topology)!;
        var system = graph.Nodes.First(node => isSystem(node.Kind));
        var withContainer = GraphLayers.EnsureParticleTopology(system with
        {
            Parameters = (system.Parameters ?? []).Where(p => p.Id != TopologyLayer.ProducerParameter).ToArray()
        }, out var container);
        var local = layer.ChildGraph! with
        {
            Nodes = layer.ChildGraph!.Nodes.Select(node => node.Kind == TopologyLayer.SourceKind ? node with { Parameters = null } : node).ToArray()
        };
        var particle = ParticleConnect.WithGraph(withContainer, container.Id, local);
        return graph with { Nodes = graph.Nodes.Where(node => node.Id != layer.Id).Select(node => node.Id == system.Id ? particle : node).ToArray() };
    }

    private static void VerifyParticleTopologyGraph()
    {
        var trail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(24)));
        var local = IntoParticle(Particles(trail), TopologyLayer.IsParticleProducer);
        GraphValidator.ValidateDocument(local);
        Require(TopologyLayer.Names(local).SequenceEqual(["Wake"]), "A particle's Topology Outputs are document topology names.");
        var system = local.Nodes.First(node => TopologyLayer.IsParticleProducer(node.Kind));
        var ribbon = RibbonNode(local).GetProperty("ribbon");
        Require(ribbon.GetProperty("sourceNodeId").GetGuid() == system.Id && ribbon.GetProperty("topology").GetProperty("rule").GetString() == "trail" &&
                ribbon.GetProperty("topology").GetProperty("trailPoints").GetInt32() == 24,
            "A CPU particle's own Trail compiles like a World Topology route, without a Source name.");
        var gpu = IntoParticle(GpuParticles(trail), TopologyLayer.IsGpuParticleProducer);
        Require(GpuTopologyDraws(gpu, out _).EnumerateArray().Single().GetProperty("rule").GetString() == "trail",
            "A GPU particle's own Trail reaches its program.");
        // #186: Loop is off unless set, and reaches the GPU topology draw when on.
        Require(!GpuTopologyDraws(gpu, out _).EnumerateArray().Single().TryGetProperty("loop", out _) &&
            GpuTopologyDraws(Looped(gpu), out _).EnumerateArray().Single().GetProperty("loop").GetBoolean(),
            "The GPU Ribbon Renderer's Loop reaches its topology draw.");

        // Workspace: the Flow card opens it; the canvas never shows the container.
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var cpu = graph.CreateNode(new("CpuParticle"));
        Require(graph.EnterGraph(cpu) && graph.IsCpuParticleOverview, "The CPU particle opens its Flow.");
        var stages = graph.Nodes.Count;
        Require(graph.EnterParticleTopology([], cpu.Id) && graph.IsTopologyLayer && graph.IsParticleTopologyGraph && graph.IsLayerFlow,
            "Edit Graph enters the particle's Topology Graph.");
        Require(graph.Nodes.Count == 1 && graph.Nodes[0].Definition.Kind == TopologyLayer.SourceKind, "It starts with its Source (this particle).");
        Require(graph.Breadcrumbs.Count == 4 && graph.Breadcrumbs.Last().Name == "Topology Graph", "The breadcrumb is document › Effect Graph › CPU Particle › Topology Graph.");
        var chain = graph.CreateNode(TopologyLayer.ChainKind);
        var output = graph.CreateNode(TopologyLayer.OutputKind);
        Require(graph.TryConnectNodes(graph.Nodes[0], chain, out _) && graph.TryConnectNodes(chain, output, out _), "Source → Chain → Output connect.");
        graph.SetParameter(output, TopologyLayer.OutputParameter, JsonSerializer.SerializeToElement("Beads"));
        Require(graph.TopologyNames().Contains("Beads"), "Ribbon renderer ◆ lists the particle's topology.");
        graph.NavigateToGraph(1);
        Require(graph.IsCpuParticleOverview && graph.Nodes.Count == stages && graph.ParticleTopologyNames(cpu.Id).SequenceEqual(["Beads"]),
            "The CPU particle canvas hides the container and its Flow card lists ◆ Beads.");
        var snapshot = graph.CreateSnapshot();
        GraphValidator.ValidateDocument(snapshot);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        Require(SavedGraph.Same(ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph, snapshot),
            "Save and load keep a particle's Topology Graph.");
        while (history.CanUndo) history.Undo();
        Require(graph.CreateSnapshot().Nodes.Count == 0, "Undo walks back to an empty document.");
    }

    /// <summary>Unreal fixtures (Tests/Engines/topology_ribbon.py / FieldTethers / GpuTopology).</summary>
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated fixture directory.");
        Directory.CreateDirectory(directory);
        var trail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(16)),
            new NodeParameterSnapshot("maxAge", "float", JsonSerializer.SerializeToElement(0.5)));
        var chain = Node(TopologyLayer.ChainKind);
        // topology-ops-restore T1: the restored rules on the same fountain; radius 1000 links every close particle.
        NodeParameterSnapshot Wide() => new("radius", "float", JsonSerializer.SerializeToElement(1000.0));
        foreach (var (name, graph) in new[] { ("plain", BundledSamples.Open("CpuFountain")),
                     ("trail", Particles(trail)), ("chain", Particles(chain)),
                     ("spatial", Particles(Node(TopologyLayer.SpatialKind, Wide()))),
                     ("shortest-path", Particles(Node(TopologyLayer.ShortestPathKind, Wide()))),
                     ("propagation", Particles(Node(TopologyLayer.PropagationKind, Wide()))),
                     ("sequential", Particles(Node(TopologyLayer.SequentialKind))),
                     ("merged", Merged(1000, 1e6, out _)), ("chain-placed", PlacedTopology(Particles(chain))) })
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
        // W6-2 (Tests/Engines/gpu_topology.py): GPU curl particles with a Trail, a Chain and a Radial built on the GPU.
        var radial = Node(TopologyLayer.RadialKind);
        // T2: the restored rules on the GPU (radius 1000 links every close particle; the Filter cuts long chain links).
        foreach (var (name, graph) in new[] { ("gpu-trail", GpuParticles(trail)), ("gpu-chain", GpuParticles(chain)), ("gpu-radial", GpuParticles(radial)),
                     ("gpu-spatial", GpuParticles(Node(TopologyLayer.SpatialKind, Wide()))),
                     ("gpu-shortest-path", GpuParticles(Node(TopologyLayer.ShortestPathKind, Wide()))),
                     ("gpu-propagation", GpuParticles(Node(TopologyLayer.PropagationKind, Wide()))),
                     ("gpu-sequential", GpuParticles(Node(TopologyLayer.SequentialKind))),
                     ("gpu-filtered", GpuFiltered(Node(TopologyLayer.ChainKind), 0.5)),
                     ("gpu-custom", GpuParticles(Custom())),
                     ("gpu-custom-nearest", GpuParticles(Custom(NearestRule(1000, "older")))),
                     // #186: a small Chain whose GPU Ribbon Renderer has Loop on (every strip of 3+ points closes).
                     ("gpu-chain-loop", Looped(GpuParticles(chain, 32))),
                     ("gpu-chain-placed", PlacedTopology(GpuParticles(chain))),
                     // #409: seven points between two particles of a Chain, on the straight line between them.
                     ("gpu-interpolated", Below(GpuParticles(chain, 32), chain, Interpolate(8, 2))),
                     // #479: 42 particles born at once are the corners of a ball, joined along its 120 edges.
                     ("gpu-surface", OnBall(GpuParticles(Node(TopologyLayer.SurfaceEdgesKind, Text(TopologyLayer.SurfaceParameter, "Ball")), 64), 42)),
                     // #479: 8 particles on the merged corners of a box: its 12 edges and a diagonal of each side.
                     ("gpu-seams", OnBall(GpuParticles(Node(TopologyLayer.SurfaceEdgesKind, Text(TopologyLayer.SurfaceParameter, "Ball")), 32), 8, box: true)) })
        {
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
            // Unity binds GPU programs by node id (W8-4).
            var system = graph.Nodes.First(node => TopologyLayer.IsGpuParticleProducer(node.Kind));
            File.AppendAllText(Path.Combine(directory, "gpu-topology.txt"), $"{name} {system.Id:D}" + Environment.NewLine);
        }
        // Libera.Runtime.SceneColour: the gpu-trail that looks the same at every exposure (not in gpu-topology.txt: same strips).
        // Its particles are small and dim, those of a past asset: they follow the exposure, and the checks measure the ribbon.
        var dim = LiberaFx.Services.Assets.EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "PastAssets", "GpuCurlTurbulenceDim", "GpuCurlTurbulenceDim.lfxproj")).Root;
        File.WriteAllBytes(Path.Combine(directory, "gpu-trail-compensated.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(WithExposureCompensation(GpuParticles(trail, of: dim), 1)))));
        // #181: GPU Trails with a Material on the Ribbon card's pin (gpu-ribbon-material.txt: name and GPU node id).
        foreach (var (name, graph) in GpuRibbonMaterialFixtures(trail))
        {
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
            var system = graph.Nodes.First(node => TopologyLayer.IsGpuParticleProducer(node.Kind));
            if (!name.EndsWith("-long", StringComparison.Ordinal)) File.AppendAllText(Path.Combine(directory, "gpu-ribbon-material.txt"), $"{name} {system.Id:D}" + Environment.NewLine);
        }
        // #378: how wide a ribbon is (gpu-ribbon-width.txt: name and particle node id).
        foreach (var (name, graph) in MaterialParameterFixtures.RibbonWidths())
        {
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            File.AppendAllText(Path.Combine(directory, "gpu-ribbon-width.txt"),
                $"{name} {graph.Nodes.Single(node => GraphLayers.IsParticle(node.Kind)).Id:D}" + Environment.NewLine);
        }
        // #524 (Tests/Engines/ribbon_groups.py): which neighbours a Spatial joins.
        foreach (var (name, graph) in MaterialParameterFixtures.RibbonGroups())
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        // Each particle rule of its own system in one effect (the native test of the topology backends).
        File.WriteAllBytes(Path.Combine(directory, "rules.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(LiberaFx.Tests.RouteFixtures.TopologyRibbons())));
        // W4 (Tests/Engines/field_tethers.py): the FieldTethers sample, and the same effect without its Ribbon renderer.
        var sample = BundledSamples.Open("FieldTethers");
        var tethers = sample.Nodes.Single(RibbonDrawer);
        // The plain copy is drawn at its owner (far away in the test); the FieldTethers effect stays at the origin,
        // where its Field (effect world, #92) sits.
        var plain = WorldFieldTests.OwnerPlaced(Without(sample, tethers.Id));
        File.WriteAllBytes(Path.Combine(directory, "field-tethers.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(sample))));
        File.WriteAllBytes(Path.Combine(directory, "field-tethers-plain.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(plain))));
        File.WriteAllText(Path.Combine(directory, "field-tethers.txt"),
            WorldFieldTable.Extract(sample).Find("Swallowed").ToString());
        // #103: a Point Set topology (sourceKind "pointSet") — the CpuPointSetTopology sample, and the same without its Ribbon renderer.
        var web = RouteFixtures.PointSetTopology();
        var webDraw = web.Nodes.Single(RibbonDrawer);
        File.WriteAllBytes(Path.Combine(directory, "point-set-topology.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(web))));
        File.WriteAllBytes(Path.Combine(directory, "point-set-topology-plain.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Without(web, webDraw.Id)))));
        // #183: Point Set → Point Order (closed) → four Direct Ribbons, no particle system (DirectPointSetRings).
        File.WriteAllBytes(Path.Combine(directory, "point-set-rings.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(BundledSamples.Open("DirectPointSetRings"))));
        // #479: a Point Set and CPU particles, both joined along the edges of a ball, and the particles' lines once more as points.
        File.WriteAllBytes(Path.Combine(directory, "surface.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(SurfaceEdgesTests.Graph())));
    }

    // The graph without one node and its wires.
    private static GraphSnapshot Without(GraphSnapshot graph, Guid id) => graph with
    {
        Nodes = graph.Nodes.Where(node => node.Id != id).ToArray(),
        Connections = graph.Connections.Where(edge => edge.SourceNodeId != id && edge.TargetNodeId != id).ToArray()
    };

    // #155: a root ribbon card, or the Direct Draw holding a Direct Ribbon Renderer.
    private static bool RibbonDrawer(GraphNodeSnapshot node) => node.Kind == RibbonRendererSchema.CpuKind ||
        node.Kind == DirectDrawSchema.Kind && node.ChildGraph?.Nodes.Any(card => RibbonRendererSchema.Is(card.Kind)) == true;

    // #92 fixtures: the producer drawn at (1000, 0, 0) by its Draw Matrix, and its topology drawn by a Direct Draw at
    // (1000, 0, 500): the topology is built (and its points read back) in effect world, offset by the Direct Draw's
    // matrix alone (#286: one Draw Matrix per point, the drawer's).
    private static GraphSnapshot PlacedTopology(GraphSnapshot graph)
    {
        var transform = GraphNodeDefinition.All.Single(item => item.TypeName == "Transform").Kind;
        NodeParameterSnapshot At(double x, double z) => new("position", "vector3", JsonSerializer.SerializeToElement(new[] { x, 0, z }));
        var system = graph.Nodes.First(node => TopologyLayer.IsParticleProducer(node.Kind) || TopologyLayer.IsGpuParticleProducer(node.Kind));
        var nodes = graph.Nodes.ToList();
        // #155: a GPU card has no Draw Matrix of its own; the GPU topology is drawn by a root card (wrapped into a
        // Direct Draw by RibbonTestGraphs.Direct) that lifts it, as the old root Ribbon Draw did.
        var gpuCard = system.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind == RibbonRendererSchema.GpuKind);
        if (gpuCard is not null)
        {
            var index = nodes.FindIndex(node => node.Id == system.Id);
            nodes[index] = system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Where(node => node.Id != gpuCard.Id)] } };
            nodes.Add(Node(RibbonRendererCompiler.CpuTypeId, [.. gpuCard.Parameters ?? []]));
        }
        var draw = nodes.Single(node => node.Kind == RibbonRendererSchema.CpuKind);
        var place = Node(transform, At(1000, 0));
        // #286: one Draw Matrix per point, the drawer's: the Direct Draw places the producer's simulation positions alone,
        // so it carries the producer's (1000, 0, 0) as well.
        var lift = Node(transform, At(1000, 500));
        return graph with
        {
            Nodes = [.. nodes, place, lift],
            Connections = [.. graph.Connections.Where(edge => !(edge.TargetPortId == "drawMatrix" && edge.TargetNodeId == system.Id)),
                new(place.Id, system.Id, "drawMatrix", "value"), new(lift.Id, draw.Id, "drawMatrix", "value")]
        };
    }

    private static int Format(MemoryStream stream)
    {
        using var document = JsonDocument.Parse(stream.ToArray());
        return document.RootElement.EnumerateObject().First(property => property.Name is "format" or "formatVersion").Value.GetInt32();
    }

    private static GraphNodeSnapshot Node(string typeId, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeId == Guid.Parse(typeId));
        var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
        // A Ribbon renderer always holds its Render Graph (#155).
        return RibbonRendererSchema.Is(definition.Kind) ? node with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(node) } : node;
    }

    private static GraphNodeSnapshot Node(GraphNodeKind kind, params NodeParameterSnapshot[] parameters) =>
        Node(GraphNodeDefinition.Find(kind)!.TypeId.ToString(), parameters);

    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));

    private static void Reject(Action action, string expected)
    {
        try { action(); }
        catch (Exception error) when ((error is InvalidDataException or LiberaFx.Services.Native.GpuMemoryException) && error.Message.Contains(expected, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected a rejection containing '{expected}'.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
