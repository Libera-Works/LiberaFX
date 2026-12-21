using Avalonia;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Project;

public sealed record GraphLayoutMove(Guid NodeId, double OldX, double OldY, double X, double Y,
    double Width, double Height, bool Fixed)
{
    public double DeltaX => X - OldX;
    public double DeltaY => Y - OldY;
}

public sealed record GraphLayoutPreview(Guid PreviewId, string Mode, IReadOnlyList<GraphLayoutMove> Moves,
    IReadOnlyList<string> Warnings);

public static class GraphFlowLayout
{
    private const double HorizontalGap = 180;
    private const double VerticalGap = 56;
    public const int MaximumNodes = 256;

    public static GraphLayoutMode ParseMode(string mode) => mode switch
    {
        "manual" => GraphLayoutMode.Manual,
        "flow" => GraphLayoutMode.Flow,
        "compact" => GraphLayoutMode.Compact,
        _ => throw new ArgumentException("Layout must be manual, flow or compact.")
    };

    internal static Rect Bounds(GraphNodeViewModel node)
    {
        // Off-screen/new nodes may not have been measured by a view yet.
        var estimate = node.IsComment ? node.CommentHeight :
            84 + 24 * Math.Max(node.InputPorts.Count, node.OutputPorts.Count) +
            (node.IsLifecycleNode ? 64 : 0) + (node.IsSequence ? 100 : 0) +
            (node.IsPreviewSignal ? 40 : 0) +
            (node.IsDetailsExpanded ? 28 * node.InlineParameters.Count + 16 : 0) +
            (node.IsInlineExpanded ? node.InlineHeight + 28 : 0);
        return new Rect(node.X, node.Y, node.RenderedWidth, Math.Max(estimate, node.RenderedHeight));
    }

