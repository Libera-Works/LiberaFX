using System.Text.Json;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #464 Remap (docs/design/procedural-nodes.md) lowers into Subtract, Divide, Multiply and Add before anything compiles:
/// To: lower + (Value - From: lower) / (From: upper - From: lower) * (To: upper - To: lower). These take the type of the value,
/// so a vector is mapped number by number, and the CPU, both Render Graphs, the GPU and every engine need nothing new.
/// A first range without width gives the lower end of the second, as in a picture: the part is then 0 (a division by 0 is 0).
/// The last node keeps the authored node's id, so whatever names the authored node finds its value.
/// </summary>
public static class RemapLowering
{
    public const string Kind = "Remap";
    private static readonly string[] Kinds = [Kind, "RemapVector2", "RemapVector3", "RemapVector4"];

    public static bool IsNode(GraphNodeKind kind) => Kinds.Contains(kind.Value);

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        var nodes = graph.Nodes.Where(node => !IsNode(node.Kind))
            .Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Lower(child) } : node).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes.Where(node => IsNode(node.Kind))) Lower(node, nodes, edges);
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => IsNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    /// <summary>What comes into a pin: a wire, or the number on the card.</summary>
    private readonly record struct Input(Source? Wire, double Number);

    private static void Lower(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var wires = edges.Where(edge => edge.TargetNodeId == node.Id).ToDictionary(edge => edge.TargetPortId ?? "a", edge => new Source(edge.SourceNodeId, edge.SourcePortId));
        edges.RemoveAll(edge => edge.TargetNodeId == node.Id);
        var ids = new CameraLoweringBuilder("Remap", node, nodes, edges);
        Input Number(string port) => wires.TryGetValue(port, out var wire) ? new(wire, 0) : new(null, CameraLoweringBuilder.Number(node, port));

        Input Make(Guid id, string kind, Input a, Input b)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            List<NodeParameterSnapshot> numbers = [];
            foreach (var (port, input) in (ReadOnlySpan<(string, Input)>)[("a", a), ("b", b)])
                if (input.Wire is { } wire) ids.Wire(wire, id, port);
                else numbers.Add(new(port, "float", JsonSerializer.SerializeToElement(input.Number)));
            nodes.Add(new(id, definition.Kind, definition.Name, node.X, node.Y, definition.PortType, definition.PortCategory,
                Parameters: numbers.Count == 0 ? null : numbers, IsPolymorphic: true));
            return new(new Source(id, null), 0);
        }
        // Between two numbers on the card there is nothing to compute while the effect plays.
        Input Width(string role, Input upper, Input lower) => upper.Wire is null && lower.Wire is null
            ? new(null, upper.Number - lower.Number) : Make(ids.Id(role), "Subtract", upper, lower);

        var (fromLower, toLower) = (Number("inLower"), Number("outLower"));
        var from = Width("from", Number("inUpper"), fromLower);
        var to = Width("to", Number("outUpper"), toLower);
        var value = node.Kind.Value == Kind || wires.ContainsKey("a") ? Number("a") : Constant(node, ids);
        var above = Make(ids.Id("above"), "Subtract", value, fromLower);
        var part = from is { Wire: null, Number: 0 } ? Make(ids.Id("part"), "Multiply", above, from) : Make(ids.Id("part"), "Divide", above, from);
        Make(node.Id, "Add", Make(ids.Id("scaled"), "Multiply", part, to), toLower);
        var result = nodes[^1];
        nodes[^1] = result with { Name = node.Name };
        for (var index = 0; index < edges.Count; index++)
            if (edges[index].SourceNodeId == node.Id) edges[index] = edges[index] with { SourcePortId = null };
    }

    /// <summary>The vector on the card of an explicitly typed Remap.</summary>
    private static Input Constant(GraphNodeSnapshot node, CameraLoweringBuilder ids)
    {
        var width = node.Kind.Value[^1] - '0';
        var value = ids.Node($"FloatX{width}", "value", ("value", $"vector{width}", CameraLoweringBuilder.Vector(node, "a", new double[width])));
        return new(new Source(value, CameraLoweringBuilder.OutputPort($"FloatX{width}")), 0);
    }
}
