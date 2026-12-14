using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Dependencies;

/// <summary>One line of a "depends on / depended on by" answer: the edge, the vertex on its other end, and for a
/// channel the effects on its other side (the publishers a read gets, or the readers of a publication).</summary>
public sealed record DependencyRow(DependencyEdge Edge, DependencyVertex Other, IReadOnlyList<DependencyVertex> Through);

/// <summary>#203: the questions the Dependencies window and the MCP tool ask of a <see cref="DependencyGraph"/>.</summary>
public static class DependencyQueries
{
    /// <summary>What <paramref name="key"/> depends on: its own edges; a read also names the effects it gets data from.</summary>
    public static IReadOnlyList<DependencyRow> DependsOn(DependencyGraph graph, string key) => graph.DependsOn(key)
        .Where(edge => edge.Kind != DependencyEdgeKind.Publish)
        .Select(edge => new DependencyRow(edge, graph.Find(edge.To)!, edge.Kind == DependencyEdgeKind.Read ? Publishers(graph, edge) : []))
        .OrderBy(row => row.Edge.Kind).ThenBy(row => row.Other.Key, StringComparer.Ordinal).ToArray();

    /// <summary>Who depends on <paramref name="key"/>: effects that reference it, and for each channel it publishes,
    /// the effects that read it.</summary>
    public static IReadOnlyList<DependencyRow> DependedBy(DependencyGraph graph, string key)
    {
        var rows = graph.DependedBy(key).Where(edge => edge.Kind != DependencyEdgeKind.Publish)
            .Select(edge => new DependencyRow(edge, graph.Find(edge.From)!, [])).ToList();
        foreach (var publish in graph.DependsOn(key).Where(edge => edge.Kind == DependencyEdgeKind.Publish))
            rows.Add(new DependencyRow(publish, graph.Find(publish.To)!, Readers(graph, publish)));
        return rows.OrderBy(row => row.Edge.Kind).ThenBy(row => row.Other.Key, StringComparer.Ordinal).ToArray();
    }

    /// <summary>The effects whose publications a read edge gets (same category, hierarchical tag match).</summary>
    public static IReadOnlyList<DependencyVertex> Publishers(DependencyGraph graph, DependencyEdge read)
    {
        if (graph.Find(read.To) is not { } channel) return [];
        return graph.Publications()
            .Where(item => item.Channel.Category == channel.Category && (!read.ExcludeSelf || item.Edge.From != read.From) &&
                (read.MatchesUntagged ? item.Channel.Tag.Length == 0 : LiberaTag.Matches(item.Channel.Tag, channel.Tag)))
            .Select(item => graph.Find(item.Edge.From)!).DistinctBy(vertex => vertex.Key)
            .OrderBy(vertex => vertex.Key, StringComparer.Ordinal).ToArray();
    }

    /// <summary>The effects that read a publication.</summary>
    public static IReadOnlyList<DependencyVertex> Readers(DependencyGraph graph, DependencyEdge publish)
    {
        if (graph.Find(publish.To) is not { } published) return [];
        return graph.Edges.Where(edge => edge.Kind == DependencyEdgeKind.Read && (!edge.ExcludeSelf || edge.From != publish.From))
            .Where(edge => graph.Find(edge.To) is { } read && read.Category == published.Category &&
                (edge.MatchesUntagged ? published.Tag.Length == 0 : LiberaTag.Matches(published.Tag, read.Tag)))
            .Select(edge => graph.Find(edge.From)!).DistinctBy(vertex => vertex.Key)
            .OrderBy(vertex => vertex.Key, StringComparer.Ordinal).ToArray();
    }
}
