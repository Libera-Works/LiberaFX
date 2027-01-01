using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #534: what a node definition promises in "places", the export keeps. Every node is put into every place that it names, in an
// effect where that graph is really used, and the effect is compiled. The few nodes that ask for more than this are listed (Asks).
internal static class NodePlacesExportTests
{
    private const string Points = "Points", Line = "Line", Word = "Word";
    // What a node asks for that this test does not give, by its answer. Anything else that the export refuses is a fault.
    private static readonly Dictionary<string, string> Asks = new(StringComparer.Ordinal)
    {
        ["EnumBranchTime"] = "must be inside an Enum Select case",
        ["GpuParticle"] = "Connect an Emitter Matrix instead",
        ["PointSetOutput"] = "has no source",
        ["EventOfParticle"] = "has no Burst per Event for them",
        ["ImageResult"] = "needs one Image Result node; it has 2",
        ["RenderCameraWrap"] = "set its bounds to Camera",
        ["TopologyOutput"] = "needs one connected Source",
        ["WorldFieldCarry"] = "needs a Field wired to Field",
        ["WorldFieldCollectExternal"] = "choose at least one tag",
        ["CollideField"] = "needs the name of an SDF Field or of a Scene Depth Field",
        ["WorldFieldCollectFields"] = "choose at least one tag",
        ["WorldFieldCollectFluids"] = "choose at least one tag",
        ["WorldFieldCollectParticles"] = "choose at least one tag",
        ["WorldFieldComposite"] = "needs a Field wired to A",
        ["WorldFieldDerived"] = "choose the CPU particle system its ribbon follows",
        ["WorldFieldGather"] = "choose the CPU or GPU particle system it gathers",
        ["WorldFieldLineVelocity"] = "choose the topology whose lines it reads",
        ["WorldFieldSdf"] = "needs an SDF Shape wired to Shapes"
    };

    public static void Run()
    {
        var world = Documents();
        var broken = new List<string>();
        var asked = 0;
        var compiled = 0;
        foreach (var (place, document, path) in world)
        {
            if (Try(place, document, path) is { } unsound) throw new InvalidOperationException($"The document for {NodePlaces.Id(place)} is not sound: {unsound}");
            foreach (var definition in GraphNodeDefinition.AuthoringCore.Where(item => item.Places.IsUsable(place) && NodeAvailabilityTests.IsLeaf(item)))
            {
                var error = Try(place, Put(place, document, path, definition), path);
                if (error is null) { compiled++; continue; }
                if (Asks.TryGetValue(definition.TypeName, out var why) && error.Contains(why, StringComparison.Ordinal)) asked++;
                else broken.Add($"{definition.TypeName} in {NodePlaces.Id(place)}: {error}");
            }
        }
        if (broken.Count != 0)
            throw new InvalidOperationException("Nodes that say they are usable, and the export refuses them:\n" + string.Join("\n", broken));
        Console.WriteLine($"Node places and export: {compiled} nodes in {world.Count} places compiled; {asked} ask for more, as listed.");
    }

    private static string? Try(NodePlace place, GraphSnapshot graph, IReadOnlyList<Guid> path)
    {
        try
        {
            // The Sprite Renderer of the document needs its camera, so its graph is compiled as its card does it.
            if (place == NodePlace.CpuRender)
            {
                RenderGraphCompilation.Compile(Owner(graph, path));
                return null;
            }
            // Nothing draws the Custom Topology of the document, so its rule is compiled as its card does it.
            if (place == NodePlace.CustomTopology)
            {
                CustomTopologyCompilation.Compile(graph.Nodes.Single(node => node.Id == path[0]).ChildGraph!.Nodes.Single(node => node.Id == path[1]));
                return null;
            }
            SpawnableGroupPackage.Compile(graph);
            return null;
        }
        catch (Exception error)
        {
            return error.GetType().Name + ": " + error.Message.ReplaceLineEndings(" ");
        }
    }

    // The effect with the node in the graph at the path: its Point Sets chosen, its inputs without a value of their own wired.
    private static GraphSnapshot Put(NodePlace place, GraphSnapshot graph, IReadOnlyList<Guid> path, GraphNodeDefinition definition) => At(graph, path, 0, scope =>
    {
        var nodes = scope.Nodes.ToList();
        var edges = scope.Connections.ToList();
        var node = Node(definition);
        nodes.Add(node);
        if (VariableSchema.Is(definition.Kind) && definition.TypeName != VariableSchema.DeclarationKind) nodes.Add(Node(Find(VariableSchema.DeclarationKind)));
        foreach (var port in DynamicPinSchema.Effective(definition, node.Parameters).InputPorts ?? [])
        {
            var source = port.PortType switch
            {
                "Location" => Node(Find("PointSetSample")),
                "Matrix" => Node(Find("MatrixCompose")),
                "Float" or "Bool" or "Int32" or "FloatX2" or "FloatX3" or "FloatX4" or "Color" => Node(Find(port.PortType)),
                { } name when GraphEnumDefinition.TryGetTypeId(name, out var type) &&
                    GraphNodeDefinition.Find(new GraphNodeKind(GraphEnumBranchSchema.ValueKind(type))) is { } value => Node(value),
                _ => null
            };
            if (source is null || definition.TypeName == "PointSetSample" && port.Id == "curve" || place == NodePlace.LocalField && port.Id == "linger" /* writes to the world */ || !GraphNodeDefinition.Find(source.Kind)!.Places.IsUsable(place)) continue;
            nodes.Add(source);
            var output = GraphNodeDefinition.Find(source.Kind)!.OutputPorts;
            edges.Add(new(source.Id, node.Id, port.Id, output is { Count: > 0 } ? output[0].Id : null));
        }
        return scope with { Nodes = nodes, Connections = edges };
    });

