using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #359 And, Or, Xor and Not (docs/design/value-logic.md) lower into ordinary number nodes before anything compiles. A Bool
/// is the number 0 or 1 at run time, so And = Min, Or = Max, Not = 1 - a and Xor = |a - b|, one node per input after the
/// first. The CPU VM, both Render Graphs and every engine evaluate them with nothing new. An input without a wire does
/// not count. The result node keeps the authored node's id, so whatever names the authored node finds its value.
/// The GPU kernels do the same with Selects (GpuLogicLowering); a test compares all combinations.
/// </summary>
public static class ValueLogicLowering
{
    public const string AndKind = "And";
    public const string OrKind = "Or";
    public const string XorKind = "Xor";
    public const string NotKind = "Not";
    private const string ResultKind = "LogicRuntimeBool";

    public static bool IsNode(GraphNodeKind kind) => kind.Value is AndKind or OrKind or XorKind or NotKind;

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

    private static void Lower(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        // In the order of the pins, not of the wires, so a graph gives the same program however it was wired.
        var ports = DynamicPinSchema.Effective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters).InputPorts!;
        var inputs = ports.Select(port => edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port.Id))
            .Where(edge => edge is not null).Select(edge => new Source(edge!.SourceNodeId, edge.SourcePortId)).ToArray();
        edges.RemoveAll(edge => edge.TargetNodeId == node.Id);
        var b = new CameraLoweringBuilder("ValueLogic", node, nodes, edges);
        var kind = node.Kind.Value;
        // Numbers inside, a Bool outside: the lowered graph is well typed, as it is checked again after this.
        var numbers = inputs.Select((input, index) => b.Op("BoolToFloat", $"in{index}", ("a", input))).ToList();
        var neutral = b.Float("neutral", kind is AndKind or NotKind ? 1 : 0);
        Source value;
        if (kind == NotKind) value = numbers.Count == 0 ? neutral : b.Op("Subtract", "not", ("a", neutral), ("b", numbers[0]));
        else
        {
            value = numbers.Count == 0 ? neutral : numbers[0];
            for (var index = 1; index < numbers.Count; index++)
                value = kind == XorKind
                    ? b.Op("Abs", $"xor{index}", ("a", b.Op("Subtract", $"difference{index}", ("a", value), ("b", numbers[index]))))
                    : b.Op(kind == AndKind ? "Min" : "Max", $"{index}", ("a", value), ("b", numbers[index]));
        }
        var result = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == ResultKind);
        nodes.Add(node with { Kind = result.Kind, PortType = result.PortType, PortCategory = result.PortCategory,
            Parameters = [new("value", "float", System.Text.Json.JsonSerializer.SerializeToElement(0d))] });
        b.Wire(value, node.Id, "a");
        for (var index = 0; index < edges.Count; index++)
            if (edges[index].SourceNodeId == node.Id) edges[index] = edges[index] with { SourcePortId = null };
    }
}
