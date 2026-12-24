using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #251 (docs/design/thread-provider.md §6b): the static cost weight written into the package (header flag 128). It is
/// in the unit of the runtime's work estimate (program nodes + live CPU particles), so the effect world can order
/// effects by it on their first frames, before it has measured any. Rate and lifetime are graph-driven, so a CPU
/// system counts its capacity (the most particles it can hold), scaled by the size of its stage graphs. Comments are no work:
/// a graph that is divided into blocks (#358) weighs what it weighed before (its reroutes are lowered already).
/// </summary>
public static class PackageCostWeight
{
    /// <summary>Stage nodes a typical CPU system has: a system with this many or fewer weighs its capacity.</summary>
    public const int StageNodesPerUnit = 8;

    public static ulong Of(GraphSnapshot graph)
    {
        var weight = Walk(graph);
        return weight == 0 ? 1 : weight;
    }

    private static ulong Walk(GraphSnapshot? graph)
    {
        if (graph?.Nodes is null) return 0;
        var weight = 0ul;
        foreach (var node in graph.Nodes)
        {
            if (node is null || node.Kind == GraphNodeKind.Comment) continue;
            weight += 1;
            if (CpuParticleSchema.IsContainer(node.Kind))
            {
                var stageNodes = Count(node.ChildGraph);
                var factor = (ulong)Math.Max(1, (stageNodes + StageNodesPerUnit - 1) / StageNodesPerUnit);
                weight += (ulong)Capacity(node) * factor + (ulong)stageNodes;
                continue;
            }
            weight += Walk(WorkGraph(node));
        }
        return weight;
    }

    // #114: the image nodes of a Procedural Texture or Material run on the GPU per pixel, not as nodes of the program.
    private static GraphSnapshot? WorkGraph(GraphNodeSnapshot node) => ProceduralGraph.IsOwner(node.Kind) ? null : node.ChildGraph;

    // The cards inside a Constraint count, as the nodes of a stage do; the containers around them do not.
    private static int Count(GraphSnapshot? graph) =>
        graph?.Nodes?.Sum(node => node is null || node.Kind == GraphNodeKind.Comment ? 0 : (node.Kind == GraphLayers.ParticleConstraintKind || node.Kind == GraphLayers.ParticleConnectKind ? 0 : 1) + Count(WorkGraph(node))) ?? 0;

    private static int Capacity(GraphNodeSnapshot node)
    {
        var value = CpuParticleCompilation.Parameter(node, "capacity");
        return value.TryGetInt32(out var capacity) ? Math.Clamp(capacity, 1, 1_000_000) : 1;
    }
}
