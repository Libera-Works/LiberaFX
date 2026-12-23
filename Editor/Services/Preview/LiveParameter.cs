using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #436: a parameter value on show while its number is dragged. It is no edit: a connected preview plays it as long as the
/// running effect takes it as a parameter, without a new compile; anything else follows when the drag ends.
/// </summary>
internal sealed record LiveParameter(IReadOnlyList<Guid> GraphPath, Guid NodeId, NodeParameterSnapshot Value)
{
    /// <summary>The graph with the value in it; the same object when the node is not there.</summary>
    internal GraphSnapshot PutInto(GraphSnapshot root) => Put(root, 0);

    private GraphSnapshot Put(GraphSnapshot graph, int depth)
    {
        var id = depth < GraphPath.Count ? GraphPath[depth] : NodeId;
        var nodes = graph.Nodes.ToArray();
        var index = Array.FindIndex(nodes, node => node.Id == id);
        if (index < 0) return graph;
        var node = nodes[index];
        if (depth < GraphPath.Count)
        {
            if (node.ChildGraph is not { } child || Put(child, depth + 1) is var changed && ReferenceEquals(changed, child)) return graph;
            nodes[index] = node with { ChildGraph = changed };
        }
        else
        {
            var parameters = node.Parameters?.ToList() ?? [];
            var at = parameters.FindIndex(parameter => parameter.Id == Value.Id);
            if (at < 0) parameters.Add(Value);
            else parameters[at] = Value;
            nodes[index] = node with { Parameters = parameters };
        }
        return graph with { Nodes = nodes };
    }
}
