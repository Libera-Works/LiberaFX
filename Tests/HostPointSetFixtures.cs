using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

// #534: Point Set nodes in the Effect Graph, a Spawnable Group and an Emission. Each probe is one particle whose Update stage reads a
// place of a Point Set into its position, and which gets as its colour what the same nodes read in the graph of its owner, at the same step.
// Names: "<name> <node id>" for the probes of the root ("root.<probe>"), the Spawnable Group "child" and its probes ("child.<probe>"),
// and "births", a system with as many particles as the probes "wave" and "letter" say at the same step (Requested).
internal static class HostPointSetFixtures
{
    internal const string Word = "Word", Wave = "Wave", Handed = "Handed", Trail = "Trail", Empty = "Nothing yet";
    internal static readonly string[] Probes = ["letter", "wave", "sweep", "curve", "trail", "empty", "handed", "counts"];
    internal static double Requested(double height, double letter) => Math.Floor(100 + 40 * height + 20 * letter);

    /// <summary>host-point-sets.lfxp for the engines, and host-point-sets.txt: how many particles there are at each of the first 40 frames (60 Hz).
    /// "births" follows the places that the graph reads, so a place of another step gives another number.</summary>
    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Create();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        File.WriteAllBytes(Path.Combine(directory, "host-point-sets.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        using var session = new EditorNativeHostSession(package, PreviewNativeLibrary.ResolveLibraryPath());
        var counts = new List<ulong>();
        for (var frame = 0; frame < 40; frame++)
        {
            session.Advance(frame / 60d, frame == 0 ? 0 : 1 / 60d);
            counts.Add(session.ReadStatistics().CpuParticles);
        }
        if (counts.Distinct().Count() < 35) throw new InvalidOperationException("The births do not follow the wave: " + string.Join(" ", counts));
        File.WriteAllText(Path.Combine(directory, "host-point-sets.txt"), string.Join(" ", counts));
    }

    internal static IEnumerable<string> Names(GraphSnapshot graph)
    {
        var child = graph.Nodes.Single(node => node.Name == "child");
        var systems = graph.Nodes.Where(node => node.Kind.Value == "CpuParticle" || CpuParticleSchema.IsContainer(node.Kind));
        return [.. systems.Select(node => $"{(node.Name == "births" ? "" : "root.")}{node.Name} {node.Id:D}"), $"child {child.Id:D}",
            .. child.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)).Select(node => $"child.{node.Name} {node.Id:D}")];
    }

    /// <summary>host: with the nodes in the graphs of the owners; without them the colours are white and the births are a rate.</summary>
    internal static GraphSnapshot Create(string text = "LIBERA", bool host = true)
    {
        var root = Scope(host);
        var births = host ? Births() : Cpu(1000, 60) with { Name = "births" };
        var group = Node("SpawnableGroup") with { Name = "child", ChildGraph = Scope(host) };
        var start = Node("OnStart");
        return (new GraphSnapshot([.. root.Nodes, births, group, start, Attributes(text)],
            [.. root.Connections, new(start.Id, group.Id, "spawn", "then")]) with { AutoDestroyWhenIdle = false });
    }

    internal static GraphSnapshot Scope(bool host)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        foreach (var name in Probes)
        {
            var (system, input) = Probe(name);
            nodes.Add(system);
            if (host) edges.Add(Read(name, nodes, edges) with { TargetNodeId = system.Id, TargetPortId = CpuParticleSchema.PortId(input) });
        }
        return new(nodes, edges);
    }

    /// <summary>The nodes of a probe, for a particle stage and for a host graph alike; the wire that leaves them.</summary>
    internal static GraphConnectionSnapshot Read(string probe, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        GraphNodeSnapshot Add(GraphNodeSnapshot node) { nodes.Add(node); return node; }
        GraphNodeSnapshot Sample(string set, string pick, double index, params NodeParameterSnapshot[] more) => Add(Node("PointSetSample",
            [Parameter("pointSet", "string", set), Parameter("domain", "string", pick), Parameter("index", "float", index), .. more]));
        GraphConnectionSnapshot Out(GraphNodeSnapshot node, string? port) => new(node.Id, Guid.Empty, null, port);
        GraphConnectionSnapshot Position(GraphNodeSnapshot sample)
        {
            var read = Add(Node("PointSetRead"));
            edges.Add(new(sample.Id, read.Id, "location", "location"));
            return Out(read, "Position");
        }
        switch (probe)
        {
            case "letter":
            {
                // The middle of the letter that the last point belongs to.
                var last = Sample(Word, "vertex", 100000, Parameter("indexMode", "string", "clamp"));
                var letter = Add(Node("PointSetReadAttribute", Parameter("attribute", "string", "LetterCenter"), Parameter("type", "string", "Float3")));
                edges.Add(new(last.Id, letter.Id, "location", "location"));
                return Out(letter, "value");
            }
            case "wave": return Position(Sample(Wave, "vertex", 5));
            case "sweep": return Position(Sample(ParticleSamples.CurvePointSet, "sweep", 0, Parameter("duration", "float", 2d)));
            case "curve":
            {
                // The Point Set comes by a wire.
                var card = Add(Node("PointSet", Parameter("pointSet", "string", ParticleSamples.CurvePointSet)));
                var curve = Add(Node("PointSetCurveSample", Parameter("u", "float", .3)));
                edges.Add(new(card.Id, curve.Id, "pointSet", "value"));
                return Out(curve, "position");
            }
            case "trail": return Position(Sample(Trail, "vertex", 0));
            case "empty": return Position(Sample(Empty, "surface", 2));
            case "handed": return Position(Sample(Handed, "vertex", 1));
            case "counts":
            {
                var info = Add(Node("PointSetInfo", Parameter("pointSet", "string", Word)));
                var both = Add(Node("ComposeVector3"));
                edges.AddRange([new(info.Id, both.Id, "x", "pointCount"), new(info.Id, both.Id, "y", "primitiveCount")]);
                return Out(both, "value");
            }
            default: throw new ArgumentOutOfRangeException(nameof(probe), probe, null);
        }
    }

    // One particle: its position is what its Update stage reads, its colour what its owner gives it.
    private static (GraphNodeSnapshot System, Guid Input) Probe(string name)
    {
        var input = Node("CpuParticleInputVector3") with { Parameters = [Parameter("value", "vector3", new[] { 1d, 1, 1 })] };
        var system = Cpu(1000, 0);
        GraphSnapshot Update(GraphSnapshot stage)
        {
            var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var parts = Node("BreakVector3");
            var four = Node("ComposeVector4");
            var color = Node("Vector4ToColor");
            var nodes = stage.Nodes.Concat([input, parts, four, color]).ToList();
            var edges = stage.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("position" or "color")).ToList();
            edges.AddRange([new(input.Id, parts.Id, "a", GraphNodeDefinition.Find(input.Kind)!.OutputPorts?.FirstOrDefault()?.Id), new(parts.Id, four.Id, "r", "x"), new(parts.Id, four.Id, "g", "y"),
                new(parts.Id, four.Id, "b", "z"), new(four.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color", GraphNodeDefinition.Find(color.Kind)!.OutputPorts?.FirstOrDefault()?.Id)]);
            edges.Add(Read(name, nodes, edges) with { TargetNodeId = output.Id, TargetPortId = "position" });
            return stage with { Nodes = nodes, Connections = edges };
        }
        return (system with
        {
            Name = name,
            Parameters = [Parameter("capacity", "int", 1)],
            ChildGraph = system.ChildGraph! with
            {
                Nodes = [.. system.ChildGraph!.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind)).Select(node =>
                    CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate" ? node with { ChildGraph = Update(node.ChildGraph!) } : node), ParticleEmission.Create(system.Id, 0, 1)]
            }
        }, input.Id);
    }

    // The Emission asks for as many particles as the wave and the last letter say: Requested.
    private static GraphNodeSnapshot Births()
    {
        var system = Cpu(1000, 0);
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        var wave = Read("wave", nodes, edges);
        var letter = Read("letter", nodes, edges);
        var parts = Node("BreakVector3");
        var side = Node("BreakVector3");
        var right = Node("Multiply", Parameter("b", "float", 20d));
        var both = Node("Add");
        var scaled = Node("Multiply", Parameter("b", "float", 40d));
        var lifted = Node("Add", Parameter("b", "float", 100d));
        var whole = Node("Floor");
        var output = Node("GroupOutputFloat") with { Name = "Spawn requests" };
        nodes.AddRange([parts, side, right, both, scaled, lifted, whole, output]);
        edges.AddRange([wave with { TargetNodeId = parts.Id, TargetPortId = "a" }, new(parts.Id, scaled.Id, "a", "y"), new(scaled.Id, both.Id, "a"),
            letter with { TargetNodeId = side.Id, TargetPortId = "a" }, new(side.Id, right.Id, "a", "x"), new(right.Id, both.Id, "b"), new(both.Id, lifted.Id, "a"),
            new(lifted.Id, whole.Id, "a"), new(whole.Id, output.Id, null, "value")]);
        return system with
        {
            Name = "births",
            Parameters = [Parameter("capacity", "int", 1000)],
            ChildGraph = system.ChildGraph! with
            {
                Nodes = [.. system.ChildGraph!.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind)), Node("ParticleEmission") with { ChildGraph = new(nodes, edges) }]
            }
        };
    }

    private static GraphNodeSnapshot Attributes(string text)
    {
        var curve = ParticleSamples.CurveAttributes();
        var nodes = curve.Nodes.ToList();
        var edges = curve.Connections.ToList();
        void Set(string name, GraphNodeSnapshot source)
        {
            var output = Node(PointSetTable.OutputKind, Parameter("name", "string", name));
            nodes.AddRange([source, output]);
            edges.Add(new(source.Id, output.Id, "model", GraphNodeDefinition.Find(source.Kind)!.OutputPorts?.FirstOrDefault()?.Id));
        }
        // The card starts with the letters of LIBERA; another word brings its own, as the editor bakes them.
        Set(Word, text == "LIBERA" ? Node(TextPointSource.TextKind) : Node(TextPointSource.TextKind, Parameter("text", "string", text),
            Parameter("curves", NodeParameter.BakedDataType, Convert.ToBase64String(LiberaFx.Services.PointSets.TextFonts.Read(text, "", "", 700, null, null).Encode()))));
        // Wave: amplitude, frequency, phase and speed in turns: it rises for the first 0.8 seconds, by one or two births a frame.
        Set(Wave, ProceduralGraph.WithRecipe(Node("ProceduralModel"), new ProceduralRecipe
        {
            Modifiers = [new() { Kind = 3, Flags = 1 | 16, Axis = 1, Values = [1, 0, -.15f, .5f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }]
        }, ownStages: false));
        Set(Trail, Node(PointSetTable.ParticlesKind, Parameter("system", "string", "sweep")));
        Set(Empty, Node(PointSetTable.EventsKind, Parameter("system", "string", "sweep")));
        Set(Handed, Node(PointSetTable.ExternalPointsKind, Parameter("slot", "string", "Hits")));
        return Node(GraphLayers.AttributeLayerKind) with { ChildGraph = new(nodes, edges) };
    }
}
