using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

// Engine comparison (#144): the packages and the shared spec the engine-side comparisons read
// (Tools/Benchmarks/Unity, Tools/Benchmarks/Unreal). Every package is the bundled CpuFountain sample graph;
// the simulation variants only change the container's rate and capacity, so the benchmark is the sample.
//   engine-fountain-visual.lfxp      the sample as shipped
//   engine-fountain-sim-1/10/1k/10k  the same graph emitting for ~1 / 10 / 1,000 / 10,000 live particles
//   engine-fountain-points-<N>x<1|1k>  #256: ONE effect drawing N fountains at the N points of the shared name
//                                    LiberaComparison/Fountains (External Points, From = Shared name), each emitting
//                                    for ~1 or ~1,000 live particles: the point-passing column of the scaling comparison
//   engine-fountain-template.lfxp    #151 stage 0: the engine's Fountain template rebuilt at 10000/s
//                                    (EngineComparisonTemplateFixture)
//   engine-fountain-spec.json        the sample's values (lifetime, size, colour, velocity, gravity, curves, rates)
//                                    that the engine-native fountains are built from
internal static class EngineComparisonFixtures
{
    public static void Write(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new isolated fixture directory.");
        Directory.CreateDirectory(directory);
        var graph = ParticleSamples.Create("CpuFountain");
        var container = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var nodes = All(graph).ToArray();
        double[] Values(string name, string parameter)
        {
            var value = nodes.Single(node => node.Name == name).Parameters!.Single(item => item.Id == parameter).Value;
            return value.ValueKind == JsonValueKind.Array ? value.EnumerateArray().Select(item => item.GetDouble()).ToArray() : [value.GetDouble()];
        }
        var lifetime = Values("Particle lifetime", "value")[0];
        var rate = container.Parameters!.Single(item => item.Id == "rate").Value.GetDouble();
        var fade = nodes.Single(node => node.Name == "Fade out curve");
        var spec = new JsonObject
        {
            ["lifetime"] = lifetime,
            ["size"] = Values("Glow diameter", "value")[0],
            ["color"] = Array(Values("Initial tint", "value")),
            ["velocityBase"] = Array(Values("Upward velocity", "b")),
            ["velocitySpread"] = Array(Values("Horizontal spread", "b")),
            ["gravity"] = Array(Values("Velocity + gravity", "acceleration")),
            ["alphaCurve"] = Array(CurveKeys(fade)),
            ["visualRate"] = rate,
            ["rate10"] = 10 / lifetime,
            ["rate1k"] = 1000 / lifetime,
            ["rate10k"] = 10000 / lifetime,
        };
        File.WriteAllText(Path.Combine(directory, "engine-fountain-spec.json"), spec.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.WriteAllBytes(Path.Combine(directory, "engine-fountain-visual.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        foreach (var (label, live) in new[] { ("1", 1), ("10", 10), ("1k", 1000), ("10k", 10000) })
        {
            var variant = graph with { Nodes = graph.Nodes.Select(node => node.Id != container.Id ? node : node with { Parameters =
            [
                .. node.Parameters!.Where(item => item.Id is not "rate" and not "capacity"),
                new("rate", "float", JsonSerializer.SerializeToElement(live / lifetime)),
                new("capacity", "int", JsonSerializer.SerializeToElement(Math.Max(64, live * 2))),
            ] }).ToArray() };
            File.WriteAllBytes(Path.Combine(directory, $"engine-fountain-sim-{label}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(variant)));
        }
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = [new SharedPointName(PointsId, PointsName, [])];
        try
        {
            foreach (var count in new[] { 10, 100, 500 })
                foreach (var (label, live) in new[] { ("1", 1), ("1k", 1000) })
                {
                    var points = FromSharedPoints(graph, container.Id, count * live / lifetime, Math.Max(64, count * live * 2));
                    GraphValidator.ValidateDocument(points);
                    File.WriteAllBytes(Path.Combine(directory, $"engine-fountain-points-{count}x{label}.lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(points)));
                }
        }
        finally { SharedPointNames.Current = saved; }
        File.WriteAllBytes(Path.Combine(directory, "engine-fountain-template.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(EngineComparisonTemplateFixture.Create(graph))));
    }

    // #256: the shared name the point-passing fixtures read; the engine publishes N points under it.
    internal const string PointsName = "LiberaComparison/Fountains";
    internal static readonly Guid PointsId = new("25600000-0000-0000-0000-000000000001");
    const string PointsSet = "Fountains";

    // The sample with its particles born at a random point of the shared name instead of at the emitter (Spawn:
    // Point Set Sample on the vertices → Point Set Read Position), the rate and capacity for every fountain.
    static GraphSnapshot FromSharedPoints(GraphSnapshot graph, Guid container, double rate, int capacity)
    {
        GraphSnapshot Rewire(GraphSnapshot current)
        {
            var nodes = current.Nodes.Select(node => node with
            {
                ChildGraph = node.ChildGraph is { } child ? Rewire(child) : null,
                Parameters = node.Id != container ? node.Parameters :
                [
                    .. node.Parameters!.Where(item => item.Id is not "rate" and not "capacity"),
                    new("rate", "float", JsonSerializer.SerializeToElement(rate)),
                    new("capacity", "int", JsonSerializer.SerializeToElement(capacity)),
                ],
            }).ToList();
            var edges = current.Connections.ToList();
            var emitter = nodes.SingleOrDefault(node => node.Name == "Emitter position");
            if (emitter is null) return current with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
            var wire = edges.Single(edge => edge.SourceNodeId == emitter.Id && edge.TargetPortId == "position");
            edges.Remove(wire);
            var sample = Node("PointSetSample", "A fountain's point", ("pointSet", "string", PointsSet), ("domain", "string", "vertex"));
            var read = Node("PointSetRead", "Its position");
            nodes.Add(sample);
            nodes.Add(read);
            edges.Add(new(sample.Id, read.Id, "location", "location"));
            edges.Add(new(read.Id, wire.TargetNodeId, "position", "Position"));
            return current with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
        }
        var rewired = Rewire(graph);
        var external = Node(PointSetTable.ExternalPointsKind, "Every fountain", ("source", "string", "shared"),
            ("shared", "string", PointsId.ToString("D")), ("sharedName", "string", PointsName));
        var output = Node(PointSetTable.OutputKind, "Point Set", ("name", "string", PointsSet));
        var layer = Node(GraphLayers.AttributeLayerKind, "Attribute Graph") with
        {
            ChildGraph = new([external, output], [new(external.Id, output.Id, "model", "points")]),
        };
        return rewired with { Nodes = [.. rewired.Nodes, layer] };
    }

    static GraphNodeSnapshot Node(string kind, string name, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return RenderGraphSchema.WithDefault(new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType,
            definition.PortCategory, Parameters: values.Select(value =>
                new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value))).ToArray()));
    }

    static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? [node, .. All(child)] : new[] { node });

    static JsonArray Array(IEnumerable<double> values) => new(values.Select(value => (JsonNode)JsonValue.Create(value)!).ToArray());

    // The fade curve's (time, value) keys; the sample's curve is linear.
    static IEnumerable<double> CurveKeys(GraphNodeSnapshot curve)
    {
        var snapshot = curve.Curve ?? throw new InvalidDataException("Fade out curve has no keys.");
        foreach (var key in snapshot.Keys) { yield return key.TimeSeconds; yield return key.Value; }
    }
}
