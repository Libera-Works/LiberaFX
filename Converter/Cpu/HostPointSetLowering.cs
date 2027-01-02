using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #534: the Point Set nodes of the graphs that the host evaluates: the Effect Graph, the Spawnable Groups and the Emission graphs of
/// CPU and GPU particles. They become the same runtime nodes as in the stages of CPU particles (<see cref="CpuParticleCompilation"/>),
/// which Core evaluates in the program of the scope. Runs before any step keeps the id of a node that such a node replaces. An effect without one stays as it is.
/// </summary>
internal static class HostPointSetLowering
{
    private const string RuntimePrefix = "CpuParticlePointSetRuntime";
    private const double kSourceUnit = 1 << 20; // Core: kLbNodeSeedSourceUnit

    /// <summary>The authored nodes that become runtime nodes. Point Set Count has a node of its own.</summary>
    public static bool IsAuthored(GraphNodeSnapshot node) => node.Kind.Value is PointSetChoices.CardKind or "PointSetSample" or "PointSetRead" or
        "PointSetReadAttribute" or "PointSetInfo" or "PointSetCurveSample";

    public static bool IsRuntime(GraphNodeKind kind) => CpuParticleSchema.Name(kind).StartsWith(RuntimePrefix, StringComparison.Ordinal);

    /// <summary>Whether a scope's own program reads Point Sets, after its Emission graphs and Graph Groups were put into it.</summary>
    public static bool Reads(GraphSnapshot scope) => scope.Nodes.Any(node => IsRuntime(node.Kind));

    /// <summary>Whether a host graph of <paramref name="root"/> names the Point Set, so that the CPU needs its points.</summary>
    public static bool Names(GraphSnapshot root, string name) => HostGraphs(root).Any(graph => graph.Nodes.Any(node => IsAuthored(node) &&
        node.Parameters?.Any(parameter => parameter.Id is "pointSet" or "fitTo" &&
            parameter.Value is { ValueKind: JsonValueKind.String } value && value.GetString()?.Trim() == name) == true));

    /// <summary>The effect with its host graphs lowered, and the table that knows which columns they read.</summary>
    public static (GraphSnapshot Graph, PointSetTable Table) Lower(GraphSnapshot root, PointSetTable table)
    {
        var reading = HostGraphs(root).Where(graph => graph.Nodes.Any(IsAuthored)).ToArray();
        if (reading.Length == 0) return (root, table);
        var columns = new HashSet<string>(table.HostReads, StringComparer.Ordinal);
        foreach (var graph in reading)
            columns.UnionWith(PointSetLibraryColumns.Reads(new(graph.Nodes.Select(node => node with { ChildGraph = null }).ToArray(), graph.Connections)));
        return (Host(root, table, SystemSeedSource.Effect), table with { HostReads = columns });
    }

    private static IEnumerable<GraphSnapshot> HostGraphs(GraphSnapshot graph)
    {
        yield return graph;
        foreach (var node in graph.Nodes)
            foreach (var child in Children(node))
                foreach (var inner in HostGraphs(child)) yield return inner;
    }

    private static bool IsHostGroup(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup;

    private static IEnumerable<GraphSnapshot> Children(GraphNodeSnapshot node) => node.ChildGraph is not { } child ? []
        : IsHostGroup(node) ? [child]
        : ParticleEmission.IsContainer(node.Kind) ? child.Nodes.Where(stage => ParticleEmission.IsStage(stage.Kind)).Select(stage => stage.ChildGraph).OfType<GraphSnapshot>()
        : [];

    private static GraphSnapshot Host(GraphSnapshot graph, PointSetTable table, SystemSeedSource seed)
    {
        // The wires of a Location go through reroutes; the children keep theirs until all reroutes go.
        if (graph.Nodes.Any(IsAuthored))
        {
            foreach (var node in graph.Nodes)
                if (node.Kind.Value == "PointSetSample" && CpuParticleCompilation.ParameterText(node, "domain", "surface") == "uniform")
                    throw NodeAvailability.NodeError($"'{node.Name}': Curve uniform spreads the particles that are born in one step along the curve, and this graph has no particles. Use Curve with an Index from 0 to 1, or move the node to the Spawn stage of a CPU particle.", node.Id, []);
            graph = CpuParticleCompilation.LowerPointSets(RerouteLowering.Lower(graph), table, []);
            // #416: a random pick of an Emission follows the seed of its system, as its Random nodes do (SystemSeedLowering).
            if (seed != SystemSeedSource.Effect)
                graph = graph with { Nodes = graph.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) == RuntimePrefix + "Sample" ? WithSeed(node, seed) : node).ToArray() };
        }
        if (!graph.Nodes.Any(node => Children(node).Any())) return graph;
        return graph with
        {
            Nodes = graph.Nodes.Select(node =>
            {
                if (node.ChildGraph is not { } child) return node;
                if (IsHostGroup(node))
                    // A Graph Group of an Emission belongs to its system; a Spawnable Group is only in the graph of a scope.
                    return node with { ChildGraph = Host(child, table, seed) };
                if (!ParticleEmission.IsContainer(node.Kind)) return node;
                var source = SystemSeedSetting.Of(node);
                return node with
                {
                    ChildGraph = child with
                    {
                        Nodes = child.Nodes.Select(stage => ParticleEmission.IsStage(stage.Kind) && stage.ChildGraph is { } emission
                            ? stage with { ChildGraph = Host(emission, table, source) } : stage).ToArray()
                    }
                };
            }).ToArray()
        };
    }

    private static GraphNodeSnapshot WithSeed(GraphNodeSnapshot node, SystemSeedSource seed) => node with
    {
        Parameters = node.Parameters!.Select(parameter => parameter.Id != "stream" ? parameter
            : parameter with { Value = JsonSerializer.SerializeToElement(parameter.Value.GetDouble() + (int)seed * kSourceUnit) }).ToArray()
    };
}