    private static GraphNodeSnapshot Owner(GraphSnapshot graph, IReadOnlyList<Guid> path)
    {
        var owner = graph.Nodes.Single(node => node.Id == path[0]);
        foreach (var id in path.Skip(1)) owner = owner.ChildGraph!.Nodes.Single(node => node.Id == id);
        return owner;
    }

    private static GraphSnapshot At(GraphSnapshot graph, IReadOnlyList<Guid> path, int depth, Func<GraphSnapshot, GraphSnapshot> change) =>
        depth == path.Count ? change(graph) : graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != path[depth] ? node : node with { ChildGraph = At(node.ChildGraph!, path, depth + 1, change) }).ToArray()
        };

    private static GraphNodeDefinition Find(string kind) =>
        GraphNodeDefinition.All.FirstOrDefault(item => item.Namespace == "LiberaFx" && item.TypeName == kind) ?? throw new InvalidOperationException($"There is no node {kind}.");

    private static GraphNodeSnapshot Node(GraphNodeDefinition definition)
    {
        // A particle system starts without the hidden drafts of its topology.
        var parameters = definition.TypeName == "GpuParticle" ? [] : definition.Parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, Chosen(definition, item) is { } chosen
            ? JsonSerializer.SerializeToElement(chosen) : item.DefaultValue)).ToArray();
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters,
            Curve: definition.Kind == GraphNodeKind.FloatFCurve ? new([new(Guid.NewGuid(), 0, 0, 0, 0, CurveInterpolation.Linear), new(Guid.NewGuid(), 1, 1, 0, 0, CurveInterpolation.Linear)]) : null);
    }

    // A name that the document has, for a parameter that starts empty.
    private static string? Chosen(GraphNodeDefinition definition, NodeParameterDefinition parameter) => (definition.TypeName, parameter.Id) switch
    {
        ("PointSetReadAttribute", "attribute") => "LetterCenter",
        ("PointSetReadAttribute", "type") => "Float3",
        (VariableSchema.ReadKind or VariableSchema.SetKind, VariableSchema.Name) => "Variable",
        (_, "pointSet") => definition.TypeName.StartsWith("PointSetCurve", StringComparison.Ordinal) ? Line : Points,
        _ => null
    };

    // The document of NodeAvailabilityTests with one graph of every place, where the graphs are used: the Point Attributes card stands
    // between a model and its Point Set Output, and the Constraint, which needs links of its own, is there only for its own place.
    private static List<(NodePlace Place, GraphSnapshot Document, Guid[] Path)> Documents()
    {
        var world = NodeAvailabilityTests.World.Create();
        var whole = world.Workspace.CreateSnapshot();
        var constraint = world.Places[NodePlace.Constraint];
        var points = world.Places[NodePlace.PointAttributes];
        var graph = At(whole, constraint[..^1], 0, connect => connect with { Nodes = connect.Nodes.Where(node => node.Id != constraint[^1]).ToArray() });
        graph = At(graph, points[..^1], 0, attributes =>
        {
            GraphNodeSnapshot Output(string name) => Node(Find(PointSetTable.OutputKind)) with
            {
                Parameters = [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement(name))]
            };
            var line = ParticleSamples.CurveAttributes().Nodes.Single(node => node.Kind.Value == PointSetTable.ProceduralSplineKind);
            var (model, plain, named, text, word) = (Node(Find("ProceduralModel")), Output(Points), Output(Line), Node(Find(TextPointSource.TextKind)), Output(Word));
            return attributes with
            {
                Nodes = [.. attributes.Nodes, model, line, plain, named, text, word],
                Connections = [.. attributes.Connections, new(model.Id, points[^1], "value", "value"), new(points[^1], plain.Id, "model", "points"), new(line.Id, named.Id, "model", "points"), new(text.Id, word.Id, "model", "points")]
            };
        });
        // Instance Remaining counts to the end of a life.
        foreach (var scope in new[] { [], world.Places[NodePlace.Spawnable] })
            graph = At(graph, scope, 0, inside => inside with { Nodes = [.. inside.Nodes, Node(Find("LifeTime"))] });
        return world.Places.Where(item => item.Key != NodePlace.Constraint).Select(item => (item.Key, graph, item.Value)).ToList();
    }
}