    internal static IReadOnlyList<GraphLayoutMove> Arrange(
        IReadOnlyList<GraphNodeViewModel> nodes, IReadOnlyList<GraphConnectionSnapshot> edges,
        IReadOnlyList<GraphNodeViewModel> obstacles, IReadOnlySet<Guid> fixedIds,
        GraphLayoutMode mode, Point origin)
    {
        if (nodes.Count is 0 or > MaximumNodes)
            throw new ArgumentException($"Select between 1 and {MaximumNodes} nodes.");
        if (mode is not (GraphLayoutMode.Flow or GraphLayoutMode.Compact) ||
            !double.IsFinite(origin.X) || !double.IsFinite(origin.Y))
            throw new ArgumentException("A finite origin and flow or compact layout are required.");
        var order = nodes.Select((node, index) => (node.Id, index)).ToDictionary(item => item.Id, item => item.index);
        var byId = nodes.ToDictionary(node => node.Id);
        var bounds = nodes.ToDictionary(node => node.Id, Bounds);
        // A comment with cards inside is a frame (#358): the frame and its cards move as one, and the cards keep their places in it.
        var frames = new Dictionary<Guid, Guid>();
        foreach (var comment in nodes.Where(node => node.IsComment))
            foreach (var card in nodes.Where(node => !node.IsComment && bounds[comment.Id].Contains(bounds[node.Id])))
                frames.TryAdd(card.Id, comment.Id);
        if (frames.Count > 0 && mode == GraphLayoutMode.Flow && !nodes.Any(node => fixedIds.Contains(node.Id)))
            return ArrangeFrames(nodes, edges, obstacles, origin, bounds, frames);
        var fixedNodes = nodes.Where(node => fixedIds.Contains(node.Id) || node.IsComment || frames.ContainsKey(node.Id)).Select(node => node.Id).ToHashSet();
        var incoming = nodes.ToDictionary(node => node.Id, _ => new List<GraphConnectionSnapshot>());
        var outgoing = nodes.ToDictionary(node => node.Id, _ => new List<GraphConnectionSnapshot>());
        foreach (var edge in edges.Where(edge => byId.ContainsKey(edge.SourceNodeId) && byId.ContainsKey(edge.TargetNodeId)))
        {
            incoming[edge.TargetNodeId].Add(edge);
            outgoing[edge.SourceNodeId].Add(edge);
        }
        // The same columns as in the sample graphs (#358): a node stands just before the first node that uses it.
        var columns = GraphColumns.Place(
            nodes.Where(node => !node.IsComment).Select(node => new GraphColumns.Box(node.Id, bounds[node.Id].Width, bounds[node.Id].Height)).ToArray(),
            outgoing.Values.SelectMany(list => list).Select(edge => new GraphColumns.Wire(edge.SourceNodeId, edge.TargetNodeId,
                byId[edge.SourceNodeId].OutputAnchor(edge.SourcePortId).Y,
                byId[edge.TargetNodeId].InputAnchor(edge.TargetPortId).Y)).ToArray(),
            HorizontalGap, VerticalGap);
        // Fixed nodes keep their places, so the others follow them and not the free arrangement.
        var free = !nodes.Any(node => !node.IsComment && fixedNodes.Contains(node.Id));
        var placed = fixedNodes.ToDictionary(id => id, id => bounds[id]);
        var blockers = obstacles.Select(node => (Node: node, Bounds: Bounds(node))).ToArray();
        double DesiredY(GraphNodeViewModel node) => free && columns.TryGetValue(node.Id, out var own) ? origin.Y + own.Y : incoming[node.Id]
            .Where(edge => placed.ContainsKey(edge.SourceNodeId))
            .Select(edge => placed[edge.SourceNodeId].Y +
                byId[edge.SourceNodeId].OutputAnchor(edge.SourcePortId).Y - node.InputAnchor(edge.TargetPortId).Y)
            .DefaultIfEmpty(origin.Y).Average();
        Rect AvoidObstacles(GraphNodeViewModel node, double x, double y)
        {
            var size = bounds[node.Id].Size;
            var candidate = new Rect(new Point(x, y), size);
            while (true)
            {
                var hits = placed.Where(item => !byId[item.Key].IsComment ||
                        !bounds[item.Key].Contains(bounds[node.Id])).Select(item => item.Value)
                    .Concat(blockers.Where(item =>
                    !item.Node.IsComment || !item.Bounds.Contains(bounds[node.Id])).Select(item => item.Bounds))
                    .Where(box => box.Inflate(VerticalGap / 2).Intersects(candidate)).ToArray();
                if (hits.Length == 0) break;
                var nextY = hits.Max(box => box.Bottom) + VerticalGap;
                if (nextY <= candidate.Y) throw new ArgumentException("Coordinates are too large for safe layout.");
                candidate = new Rect(x, nextY, size.Width, size.Height);
                if (!double.IsFinite(candidate.Bottom)) throw new ArgumentException("Layout exceeds finite coordinates.");
            }
            return candidate;
        }
        var columnX = origin.X;
        var compactTop = origin.Y;
        var compactRowBottom = compactTop;
        var compactColumn = 0;
        foreach (var layer in nodes.GroupBy(node => mode == GraphLayoutMode.Flow && columns.TryGetValue(node.Id, out var place) ? place.X : 0).OrderBy(group => group.Key))
        {
            foreach (var node in layer
                         .OrderBy(node => mode == GraphLayoutMode.Flow && !free
                             ? (node.Definition.PortCategory == GraphPortCategory.Signal || node.IsLifecycleNode ? 0 : 1)
                             : 0)
                         .ThenBy(node => mode == GraphLayoutMode.Flow ? DesiredY(node) : order[node.Id])
                         .ThenBy(node => order[node.Id]).ToArray())
            {
                if (fixedNodes.Contains(node.Id)) continue;
                var x = columnX;
                var y = Math.Max(origin.Y, DesiredY(node));
                if (mode == GraphLayoutMode.Compact)
                {
                    if (compactColumn == 4)
                    {
                        compactColumn = 0;
                        columnX = origin.X;
                        compactTop = compactRowBottom + VerticalGap;
                    }
                    x = columnX;
                    y = compactTop;
                }
                else
                    x = incoming[node.Id].Where(edge => placed.ContainsKey(edge.SourceNodeId))
                        .Select(edge => placed[edge.SourceNodeId].Right + HorizontalGap).Append(x).Max();
                var box = AvoidObstacles(node, x, y);
                if (!double.IsFinite(box.Right) || !double.IsFinite(box.Bottom))
                    throw new ArgumentException("Layout exceeds finite coordinates.");
                placed[node.Id] = box;
                if (mode == GraphLayoutMode.Compact)
                {
                    compactColumn++;
                    columnX = box.Right + HorizontalGap;
                    compactRowBottom = Math.Max(compactRowBottom, box.Bottom);
                }
            }
            if (mode == GraphLayoutMode.Flow)
                columnX = layer.Select(node => placed[node.Id].Right).DefaultIfEmpty(columnX).Max() + HorizontalGap;
        }
        return nodes.Select(node => new GraphLayoutMove(node.Id, node.X, node.Y, placed[node.Id].X, placed[node.Id].Y,
            bounds[node.Id].Width, bounds[node.Id].Height, fixedNodes.Contains(node.Id))).ToArray();
    }

