using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>#416 (docs/design/game-seed.md §3): a particle system that does not follow its effect's seed, as the package lists it.</summary>
public sealed record PackageSystemSeed(Guid SystemId, SystemSeedSource Source);

/// <summary>
/// Reads "Random from" of the CPU and GPU Particles of a document, and gives it to the Random nodes of their Emission: those run in
/// the program of the Effect Graph, so each carries its system's choice in its Node Seed input (Core: kLbNodeSeedSourceUnit).
/// Runs before the Emission graphs are taken apart. An effect without such a system stays as it is.
/// </summary>
public static class SystemSeedLowering
{
    private const double kSourceUnit = 1 << 20;
    private const string kNodeSeed = "nodeSeed";

    public static GraphSnapshot Lower(GraphSnapshot graph, out IReadOnlyList<PackageSystemSeed> systems)
    {
        var found = new List<PackageSystemSeed>();
        var lowered = Lower(graph, found);
        systems = Sorted(found);
        return lowered;
    }

    /// <summary>The order in which the package lists them: that of the id's bytes in it.</summary>
    public static IReadOnlyList<PackageSystemSeed> Sorted(IEnumerable<PackageSystemSeed> systems) =>
        systems.Distinct().OrderBy(system => Convert.ToHexString(system.SystemId.ToByteArray(bigEndian: true)), StringComparer.Ordinal).ToArray();

    private static GraphSnapshot Lower(GraphSnapshot graph, List<PackageSystemSeed> found)
    {
        List<GraphNodeSnapshot>? nodes = null;
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var node = graph.Nodes[index];
            if (node.ChildGraph is not { } child) continue;
            GraphSnapshot changed;
            if (ParticleEmission.IsContainer(node.Kind))
            {
                var source = SystemSeedSetting.Of(node);
                if (source == SystemSeedSource.Effect) continue;
                found.Add(new(node.Id, source));
                changed = child with
                {
                    Nodes = child.Nodes.Select(stage => ParticleEmission.IsStage(stage.Kind) && stage.ChildGraph is { } emission
                        ? stage with { ChildGraph = MarkRandoms(emission, source) } : stage).ToArray()
                };
            }
            else changed = Lower(child, found);
            if (ReferenceEquals(changed, child)) continue;
            (nodes ??= graph.Nodes.ToList())[index] = node with { ChildGraph = changed };
        }
        return nodes is null ? graph : graph with { Nodes = nodes };
    }

    private static GraphSnapshot MarkRandoms(GraphSnapshot graph, SystemSeedSource source)
    {
        var mark = (int)source * kSourceUnit;
        var nodes = new List<GraphNodeSnapshot>();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            var current = node.ChildGraph is { } child ? node with { ChildGraph = MarkRandoms(child, source) } : node;
            if (ParticleRandomLowering.IsRandom(node.Kind))
            {
                var wire = edges.FindIndex(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == kNodeSeed);
                if (wire >= 0)
                {
                    var sum = ParticleEmission.Node("Add", ParticleEmission.DerivedId(node.Id, "seedSource"), node.X - 120, node.Y, ("b", mark));
                    nodes.Add(sum);
                    edges[wire] = edges[wire] with { TargetNodeId = sum.Id, TargetPortId = "a" };
                    edges.Add(new(sum.Id, node.Id, kNodeSeed));
                }
                else
                {
                    var typed = node.Parameters?.FirstOrDefault(parameter => parameter.Id == kNodeSeed)?.Value.GetDouble() ?? 0;
                    current = current with
                    {
                        Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != kNodeSeed),
                            new NodeParameterSnapshot(kNodeSeed, "float", JsonSerializer.SerializeToElement(typed + mark))]
                    };
                }
            }
            nodes.Add(current);
        }
        return graph with { Nodes = nodes, Connections = edges };
    }
}
