using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Services.Samples;

/// <summary>Where the nodes of a graph made in code go (#358): <see cref="GraphColumns"/>, and the comments at the right.</summary>
internal static class SampleLayout
{
    // As wide as the widest sample node (a CPU Particle card with a long renderer pin), so columns never overlap.
    private const int NodeWidth = 300, ColumnGap = 100, RowGap = 40;

    /// <summary>
    /// The graph and the graphs inside it. The inside of a module belongs to the module and keeps its places.
    /// </summary>
    public static GraphSnapshot ArrangeAll(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.Select(node => node is { ChildGraph: { } child, GroupAsset: null } ? node with { ChildGraph = ArrangeAll(child) } : node).ToArray();
        return graph with { Nodes = Arrange(nodes, graph.Connections) };
    }

    /// <summary>Nodes on top of each other, and wires that go back to the left.</summary>
    public static IEnumerable<string> Problems(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        var cards = all.Where(node => node.Kind != GraphNodeKind.Comment).ToArray();
        for (var i = 0; i < cards.Length; i++)
            for (var j = i + 1; j < cards.Length; j++)
                if (Math.Abs(cards[i].X - cards[j].X) < 200 && Math.Abs(cards[i].Y - cards[j].Y) < 84)
                    yield return $"{cards[i].Name} and {cards[j].Name} overlap";
        var byId = cards.ToDictionary(node => node.Id);
        foreach (var edge in edges)
            if (byId.TryGetValue(edge.SourceNodeId, out var source) && byId.TryGetValue(edge.TargetNodeId, out var target) && target.X <= source.X)
                yield return $"{source.Name} to {target.Name} goes back";
    }

    public static GraphNodeSnapshot[] Arrange(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        var nodes = all.Where(node => node.Kind != GraphNodeKind.Comment).ToArray();
        var ports = nodes.ToDictionary(node => node.Id, Ports);
        var places = GraphColumns.Place(
            nodes.Select(node => new GraphColumns.Box(node.Id, NodeWidth, 84 + 24 * Math.Max(ports[node.Id].Inputs.Length, ports[node.Id].Outputs.Length))).ToArray(),
            edges.Where(edge => ports.ContainsKey(edge.SourceNodeId) && ports.ContainsKey(edge.TargetNodeId))
                .Select(edge => new GraphColumns.Wire(edge.SourceNodeId, edge.TargetNodeId,
                    PinHeight(ports[edge.SourceNodeId].Outputs, edge.SourcePortId), PinHeight(ports[edge.TargetNodeId].Inputs, edge.TargetPortId))).ToArray(),
            ColumnGap, RowGap);
        var right = places.Count > 0 ? places.Values.Max(place => place.X) + NodeWidth + ColumnGap : 0;
        var commentRow = 0;
        return all.Select(node => places.TryGetValue(node.Id, out var place) ? node with { X = place.X, Y = place.Y }
            : node with { X = right + 60, Y = commentRow++ * 240 }).ToArray();
    }

    private static (string[] Inputs, string[] Outputs) Ports(GraphNodeSnapshot node)
    {
        var definition = GraphNodeDefinition.Find(node.Kind);
        return (definition?.InputPorts?.Select(port => port.Id).ToArray() ?? [], definition?.OutputPorts?.Select(port => port.Id).ToArray() ?? []);
    }

    private static double PinHeight(string[] ports, string? id) => 60 + 24 * Math.Max(0, Array.IndexOf(ports, id));
}
