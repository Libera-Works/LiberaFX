using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>The GPU cards of a scope as its package keeps them: what a runtime needs, and not where the cards stand in the graph (#472).</summary>
internal static class PackageGpuContainers
{
    public static IEnumerable<GraphNodeSnapshot> Collect(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (GpuParticleEditorService.IsGpu(node.Kind)) yield return WithoutPlaces(node);
            else if (node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup)
                foreach (var nested in Collect(child)) yield return nested;
        }
    }

    // No runtime reads a place. With them, a card that was only moved would change the exported file.
    private static GraphNodeSnapshot WithoutPlaces(GraphNodeSnapshot node) => node with
    {
        X = 0,
        Y = 0,
        ChildGraph = node.ChildGraph is { } child ? child with { Nodes = [.. child.Nodes.Select(WithoutPlaces)] } : null
    };
}
