using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Project;

/// <summary>Where the nodes of a graph made in code go (#358): <see cref="GraphColumns"/>, and the comments at the right.</summary>
internal static class SnapshotLayout
{
    private const int ColumnGap = 90, RowGap = 30, FrameHeader = 60, FrameEdge = 30;

    /// <summary>
    /// The graph and the graphs inside it.
    /// </summary>
    public static GraphSnapshot ArrangeAll(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = ArrangeAll(child) } : node).ToArray();
        return graph with { Nodes = Arrange(nodes, graph.Connections, Frames(nodes, graph.Connections)) };
    }

    /// <summary>
    /// The nodes that have a card. Those of a formula are not seen and take no room: their wires are those of the card whose pin has the formula.
    /// </summary>
    private static (IReadOnlyList<GraphNodeSnapshot> Cards, IReadOnlyList<GraphConnectionSnapshot> Wires) Seen(IReadOnlyList<GraphNodeSnapshot> all,
        IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        if (all.All(node => node.ExpressionOwner is null)) return (all, edges);
        var byId = all.ToDictionary(node => node.Id);
        var wires = new List<GraphConnectionSnapshot>();
        foreach (var edge in edges)
        {
            if (byId.TryGetValue(edge.SourceNodeId, out var source) && source.ExpressionOwner is not null) continue;
            var (target, port) = (edge.TargetNodeId, edge.TargetPortId);
            for (var steps = 0; steps < byId.Count && byId.TryGetValue(target, out var node) && node.ExpressionOwner is { } owner; steps++) (target, port) = (owner.NodeId, owner.PortId);
            wires.Add(edge with { TargetNodeId = target, TargetPortId = port });
        }
        return ([.. all.Where(node => node.ExpressionOwner is null)], wires);
    }

    private static GraphNodeSnapshot[] WithUnseen(IReadOnlyList<GraphNodeSnapshot> all, GraphNodeSnapshot[] placed)
    {
        if (placed.Length == all.Count) return placed;
        var places = placed.ToDictionary(node => node.Id);
        return [.. all.Select(node => places.GetValueOrDefault(node.Id, node))];
    }

    /// <summary>Nodes on top of each other, and wires that go back to the left.</summary>
    public static IEnumerable<string> Problems(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        (all, edges) = Seen(all, edges);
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
        var pictures = CardPictures.PictureRow.AtFirst(new(nodes, edges));
        return nodes.ToDictionary(node => node.Id, node => CardSize.Of(node, inputs[node.Id].ToHashSet(), outputs[node.Id].ToHashSet(),
            pictures.TryGetValue(node.Id, out var row) ? row : null));
    }

    /// <summary>The frames of a graph as it stands: each card that lies inside a comment, with that comment.</summary>
    public static IReadOnlyDictionary<Guid, Guid> Frames(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        (all, edges) = Seen(all, edges);
        var sizes = Sizes(all, edges);
        var frames = new Dictionary<Guid, Guid>();
        foreach (var comment in all.Where(node => node.Kind == GraphNodeKind.Comment))
        {
            var (width, height) = (Number(comment, "width", 360), Number(comment, "height", 200));
            foreach (var card in all.Where(node => node.Kind != GraphNodeKind.Comment))
                if (card.X >= comment.X && card.Y >= comment.Y && card.X + sizes[card.Id].Width <= comment.X + width &&
                    card.Y + sizes[card.Id].Height <= comment.Y + height) frames[card.Id] = comment.Id;
        }
        return frames;
    }

    /// <summary>
    /// <paramref name="frames"/>: the comment that frames a card. The cards of a frame are arranged by themselves and the
    /// frame is made to fit; then the frames stand in the order of the nodes, each after the frames whose values it uses (GraphColumns.Read).
    /// </summary>
    public static GraphNodeSnapshot[] Arrange(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges,
        IReadOnlyDictionary<Guid, Guid> frames)
    {
        var (cards, wires) = Seen(all, edges);
        return WithUnseen(all, frames.Count == 0 ? Columns(cards, wires) : Blocks(cards, wires, frames));
    }

    public static GraphNodeSnapshot[] Arrange(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
    {
        var (cards, wires) = Seen(all, edges);
        return WithUnseen(all, Columns(cards, wires));
    }

    private static GraphNodeSnapshot[] Blocks(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges,
        IReadOnlyDictionary<Guid, Guid> frames)
    {
        var sizes = Sizes(all, edges);
        var placed = new Dictionary<Guid, GraphNodeSnapshot>();
        var boxes = new List<GraphColumns.Box>();
        Guid Owner(Guid id) => frames.GetValueOrDefault(id, id);
        foreach (var frame in all.Where(node => frames.Values.Contains(node.Id)))
        {
            var inside = Columns(all.Where(node => Owner(node.Id) == frame.Id && node.Id != frame.Id).ToArray(),
                edges.Where(edge => Owner(edge.SourceNodeId) == frame.Id && Owner(edge.TargetNodeId) == frame.Id).ToArray());
            var top = FrameHeader + (Text(frame, "text") is { Length: > 0 } text ? (text.Count(c => c == '\n') + 1) * 20 + 20 : 0);
            foreach (var card in inside) placed[card.Id] = card with { X = card.X + FrameEdge, Y = card.Y + top };
            // A picture is at the right of the cards (GraphNodeViewModel.CommentPictureWidth).
            var width = Math.Max(420, inside.Max(card => card.X + sizes[card.Id].Width) + 2 * FrameEdge + (Text(frame, "image").Length > 0 ? 330 : 0));
            var height = Math.Max(300, inside.Max(card => card.Y + sizes[card.Id].Height) + top + FrameEdge);
            placed[frame.Id] = frame with { Parameters = [.. (frame.Parameters ?? []).Where(value => value.Id is not ("width" or "height")),
                new("width", "float", JsonSerializer.SerializeToElement(width)), new("height", "float", JsonSerializer.SerializeToElement(height))] };
            boxes.Add(new(frame.Id, width, height));
        }
        foreach (var card in all.Where(node => node.Kind != GraphNodeKind.Comment && !frames.ContainsKey(node.Id)))
            boxes.Add(new(card.Id, sizes[card.Id].Width, sizes[card.Id].Height));

        var named = all.Where(node => node.Kind.Value == "NamedRerouteDeclaration").ToDictionary(node => Text(node, "name"));
        var links = edges.Select(edge => (Source: edge.SourceNodeId, Target: edge.TargetNodeId))
            .Concat(all.Where(node => node.Kind.Value == "NamedRerouteUsage" && named.ContainsKey(Text(node, "name")))
                .Select(node => (Source: named[Text(node, "name")].Id, Target: node.Id)));
        var places = GraphColumns.Read(boxes, links.Select(link => (Owner(link.Source), Owner(link.Target))), 120, 60);
        var right = boxes.Max(box => places[box.Id].X + box.Width);
        var others = 0;
        return all.Select(node => placed.TryGetValue(node.Id, out var card)
            ? places[Owner(node.Id)] is var at && node.Id == Owner(node.Id) ? card with { X = Math.Round(at.X), Y = at.Y }
                : card with { X = Math.Round(card.X + at.X), Y = Math.Round(card.Y + at.Y) }
            : places.TryGetValue(node.Id, out var free) ? node with { X = Math.Round(free.X), Y = free.Y }
            : node with { X = right + 150, Y = others++ * 240 }).ToArray();
    }

    private static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(value => value.Id == id)?.Value is { ValueKind: JsonValueKind.String } text ? text.GetString()! : "";
    private static double Number(GraphNodeSnapshot node, string id, double fallback) =>
        node.Parameters?.FirstOrDefault(value => value.Id == id)?.Value is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : fallback;

    private static GraphNodeSnapshot[] Columns(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> edges)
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
