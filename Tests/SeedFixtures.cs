using LiberaFx.Models.Graph;

/// <summary>#416: the same random numbers for an effect played alone and as a child of another one.</summary>
internal static class SeedFixtures
{
    /// <summary>The root and every instance of every Spawnable Group and Effect node, at any depth, have this seed.</summary>
    internal static GraphSnapshot Alike(this GraphSnapshot graph, uint seed = 1) => Below(graph, seed) with { Seed = new(SeedSource.Fixed, seed) };

    private static GraphSnapshot Below(GraphSnapshot graph, uint seed) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is not { } child ? node
            : node with { ChildGraph = node.Kind == GraphNodeKind.SpawnableGroup ? Alike(child, seed) : Below(child, seed) })]
    };
}
