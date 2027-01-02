using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #172: Random nodes that need no wiring. Before compiling, a Random node (Random Scalar, Random Integer, Random
/// Vector3, Random Unit Sphere, Random In Sphere) whose <b>Seed</b> pin is not connected is completed:
/// <list type="bullet">
/// <item>In a CPU Particle's Spawn or Update stage its Seed becomes the particle's Seed (Particle Stage Input → Seed),
/// and in a Render Graph the same range from Render Particle → Seed (floor(Seed × 2^24)), so every particle gets its own value. The
/// Seed value typed on the node is not used there; the node shows "Particle Seed" instead.</item>
/// <item>Everywhere, a Sample Index left at 0 and not connected becomes a whole number derived from the node's id
/// (<see cref="AutomaticSampleIndex"/>), so two Random nodes in one graph give unrelated values. The id is saved
/// with the document, so the number, and the result, stay the same across saves, loads and machines. The copy in an
/// Effect node keeps the number that the effect has alone (EffectNodeAssets.ToTemplate, #506).</item>
/// </list>
/// A Random node whose Seed is connected is compiled exactly as authored: Seed and Sample Index are what it is given.
/// To share one value between two nodes (for example Spawn and Update), connect the same Seed and type the same
/// non-zero Sample Index on both.
/// </summary>
public static class ParticleRandomLowering
{
    public static readonly IReadOnlySet<string> Kinds = new HashSet<string>(StringComparer.Ordinal)
    {
        "RandomFloat", "RandomInt", "RandomVector3", "RandomUnitSphere", "RandomInSphere"
    };

    /// <summary>The automatic Sample Index range: above the small numbers authors type, exact in 32-bit floats.</summary>
    public const uint kAutomaticSampleIndexFirst = 1u << 16;
    public const uint kAutomaticSampleIndexEnd = 1u << 24;

    public static bool IsRandom(GraphNodeKind kind) => Kinds.Contains(kind.Value);

    /// <summary>Whether a Random node at <paramref name="place"/> takes the particle's seed when its Seed is unconnected.</summary>
    public static bool UsesParticleSeed(NodePlace place) => place is NodePlace.CpuSpawn or NodePlace.CpuUpdate or NodePlace.CpuRender or NodePlace.GpuRender or NodePlace.CustomTopology ||
        NodePlaces.IsGpuStage(place);

    /// <summary>Whether it takes any seed there: the particle's, or in the preview's Motion graph (#187) the copy's.</summary>
    public static bool HasAutomaticSeed(NodePlace place) => UsesParticleSeed(place) || place == NodePlace.PreviewMotion;

    /// <summary>The Sample Index an unconnected, zero Sample Index of node <paramref name="id"/> stands for.</summary>
    public static uint AutomaticSampleIndex(Guid id)
    {
        // FNV-1a over the id's 16 bytes: stable across runs and platforms.
        var hash = 2166136261u;
        foreach (var value in id.ToByteArray())
        {
            hash = unchecked((hash ^ value) * 16777619u);
        }
        return kAutomaticSampleIndexFirst + hash % (kAutomaticSampleIndexEnd - kAutomaticSampleIndexFirst);
    }

