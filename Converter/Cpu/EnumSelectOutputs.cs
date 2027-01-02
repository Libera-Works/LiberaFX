using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #648: the record of an Enum Select names the nodes it reads, and Core takes the first output of each. So a wire from another output gets a move in front, which belongs to the
/// Enum Select and is, as every node behind a case, only calculated when the case is taken. All other wires stay as they are.
/// </summary>
internal static class EnumSelectOutputs
{
    public static (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Connections) Lower(GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] connections,
        IReadOnlyDictionary<GraphNodeKind, GraphNodeDefinition> definitions)
    {
        var byId = nodes.ToDictionary(node => node.Id);
        bool IsLater(GraphConnectionSnapshot edge) => definitions[byId[edge.SourceNodeId].Kind] is var source &&
            source.OutputPorts?.FirstOrDefault(port => source.GetOutputPortCategory(port.Id) == GraphPortCategory.Parameter) is { } first && edge.SourcePortId is { } port && port != first.Id;
        var later = connections.Where(edge => GraphEnumBranchSchema.TryGetSelector(byId[edge.TargetNodeId].Kind, out _, out _, out _) && IsLater(edge)).ToArray();
        if (later.Length == 0) return (nodes, connections);
        var (all, edges) = (nodes.ToList(), connections.ToList());
        foreach (var edge in later)
        {
            var select = byId[edge.TargetNodeId];
            GraphEnumBranchSchema.TryGetSelector(select.Kind, out var enumType, out var valueType, out _);
            // The node of a value is named as its type, and its wire has no name.
            var (kind, pin) = edge.TargetPortId == "selector" ? (GraphEnumBranchSchema.ValueKind(enumType), "value") : (valueType, null);
            var b = new CameraLoweringBuilder("EnumSelect", select, all, edges);
            var move = b.Named(kind, edge.TargetPortId!, select.Name);
            edges[edges.IndexOf(edge)] = edge with { SourceNodeId = move, SourcePortId = CameraLoweringBuilder.OutputPort(kind) };
            b.Wire(new(edge.SourceNodeId, edge.SourcePortId), move, pin);
        }
        return ([.. all], [.. edges]);
    }
}
