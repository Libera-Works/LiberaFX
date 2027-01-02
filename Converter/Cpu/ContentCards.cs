using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #648: the card of every line of a content, for the passes: among the instructions of one card what is fixed becomes a number (docs/design/nodes-out-of-the-body.md, section 4.2).
/// The nodes have it only while a package is made, and no package has it. A node that a later step makes from a line has none, so its calculation stays.
/// </summary>
internal static class ContentCards
{
    /// <param name="owners">As <see cref="NodeContent.Expand(GraphSnapshot, IDictionary{Guid, NodeContent.Owner}?)"/> gave them.</param>
    public static GraphSnapshot Mark(GraphSnapshot graph, IReadOnlyDictionary<Guid, NodeContent.Owner> owners)
    {
        Gpu.GpuIr.Calculate = CoreValues.Gpu;
        return Marked(graph, owners);
    }

    private static GraphSnapshot Marked(GraphSnapshot graph, IReadOnlyDictionary<Guid, NodeContent.Owner> owners) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node with
        {
            ContentCard = owners.TryGetValue(node.Id, out var owner) ? owner.Card : node.ContentCard,
            ChildGraph = node.ChildGraph is { } child ? Marked(child, owners) : null
        })]
    };

    public static IReadOnlyDictionary<Guid, string>? Of(GraphSnapshot graph) => graph.Nodes.Any(node => node.ContentCard is not null)
        ? graph.Nodes.Where(node => node.ContentCard is not null).ToDictionary(node => node.Id, node => node.ContentCard!.Value.ToString("N")) : null;
}
