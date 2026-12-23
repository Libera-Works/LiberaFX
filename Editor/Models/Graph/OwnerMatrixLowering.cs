using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Owner Matrix may be placed any number of times in the effect graph, in Graph Groups and in Spawnable Groups.
/// The runtime has one Owner Matrix port at the root, so compilation keeps a single root node and routes it into
/// every scope that reads it: a Graph Group gets a Group Input (Matrix), a Spawnable Group gets a Live
/// Spawn Input (Matrix), so a spawned instance always sees the owner's current transform.
/// Inside particle systems, Direct Draws, renderers and layers it is rejected.
/// </summary>
public static class OwnerMatrixLowering
{
    public const string KindName = "OwnerMatrix";
    private const int LiveBinding = 1;

    public static bool IsNode(GraphNodeKind kind) => kind.Value == KindName;

    /// <summary>Wires the world identity into unconnected placements (<see cref="WorldOriginLowering"/>), routes Owner
    /// Matrix nodes, then lowers every Spawn Input (Matrix), including the ones added here.</summary>
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        IReadOnlyList<SpawnableValueRoute> routes = [];
        return Lower(graph, ref routes);
    }

    /// <param name="routes">The values that leave Spawnable Groups; #396: a World Position out of a placed effect is written to
    /// another node.</param>
    public static GraphSnapshot Lower(GraphSnapshot graph, ref IReadOnlyList<SpawnableValueRoute> routes)
    {
        var effects = EffectPlaceLowering.ReadOwners(graph);
        var constrained = ReadsConstrained(graph);
        var needs = Needs(graph) || constrained && ConstrainedGroups(graph);
        var hasOrigin = HasOrigin(graph);
        // #262: every Spawnable Group's Instance Matrix input first, so an unconnected one takes the world identity.
        graph = WorldOriginLowering.Lower(InstanceMatrixLowering.Lower(graph));
        if (needs) graph = Scope(graph, null, constrained);
        // #396: a placed effect counts from where it stands.
        if (effects is not null) graph = EffectPlaceLowering.Lower(graph, effects, hasOrigin, ref routes);
        return SpawnInputMatrixLowering.Lower(graph);
    }

    /// <summary>The input this pass adds to a group that reads the owner's matrix.</summary>
    internal static Guid InputId(Guid group) => Derived(group, "owner-input");

    /// <summary>Whether something in the graph uses the matrix of its owner: an Owner Matrix node, or a placed effect whose
    /// Point Sets the runtime puts where the effect stands (#377).</summary>
    internal static bool Needs(GraphSnapshot graph) =>
        graph.Nodes.Any(node => IsNode(node.Kind) || node.ChildGraph is { } child && Needs(child)) || PlacesPointSets(graph);

    /// <summary>Whether the effect that is played gets its owner's matrix, so that it counts from where its owner is at the start:
    /// something reads it, or the runtime puts a Point Set there (#414: a tag alone is enough).</summary>
    internal static bool HasOrigin(GraphSnapshot graph) => Needs(graph) || LiberaFx.Converter.Cpu.PointSetTable.StandsInWorld(graph);

    private static bool PlacesPointSets(GraphSnapshot graph) =>
        EffectNodeSchema.MatrixInput(graph) is not null && LiberaFx.Converter.Cpu.PointSetTable.StandsInWorld(graph);

    /// <summary>#377: whether an effect needs its owner's matrix when it is played alone; if not, it stands at the world origin.
    /// Point Sets that the runtime places are at the owner too. The owner of an effect placed in it is what is wired to that
    /// one's Matrix (#396).</summary>
    internal static bool ReadsOwner(GraphSnapshot effect) => LiberaFx.Converter.Cpu.PointSetTable.StandsInWorld(effect) ||
        effect.Nodes.Any(node => IsNode(node.Kind) || node.ChildGraph is { } child && !HasMatrix(effect, node) && ReadsOwner(child));

    private static bool HasMatrix(GraphSnapshot graph, GraphNodeSnapshot node) =>
        EffectNodeSchema.IsEffect(node) && EffectNodeSchema.MatrixInput(node.ChildGraph!) is { } matrix &&
        graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == SpawnableGroupSchema.PortId(matrix.Id));

    /// <summary>#398: the input through which this lowering gives a Spawnable Group its owner's matrix, when it does (before
    /// or after SpawnInputMatrixLowering).</summary>
    internal static Guid? InputOf(Guid group, GraphSnapshot body)
    {
        var input = InputId(group);
        var row = SpawnInputMatrixLowering.RowId(input, 0);
        return body.Nodes.Any(node => node.Id == input || node.Id == row) ? input : null;
    }

    // #398: a Constrain Points card of this effect reads a Field, where the owner's matrix places the points. Every scope that
    // reads the effect's Point Sets then needs that matrix, also a Spawnable Group without an Owner Matrix node.
    private static bool ReadsConstrained(GraphSnapshot effect) =>
        LiberaFx.Converter.Cpu.PointSetConstraintCompilation.FieldReads(GraphLayers.Find(effect, GraphLayer.Attribute)?.ChildGraph).Any();
    private static bool TakesOwner(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child &&
        EffectNodeSchema.MatrixInput(child) is null && LiberaFx.Converter.Cpu.PointSetTable.MayRead(child);
    // Whether such a group is in the graph, at any depth; a placed effect has Point Sets of its own.
    private static bool ConstrainedGroups(GraphSnapshot graph) => graph.Nodes.Any(node => IsScope(node.Kind) && node.ChildGraph is { } child &&
        EffectNodeSchema.MatrixInput(child) is null && (TakesOwner(node) || ConstrainedGroups(child)));

    private static bool IsScope(GraphNodeKind kind) => kind == GraphNodeKind.GraphGroup || kind == GraphNodeKind.SpawnableGroup;

    // source: in a child scope, adds the node that provides the owner's matrix there (called at most once).
    // constrained: ReadsConstrained of the effect; takesOwner: the scope gets the matrix even when no node in it reads it.
    private static GraphSnapshot Scope(GraphSnapshot graph, Func<List<GraphNodeSnapshot>, List<GraphConnectionSnapshot>, (Guid Node, string? Port)>? source,
        bool constrained, bool takesOwner = false)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var owners = nodes.Where(node => IsNode(node.Kind)).Select(node => node.Id).ToHashSet();
        (Guid Node, string? Port)? provider = null;
        (Guid Node, string? Port) Provider()
        {
            if (provider is { } found) return found;
            if (source is null)
            {
                // The root keeps its first Owner Matrix as the one runtime port, or gains one.
                var first = graph.Nodes.FirstOrDefault(node => IsNode(node.Kind));
                if (first is null)
                {
                    first = Create(KindName, Derived(Guid.Empty, "root"), "Owner Matrix", 0, 0);
                    nodes.Add(first);
                }
                owners.Remove(first.Id);
                provider = (first.Id, "value");
            }
            else provider = source(nodes, edges);
            return provider.Value;
        }

        if (takesOwner) Provider();
        // A child scope may add this scope's provider in front of the nodes, so each group is found again by its id.
        void Replace(GraphNodeSnapshot node) => nodes[nodes.FindIndex(item => item.Id == node.Id)] = node;
        foreach (var node in nodes.ToArray())
        {
            if (node.ChildGraph is not { } child || !Needs(child) && !(constrained && ConstrainedGroups(new([node], [])))) continue;
            if (!IsScope(node.Kind))
                throw new InvalidDataException(
                    $"Owner Matrix cannot be used inside '{node.Name}'. Place it in the effect graph, a Graph Group or a Spawnable Group and wire it in.");
            var group = node;
            if (EffectNodeSchema.MatrixInput(child) is { } matrix)
            {
                // #180: an Effect node's copy reads its own Matrix input as the effect's Owner Matrix; the pin left
                // unconnected plays the effect where this effect's owner is.
                var pin = SpawnableGroupSchema.PortId(matrix.Id);
                if (!edges.Any(edge => edge.TargetNodeId == group.Id && edge.TargetPortId == pin))
                {
                    var (from, port) = Provider();
                    edges.Add(new(from, group.Id, pin, port));
                }
                Replace(group with { ChildGraph = Scope(child, (_, _) => (matrix.Id, null), ReadsConstrained(child)) });
                continue;
            }
            if (group.Kind == GraphNodeKind.GraphGroup)
            {
                Replace(group with
                {
                    ChildGraph = Scope(child, (inner, _) =>
                    {
                        var input = Create("GroupInputMatrix", InputId(group.Id), "Owner Matrix", group.X, group.Y);
                        inner.Insert(0, input);
                        var (from, port) = Provider();
                        edges.Add(new(from, group.Id, GroupBoundarySchema.InputPortId(input.Id), port));
                        // A Group Input's value has no port id.
                        return (input.Id, null);
                    }, constrained)
                });
            }
            else
            {
                Replace(group with
                {
                    ChildGraph = Scope(child, (inner, _) =>
                    {
                        // A Live Spawn Input (Matrix): the instance reads the owner's matrix before each update,
                        // like the root. SpawnInputMatrixLowering splits it into Vector4 rows afterwards.
                        var input = Create(SpawnInputMatrixLowering.KindName, InputId(group.Id), "Owner Matrix",
                            group.X, group.Y,
                            new NodeParameterSnapshot("bindingMode", "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65", JsonSerializer.SerializeToElement(LiveBinding)));
                        inner.Insert(0, input);
                        var (from, port) = Provider();
                        edges.Add(new(from, group.Id, SpawnableGroupSchema.PortId(input.Id), port));
                        // A Spawn Input has a single unnamed output.
                        return (input.Id, null);
                    }, constrained, constrained && TakesOwner(group))
                });
            }
        }

        if (owners.Count != 0)
        {
            // Provider() first: at the root it keeps the first Owner Matrix out of the removed set.
            var (target, port) = Provider();
            edges = edges.Select(edge => owners.Contains(edge.SourceNodeId)
                ? edge with { SourceNodeId = target, SourcePortId = port } : edge).ToList();
            nodes.RemoveAll(node => owners.Contains(node.Id));
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static GraphNodeSnapshot Create(string typeName, Guid id, string name, double x, double y,
        params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
        return new(id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }

    private static Guid Derived(Guid scope, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.owner-matrix:{scope:D}:{role}")).AsSpan(0, 16));
}