    /// <summary>Whether the Sample Index of <paramref name="node"/> comes from its id: nothing is typed or wired, and its Seed has no wire.</summary>
    public static bool HasAutomaticSampleIndex(GraphSnapshot graph, GraphNodeSnapshot node) => IsRandom(node.Kind) && SampleIndex(node) == 0 &&
        !graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId is "seed" or "sampleIndex");

    /// <summary>
    /// Completes the Random nodes of <paramref name="graph"/> (this level only; flatten groups first) for a graph
    /// at <paramref name="place"/>.
    /// </summary>
    public static GraphSnapshot Lower(GraphSnapshot graph, NodePlace place)
    {
        // #416: where a source of its own works, a lowering before this one has taken it away.
        if (graph.Nodes.FirstOrDefault(node => IsRandom(node.Kind) && SystemSeedSetting.OfRandom(node) != SystemSeedSource.Effect) is { } chose)
            throw NodeAvailability.NodeError($"'{chose.Name}': Random from works in the Effect Graph, a Spawnable Group, an Emission, a Field graph, and the Spawn and Update of a Particle. " +
                "Make the number there and pass it on as an attribute of the particle.", chose.Id, []);
        var randoms = graph.Nodes.Where(node => IsRandom(node.Kind) &&
            !graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "seed")).ToArray();
        if (randoms.Length == 0) return graph;
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        (Guid NodeId, string? PortId)? seedSource = HasAutomaticSeed(place) ? AddSeedSource(nodes, edges, place, randoms[0]) : null;
        foreach (var random in randoms)
        {
            if (seedSource is { } source)
            {
                edges.Add(new GraphConnectionSnapshot(source.NodeId, random.Id, "seed", source.PortId));
            }
            if (HasAutomaticSampleIndex(graph, random))
            {
                var index = nodes.FindIndex(node => node.Id == random.Id);
                nodes[index] = WithSampleIndex(random, AutomaticSampleIndex(random.Id));
            }
        }
        return graph with { Nodes = nodes, Connections = edges };
    }

    /// <summary>
    /// The Sample Index rule for graphs outside particles (Effect Graph, Emission and the others): an unconnected,
    /// zero Sample Index of a Random node with an unconnected Seed becomes the node's automatic index. Recurses into
    /// child graphs; particle stages and Render Graphs get <see cref="Lower(GraphSnapshot, NodePlace)"/> first, which
    /// connects their Seed, so this leaves them alone.
    /// </summary>
    public static GraphSnapshot LowerSampleIndices(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        var lowered = Lower(graph, NodePlace.Effect);
        return lowered with
        {
            Nodes = lowered.Nodes.Select(node => node.ChildGraph is { } child
                ? node with { ChildGraph = LowerSampleIndices(child) }
                : node).ToArray()
        };
    }

    // The stage reads Particle Stage Input → Seed (a whole number below 2^24). A Render Graph reads Render Particle →
    // Seed (0..1) and scales it to the same range: floor(Seed × 2^24).
    private static (Guid NodeId, string? PortId) AddSeedSource(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges,
        NodePlace place, GraphNodeSnapshot near)
    {
        GraphNodeSnapshot Add(string kind, Guid id, double dx, IReadOnlyList<NodeParameterSnapshot>? parameters = null)
        {
            var definition = GraphNodeDefinition.All.FirstOrDefault(item => item.Kind.Value == kind)
                ?? throw new InvalidDataException($"The node definition '{kind}' is missing.");
            var node = new GraphNodeSnapshot(id, definition.Kind, "Particle Seed", near.X - dx, near.Y,
                definition.PortType, definition.PortCategory, Parameters: parameters);
            nodes.Add(node);
            return node;
        }
        var reader = Derived(near.Id, 1);
        if (NodePlaces.IsCpuStage(place) || NodePlaces.IsGpuStage(place))
        {
            Add("CpuParticleAttributesInput", reader, 200);
            return (reader, "seed");
        }
        if (place == NodePlace.PreviewMotion)
        {
            Add(PreviewMotionGraph.CopyKind, reader, 200);
            return (reader, "seed");
        }
        Add(RenderGraphSchema.ParticleKind, reader, 360);
        var scale = Add("Multiply", Derived(near.Id, 2), 240, [Number("b", kRenderSeedScale)]);
        var floor = Add("Floor", Derived(near.Id, 3), 120, [Number("b", 1)]);
        edges.Add(new GraphConnectionSnapshot(reader, scale.Id, "a", "seed"));
        edges.Add(new GraphConnectionSnapshot(scale.Id, floor.Id, "a"));
        return (floor.Id, "value");
    }

    /// <summary>Render Particle Seed (0..1) times this is a whole Random Seed.</summary>
    public const double kRenderSeedScale = 1 << 24;

    private static NodeParameterSnapshot Number(string id, double value) =>
        new(id, "float", JsonSerializer.SerializeToElement(value));

    private static double SampleIndex(GraphNodeSnapshot node)
    {
        var value = node.Parameters?.FirstOrDefault(item => item.Id == "sampleIndex")?.Value;
        return value is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : 0;
    }

    internal static GraphNodeSnapshot WithSampleIndex(GraphNodeSnapshot node, uint value)
    {
        var parameters = (node.Parameters ?? []).Where(item => item.Id != "sampleIndex").ToList();
        parameters.Add(Number("sampleIndex", value));
        return node with { Parameters = parameters };
    }

    // Stable ids for the added nodes, so the compiled package is the same each time.
    private static Guid Derived(Guid id, int role)
    {
        var bytes = id.ToByteArray();
        for (var i = 0; i < bytes.Length; i++) bytes[i] ^= (byte)(0x5A + i * 7 + role);
        return new Guid(bytes);
    }

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => IsRandom(node.Kind) || node.ChildGraph is { } child && Contains(child));
}
