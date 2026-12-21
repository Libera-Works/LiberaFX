using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Project;

/// <summary>Where the nodes of a graph made in code go (#358): <see cref="GraphColumns"/>, and the comments at the right.</summary>
internal static class SnapshotLayout
{
    private const int ColumnGap = 90, RowGap = 30;

    /// <summary>
    /// The graph and the graphs inside it.
    /// </summary>
    public static GraphSnapshot ArrangeAll(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = ArrangeAll(child) } : node).ToArray();
        return graph with { Nodes = Arrange(nodes, graph.Connections) };
    }

    /// <summary>Nodes on top of each other, and wires that go back to the left.</summary>
    public static IEnumerable<string> Problems(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        var cards = all.Where(node => node.Kind != GraphNodeKind.Comment).ToArray();
        var sizes = Sizes(cards, edges);
        for (var i = 0; i < cards.Length; i++)
            for (var j = i + 1; j < cards.Length; j++)
                if (cards[i].X < cards[j].X + sizes[cards[j].Id].Width && cards[j].X < cards[i].X + sizes[cards[i].Id].Width &&
                    cards[i].Y < cards[j].Y + sizes[cards[j].Id].Height && cards[j].Y < cards[i].Y + sizes[cards[i].Id].Height)
                    yield return $"{cards[i].Name} and {cards[j].Name} overlap";
        var byId = cards.ToDictionary(node => node.Id);
        foreach (var edge in edges)
            if (byId.TryGetValue(edge.SourceNodeId, out var source) && byId.TryGetValue(edge.TargetNodeId, out var target) && target.X <= source.X)
                yield return $"{source.Name} to {target.Name} goes back";
    }

    public static IReadOnlyDictionary<Guid, CardSize.Card> Sizes(IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        var inputs = edges.ToLookup(edge => edge.TargetNodeId, edge => edge.TargetPortId ?? "");
        var outputs = edges.ToLookup(edge => edge.SourceNodeId, edge => edge.SourcePortId ?? "");
        return nodes.ToDictionary(node => node.Id, node => CardSize.Of(node, inputs[node.Id].ToHashSet(), outputs[node.Id].ToHashSet()));
    }

    public static GraphNodeSnapshot[] Arrange(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        var nodes = all.Where(node => node.Kind != GraphNodeKind.Comment).ToArray();
        var sizes = Sizes(nodes, edges);
        var places = GraphColumns.Place(
            nodes.Select(node => new GraphColumns.Box(node.Id, sizes[node.Id].Width, sizes[node.Id].Height)).ToArray(),
            edges.Where(edge => sizes.ContainsKey(edge.SourceNodeId) && sizes.ContainsKey(edge.TargetNodeId))
                .Select(edge => new GraphColumns.Wire(edge.SourceNodeId, edge.TargetNodeId,
                    sizes[edge.SourceNodeId].Output(edge.SourcePortId), sizes[edge.TargetNodeId].Input(edge.TargetPortId))).ToArray(),
            ColumnGap, RowGap);
        var right = places.Select(place => place.Value.X + sizes[place.Key].Width).DefaultIfEmpty(0).Max();
        var commentRow = 0;
        return all.Select(node => places.TryGetValue(node.Id, out var place) ? node with { X = Math.Round(place.X), Y = place.Y }
            : node with { X = right + 150, Y = commentRow++ * 240 }).ToArray();
    }
}
