using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #359 Select (docs/design/value-logic.md) lowers, before anything else, into one internal node per input after the first:
/// "below the limit i keep the value so far, from i on take input i". A number is rounded down that way and stops at the
/// first and the last input without more math; Wrap Around first takes the number modulo the inputs. The internal node is
/// one VM operation (Select in Editor/Assets/Vm/Operations.json) and one Select in a GPU Render Graph. A Bool passes as the
/// number 0 or 1. The last node keeps the authored node's id. The kernels of GPU particles do the same (GpuLogicLowering).
/// </summary>
public static class SelectLowering
{
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        var selects = graph.Nodes.Where(node => SelectSchema.IsNode(node.Kind)).ToArray();
        var resolved = selects.Length == 0 ? null : GraphPolymorphism.Resolve(graph);
        var nodes = graph.Nodes.Where(node => !SelectSchema.IsNode(node.Kind))
            .Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Lower(child) } : node).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in selects) Lower(node, resolved![node.Id], nodes, edges);
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => SelectSchema.IsNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    private static void Lower(GraphNodeSnapshot node, GraphNodeDefinition definition, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var b = new CameraLoweringBuilder("Select", node, nodes, edges);
        var isBool = definition.PortType == "Bool";
        Source? Wired(string port, bool number)
        {
            if (edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port) is not { } edge) return null;
            var source = new Source(edge.SourceNodeId, edge.SourcePortId);
            return number ? b.Op("BoolToFloat", $"{port}.number", ("a", source)) : source;
        }
        var ports = definition.InputPorts!.Where(port => SelectSchema.IsValuePort(port.Id)).Select(port => port.Id).ToArray();
        var chooser = Wired(SelectSchema.ChooserPort, definition.GetInputPortType(SelectSchema.ChooserPort) == "Bool") ??
            b.Float(SelectSchema.ChooserPort, SelectSchema.Number(node, SelectSchema.ChooserPort));
        if (SelectSchema.Number(node, SelectSchema.RangeParameter) == 1)
        {
            var count = b.Float("count", ports.Length);
            chooser = b.Op("Subtract", "wrapped", ("a", chooser), ("b", b.Op("Floor", "turns", ("a", chooser), ("b", count))));
        }
        var (suffix, width) = definition.PortType switch
        {
            "FloatX2" => ("Vector2", 2), "FloatX3" => ("Vector3", 3), "FloatX4" or "Location" => ("Vector4", 4), "Color" => ("Color", 4),
            "Float" or "Bool" => ("Float", 1), _ => ("Matrix", 0)
        };
        var parameter = suffix == "Float" ? "float" : suffix.ToLowerInvariant();
        var values = ports.Select(port => Wired(port, isBool)).ToArray();
        edges.RemoveAll(edge => edge.TargetNodeId == node.Id);
        // An input without a wire has its pin's number in every component; a Matrix is the identity.
        (string, string, object)[] Unwired(string side, int input) => values[input] is not null || width == 0 ? [] :
            [(side, parameter, width == 1 ? Number(input) : Enumerable.Repeat(Number(input), width).ToArray())];
        double Number(int input) => isBool ? 0 : SelectSchema.Number(node, ports[input]);
        Guid previous = default;
        for (var input = 1; input < ports.Length; input++)
        {
            var last = input == ports.Length - 1 && !isBool;
            var kind = SelectSchema.RuntimePrefix + suffix;
            (string, string, object)[] parameters = [("limit", "float", (double)input),
                .. input == 1 ? Unwired("below", 0) : [], .. Unwired("reached", input)];
            var level = b.Node(kind, last ? "result" : $"level{input}", parameters);
            if (last) level = KeepId(level, node, nodes);
            b.Wire(chooser, level, "number");
            if (input > 1) b.Wire(new(previous, "value"), level, "below");
            else if (values[0] is { } first) b.Wire(first, level, "below");
            if (values[input] is { } value) b.Wire(value, level, "reached");
            previous = level;
        }
        if (isBool) b.Wire(new(previous, "value"), KeepId(b.Node("LogicRuntimeBool", "result", ("value", "float", 0d)), node, nodes), "a");
        for (var index = 0; index < edges.Count; index++)
            if (edges[index].SourceNodeId == node.Id) edges[index] = edges[index] with { SourcePortId = isBool ? null : "value" };
    }

    private static Guid KeepId(Guid made, GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes)
    {
        var index = nodes.FindIndex(item => item.Id == made);
        nodes[index] = nodes[index] with { Id = node.Id, Name = node.Name };
        return node.Id;
    }
}
