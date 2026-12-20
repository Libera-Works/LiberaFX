using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>#192: the graph of a Procedural Model as a recipe, its limits and its error texts.</summary>
internal static class GeometryGraphTests
{
    public static void Run()
    {
        SameAsAList();
        Edits();
        Errors();
        Console.WriteLine("Geometry graph passed: the bytes of a chain, edits and free nodes, pins, errors.");
    }

    private static Guid Id(int number) => new(number, 0, 0, new byte[8]);

    private static GraphNodeSnapshot Node(int id, string kind, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? throw new InvalidOperationException($"{kind} is missing.");
        return new(Id(id), definition.Kind, kind["Geometry".Length..] + id, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
    }

    private static GraphConnectionSnapshot Wire(int from, int to, string port = "geometry") => new(Id(from), Id(to), port, "value");

    private static byte[] Encode(GraphSnapshot graph)
    {
        var recipe = ProceduralGeometryGraph.ToRecipe(graph);
        ProceduralResourceSchema.Validate(recipe, "ProceduralModel");
        return Encode(recipe);
    }

    private static byte[] Encode(ProceduralRecipe recipe) => GeometryPlanWriter.Encode(GeometryPlanWriter.Chain(recipe, _ => false));

    // One node for each modifier, in a row: the bytes of the list that a Procedural Model has kept until now.
    private static void SameAsAList()
    {
        var nodes = new List<GraphNodeSnapshot> { Node(1, "GeometryShape", ("shape", "string", "Plane"), ("segmentsU", "int", 2), ("segmentsV", "int", 1)) };
        var wires = new List<GraphConnectionSnapshot>();
        var modifiers = new List<ProceduralModifier>();
        for (var kind = 0; kind < ProceduralResourceSchema.ModifierNames.Length; kind++)
        {
            var values = new float[16];
            var saved = new List<(string, string, object)> { ("customPivot", "bool", true) };
            for (var index = 0; index < 16; index++)
                if (ProceduralResourceSchema.ModelParameterName(kind, index) is { } name)
                {
                    values[index] = index == 3 ? 0 : .25f + index / 32f;
                    saved.Add((ProceduralGraph.ParameterId(name), "float", values[index]));
                }
            nodes.Add(Node(kind + 2, "Geometry" + ProceduralResourceSchema.ModifierNames[kind], [.. saved]));
            wires.Add(Wire(kind + 1, kind + 2));
            modifiers.Add(new() { Id = Id(kind + 2), Kind = kind, Flags = kind == 9 ? 11u : 3u, Values = values });
        }
        nodes.Add(Node(99, "GeometryResult"));
        wires.Add(Wire(nodes.Count - 1, 99));
        var recipe = new ProceduralRecipe { Shape = 14, SegmentsU = 2, SegmentsV = 1, Modifiers = [.. modifiers] };
        var wanted = Encode(recipe);
        Require(Encode(new GraphSnapshot(nodes.ToArray(), wires.ToArray())).SequenceEqual(wanted), "A row of nodes must make the bytes of the list.");
        nodes.Reverse();
        Require(Encode(new GraphSnapshot(nodes.ToArray(), wires.ToArray())).SequenceEqual(wanted), "The saved order of the nodes must not matter.");
        var made = ProceduralGeometryGraph.FromRecipe(recipe, Id(500), ownStages: false);
        Require(Encode(made).SequenceEqual(wanted) && made.Nodes.Count == nodes.Count, "A list made into nodes must keep its bytes.");
        Require(made.Nodes.All(node => nodes.All(other => other.Id != node.Id)), "Nodes of another owner need ids of their own.");
        foreach (var kind in Enumerable.Range(0, ProceduralResourceSchema.ModifierNames.Length))
            Encode(new ProceduralRecipe { Shape = 14, SegmentsU = 2, SegmentsV = 1, Modifiers = [ProceduralGeometryGraph.CreateModifier(kind)] });
    }

    private static GraphSnapshot Chain() => new(
    [
        Node(1, "GeometryShape", ("shape", "string", "Leaf"), ("segmentsU", "int", 4), ("segmentsV", "int", 2)),
        Node(2, "GeometryBend", ("angle", "float", 40f), ("exposed", "string", "angle")),
        Node(3, "GeometryTaper"),
        Node(7, "GeometryResult"),
        Node(8, "GeometryTwist", ("exposed", "string", "angle")) // reaches nothing: no step, and no error for its empty input
    ], [Wire(1, 2), Wire(2, 3), Wire(3, 7), Wire(2, 8)]);

    // An edit of the stack keeps the nodes it does not show, and the places of the others.
    private static void Edits()
    {
        var graph = Chain();
        var recipe = ProceduralGeometryGraph.ToRecipe(graph);
        Require(recipe.Modifiers.Select(item => item.Id).SequenceEqual([Id(2), Id(3)]) && recipe.Modifiers[0].Exposed == 1, "The stack is the line to the result.");
        var edited = ProceduralGeometryGraph.FromRecipe(recipe with { Modifiers = [recipe.Modifiers[1], ProceduralGeometryGraph.CreateModifier(5) with { Id = Id(9) }] }, Id(500), graph);
        Require(ProceduralGeometryGraph.ToRecipe(edited).Modifiers.Select(item => item.Id).SequenceEqual([Id(3), Id(9)]), "The edited line.");
        Require(edited.Nodes.Select(node => node.Id).Order().SequenceEqual(new[] { Id(1), Id(3), Id(7), Id(8), Id(9) }.Order()), "A free node stays; a removed modifier goes.");
        Require(edited.Connections.All(edge => edge.SourceNodeId != Id(2) && edge.TargetNodeId != Id(2)), "No wire of a removed modifier stays.");
        var longer = ProceduralGeometryGraph.FromRecipe(recipe, Id(500), ProceduralGeometryGraph.FromRecipe(new ProceduralRecipe(), Id(500)));
        Require(longer.Nodes.Select(node => (node.X, node.Y)).SequenceEqual([(80, 80), (480, 80), (780, 80), (1080, 80)]), "New modifiers stand in one row before the result.");
        // Both nodes with an exposed value have a pin, also in a graph that cannot compile.
        Require(ProceduralGeometryGraph.PinModifiers(graph).Select(item => item.Id).SequenceEqual([Id(2), Id(3), Id(8)]), "The pins: the line first.");
        var broken = graph with { Connections = [Wire(2, 3), Wire(3, 2)] };
        Require(ProceduralGeometryGraph.PinModifiers(broken).Count == 3, "A circle must not hide the pins.");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("ProceduralModel"))!;
        var ports = ProceduralResourceSchema.Effective(definition, null, graph).InputPorts!;
        Require(ports.Count == 2 && ports[0].Id == ProceduralResourceSchema.ScalarPort(Id(2), 0), "Only exposed values are pins.");
    }

