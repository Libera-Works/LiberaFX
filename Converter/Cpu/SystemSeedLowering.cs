using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>#416 (docs/design/game-seed.md §3): a particle system that does not follow its effect's seed, as the package lists it.</summary>
public sealed record PackageSystemSeed(Guid SystemId, SystemSeedSource Source);

/// <summary>#416: a Spawnable Group or Effect node that does not follow the effect: the same number for all its instances (Fixed), or
/// another one at every play.</summary>
public sealed record PackageGroupSeed(SystemSeedSource Source, uint Number = 0)
{
    /// <summary>Null when the group follows.</summary>
    public static PackageGroupSeed? Of(GraphNodeSnapshot group) => SystemSeedSetting.Of(group) switch
    {
        SystemSeedSource.Effect => null,
        SystemSeedSource.Fixed when CameraLoweringBuilder.Number(group, "seed") is var number => number is >= 0 and <= uint.MaxValue && Math.Truncate(number) == number
            ? new(SystemSeedSource.Fixed, (uint)number) : throw new InvalidDataException($"The seed of '{group.Name}' must be a whole number from 0 to {uint.MaxValue}."),
        var source => new(source)
    };
}

/// <summary>
/// Reads "Random from" of the CPU and GPU Particles of a document, and gives it to the Random nodes of their Emission: those run in
/// the program of the Effect Graph, so each carries its system's choice in its Node Seed input (Core: kLbNodeSeedSourceUnit). A Random
/// node there, in the Effect Graph or in a Spawnable Group can have a choice of its own, which counts first.
/// Runs before the Emission graphs are taken apart, and after <see cref="RandomSeedLowering"/>, which has those of the stages.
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

    /// <summary>What a play has to draw for the parts of the document, those that a quality tier switches off included.</summary>
    public static (bool Shared, bool TrulyRandom) Draws(GraphSnapshot graph)
    {
        var (shared, trulyRandom) = (false, false);
        foreach (var node in graph.Nodes)
        {
            var source = ParticleRandomLowering.IsRandom(node.Kind) ? SystemSeedSetting.OfRandom(node)
                : node.Kind == GraphNodeKind.SpawnableGroup || ParticleEmission.IsContainer(node.Kind) ? SystemSeedSetting.Of(node) : SystemSeedSource.Effect;
            var inside = node.ChildGraph is { } child ? Draws(child) : default;
            shared |= source == SystemSeedSource.Shared || inside.Shared;
            trulyRandom |= source == SystemSeedSource.TrulyRandom || inside.TrulyRandom;
        }
        return (shared, trulyRandom);
    }

    private static GraphSnapshot Lower(GraphSnapshot graph, List<PackageSystemSeed> found)
    {
        graph = MarkRandoms(graph, SystemSeedSource.Effect);
        List<GraphNodeSnapshot>? nodes = null;
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var node = graph.Nodes[index];
            if (node.ChildGraph is not { } child) continue;
            GraphSnapshot changed;
            if (ParticleEmission.IsContainer(node.Kind))
            {
                var source = SystemSeedSetting.Of(node);
                if (source != SystemSeedSource.Effect) found.Add(new(node.Id, source));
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

    private static bool Marks(GraphSnapshot graph, SystemSeedSource source) => graph.Nodes.Any(node =>
        ParticleRandomLowering.IsRandom(node.Kind) && (source != SystemSeedSource.Effect || SystemSeedSetting.OfRandom(node) != SystemSeedSource.Effect) ||
        node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child && Marks(child, source));

    /// <summary>A Random node whose Node Seed says whose seed it starts from, in place of its parameter.</summary>
    internal static GraphNodeSnapshot Unset(GraphNodeSnapshot random) => random with
    {
        Parameters = random.Parameters?.Where(parameter => parameter.Id != SystemSeedSetting.ParameterId).ToArray()
    };

    /// <summary>The Node Seed of a Random node of a host graph that starts from this source, before its own number is added.</summary>
    internal static double Mark(SystemSeedSource source) => (int)source * kSourceUnit;

    private static GraphSnapshot MarkRandoms(GraphSnapshot graph, SystemSeedSource above)
    {
        if (!Marks(graph, above)) return graph;
        var nodes = new List<GraphNodeSnapshot>();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            var current = node is { ChildGraph: { } child } && node.Kind == GraphNodeKind.GraphGroup ? node with { ChildGraph = MarkRandoms(child, above) } : node;
            var source = !ParticleRandomLowering.IsRandom(node.Kind) ? SystemSeedSource.Effect
                : SystemSeedSetting.OfRandom(node) is var own && own != SystemSeedSource.Effect ? own : above;
            if (source != SystemSeedSource.Effect)
            {
                var mark = Mark(source);
                current = Unset(current);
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
                        Parameters = [.. (current.Parameters ?? []).Where(parameter => parameter.Id != kNodeSeed),
                            new NodeParameterSnapshot(kNodeSeed, "float", JsonSerializer.SerializeToElement(typed + mark))]
                    };
                }
            }
            nodes.Add(current);
        }
        return graph with { Nodes = nodes, Connections = edges };
    }
}
