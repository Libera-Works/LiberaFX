using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Dependencies;

/// <summary>#201: the nodes that read a shared name: External Points cards whose points channel carries its id.</summary>
public static class SharedPointReaders
{
    public static IEnumerable<DependencyEdge> Of(SharedPointName entry, DependencyGraph graph) =>
        graph.Vertices.Where(vertex => vertex.Kind == DependencyVertexKind.Channel && vertex.Category == DependencyChannelCategory.Points &&
                                       (vertex.Id == entry.Id || vertex.Id == Guid.Empty && vertex.Tag == entry.Name))
            .SelectMany(vertex => graph.DependedBy(vertex.Key))
            .Where(edge => edge.Kind == DependencyEdgeKind.Read);

    /// <summary>The names of the effects that read the entry, by itself or through a group.</summary>
    public static IReadOnlyList<string> Effects(SharedPointName entry, IReadOnlyList<SharedPointName> names, DependencyGraph graph) =>
        SharedPointNames.GroupsOf(names, entry.Id).Prepend(entry).SelectMany(item => Of(item, graph)).Select(edge => edge.From).Distinct()
            .Select(key => graph.Find(key)?.Name ?? key).Order(StringComparer.CurrentCultureIgnoreCase).ToArray();
}