    private static void Errors()
    {
        var graph = Chain();
        GraphSnapshot Without(int from, int to) => graph with { Connections = [.. graph.Connections.Where(edge => edge.SourceNodeId != Id(from) || edge.TargetNodeId != Id(to))] };
        GraphSnapshot With(params GraphConnectionSnapshot[] wires) => graph with { Connections = [.. graph.Connections, .. wires] };
        Expect(Without(3, 7), "Wire a geometry node to 'Result7'.");
        Expect(Without(1, 2), "'Bend2' needs a geometry in its 'Geometry' input.");
        Expect(With(Wire(3, 2)), "'Bend2' takes one geometry in its 'Geometry' input.");
        Expect(Without(1, 2) with { Connections = [.. Without(1, 2).Connections, Wire(3, 2)] }, "reads its own value: the geometry nodes are wired in a circle.");
        Expect(graph with { Nodes = [.. graph.Nodes, graph.Nodes[0]] }, "has the same id as");
        Expect(graph with { Nodes = [.. graph.Nodes.Where(node => node.Id != Id(7))] }, "needs one Geometry Result node; it has 0.");
        // A chain much longer than the stack of a thread is deep is an error text.
        var count = 20000;
        Expect(new([Node(1, "GeometryShape"), .. Enumerable.Range(2, count).Select(id => Node(id, "GeometryTwist")), Node(count + 2, "GeometryResult")],
            [.. Enumerable.Range(1, count + 1).Select(id => Wire(id, id + 1))]), "The graph of a Procedural Model can have 64 nodes; it has 20001.");
    }

    private static void Expect(GraphSnapshot graph, string text)
    {
        var error = Error(() => Encode(graph));
        Require(error.Contains(text, StringComparison.Ordinal), $"Expected \"{text}\", got \"{error}\".");
    }

    private static string Error(Action action)
    {
        try { action(); }
        catch (InvalidDataException error) { return error.Message; }
        throw new InvalidOperationException("An error was expected.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