    // Two frames may use values of each other, which no order from left to right can show: the later wires give way.
    private static GraphColumns.Wire[] Forward(IEnumerable<GraphColumns.Wire> wires)
    {
        var next = new Dictionary<Guid, HashSet<Guid>>();
        bool Reaches(Guid from, Guid to) => from == to || next.TryGetValue(from, out var targets) && targets.Any(target => Reaches(target, to));
        return [.. wires.Where(wire =>
        {
            if (next.TryGetValue(wire.Source, out var known) && known.Contains(wire.Target)) return true;
            if (Reaches(wire.Target, wire.Source)) return false;
            if (!next.TryAdd(wire.Source, [wire.Target])) next[wire.Source].Add(wire.Target);
            return true;
        })];
    }

    private static GraphLayoutMove[] ArrangeFrames(IReadOnlyList<GraphNodeViewModel> nodes, IReadOnlyList<GraphConnectionSnapshot> edges,
        IReadOnlyList<GraphNodeViewModel> obstacles, Point origin, Dictionary<Guid, Rect> bounds, Dictionary<Guid, Guid> frames)
    {
        Guid Owner(Guid id) => frames.GetValueOrDefault(id, id);
        var byId = nodes.ToDictionary(node => node.Id);
        // Frames are linked by wires and by the names of their reroutes.
        var declared = nodes.Where(node => node.IsNamedRerouteDeclaration).ToLookup(node => node.DisplayName);
        var wires = edges.Where(edge => byId.ContainsKey(edge.SourceNodeId) && byId.ContainsKey(edge.TargetNodeId))
            .Select(edge => (Source: edge.SourceNodeId, Target: edge.TargetNodeId, From: byId[edge.SourceNodeId].OutputAnchor(edge.SourcePortId).Y,
                To: byId[edge.TargetNodeId].InputAnchor(edge.TargetPortId).Y))
            .Concat(nodes.Where(node => node.IsNamedRerouteUsage && declared[node.DisplayName].Any())
                .Select(node => (Source: declared[node.DisplayName].First().Id, Target: node.Id, From: 0d, To: 0d)))
            .Where(wire => Owner(wire.Source) != Owner(wire.Target))
            .Select(wire => new GraphColumns.Wire(Owner(wire.Source), Owner(wire.Target),
                bounds[wire.Source].Y - bounds[Owner(wire.Source)].Y + wire.From, bounds[wire.Target].Y - bounds[Owner(wire.Target)].Y + wire.To)).ToArray();
        var units = nodes.Where(node => node.IsComment ? frames.ContainsValue(node.Id) : !frames.ContainsKey(node.Id)).ToArray();
        var places = GraphColumns.Place(units.Select(node => new GraphColumns.Box(node.Id, bounds[node.Id].Width, bounds[node.Id].Height)).ToArray(),
            Forward(wires), HorizontalGap, VerticalGap);
        var blockers = obstacles.Concat(nodes.Where(node => node.IsComment && !frames.ContainsValue(node.Id))).Select(Bounds).ToArray();
        var down = 0d;
        while (blockers.Where(box => units.Any(node => box.Inflate(VerticalGap / 2).Intersects(new Rect(origin.X + places[node.Id].X,
                   origin.Y + places[node.Id].Y + down, bounds[node.Id].Width, bounds[node.Id].Height)))).ToArray() is { Length: > 0 } hits)
        {
            var next = hits.Max(box => box.Bottom) + VerticalGap - origin.Y;
            if (next <= down || !double.IsFinite(next)) throw new ArgumentException("Coordinates are too large for safe layout.");
            down = next;
        }
        return nodes.Select(node =>
        {
            var (box, unit) = (bounds[node.Id], bounds[Owner(node.Id)]);
            var moves = places.TryGetValue(Owner(node.Id), out var place);
            return new GraphLayoutMove(node.Id, node.X, node.Y, moves ? origin.X + place.X + box.X - unit.X : node.X,
                moves ? origin.Y + place.Y + down + box.Y - unit.Y : node.Y, box.Width, box.Height, !moves);
        }).ToArray();
    }
}
