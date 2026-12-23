using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #144 stage 5 / #92: an unconnected placement matrix is the identity in world space, the world origin, whatever the
/// instance origin O is. Inside an effect every value is relative to O, so the world identity is the matrix T(-O).
/// The runtime provides it as the reserved World matrix property <see cref="PortName"/> (Core writes the identity, and
/// the World port shift turns it into T(-O)); this pass wires it into every unconnected placement, routed into Graph
/// Groups and Spawnable Groups the way Owner Matrix is. Only effects that get their owner's matrix have an O other than
/// zero (they read Owner Matrix, or the runtime puts one of their Point Sets at the owner, #414), so only they are rewritten.
/// <list type="bullet">
/// <item>Fluid 2D, Fluid 3D and Direct Draw: an unconnected Draw Matrix. A Direct Draw's Ribbon card that draws a
/// ◆ topology draws points already placed in effect world and keeps the identity (RibbonRendererSchema.Lift does not
/// give it this pass's matrix).</item>
/// <item>CPU and GPU particles: the Draw Matrix when the Emitter Matrix is unconnected too. With one of them connected,
/// the other maps between the system's own spaces and stays the identity there (the simulation space is the world when
/// the Emitter places the system, the system's local space when the Draw Matrix does).</item>
/// <item>An unconnected Spawn Input (Matrix) pin of a Spawnable Group: the instance sees the world identity.</item>
/// </list>
/// </summary>
public static class WorldOriginLowering
{
    public const string PortName = "__LFX_WORLD_ORIGIN";
    private const int PropertyMatrix = 5;
    private const int LiveBinding = 1;
    private const string ValueTypeEnum = "enum:1e309707-1fa0-4d38-aed9-42d000000001";
    private const string BindingEnum = "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65";

    public static GraphSnapshot Lower(GraphSnapshot graph) =>
        OwnerMatrixLowering.HasOrigin(graph) && Needs(graph) ? Scope(graph, null) : graph;

    private static bool IsScope(GraphNodeKind kind) => kind == GraphNodeKind.GraphGroup || kind == GraphNodeKind.SpawnableGroup;

    // A placement bound by an earlier compile pass (its edge moved onto Matrix rows) counts as connected.
    private static bool Connected(GraphSnapshot graph, Guid node, string port) =>
        graph.Connections.Any(edge => edge.TargetNodeId == node && edge.TargetPortId == port) ||
        port is "drawMatrix" or "emitterMatrix" &&
        graph.Nodes.Any(item => item.Id == LiberaFx.Converter.Cpu.CpuEmitterMatrixLowering.RowIds(node, port[..^"Matrix".Length])[0]);

    // The ports of this scope's nodes that take the world identity.
    private static IEnumerable<(Guid Node, string Port)> Targets(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            switch (node.Kind.Value)
            {
                case "Fluid2D" or "Fluid3D" or "DirectDraw":
                    if (!Connected(graph, node.Id, "drawMatrix")) yield return (node.Id, "drawMatrix");
                    break;
                case "CpuParticle" or "GpuParticle":
                    if (!Connected(graph, node.Id, "drawMatrix") && !Connected(graph, node.Id, "emitterMatrix"))
                        yield return (node.Id, "drawMatrix");
                    break;
            }
            if (node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child)
                // #180: an Effect node's Matrix input is the effect's Owner Matrix; unconnected it is the parent's owner
                // (OwnerMatrixLowering), not the world identity.
                foreach (var input in child.Nodes.Where(inner => SpawnInputMatrixLowering.IsNode(inner.Kind) && !EffectNodeSchema.IsOwnerInput(inner)))
                {
                    var port = SpawnableGroupSchema.PortId(input.Id);
                    if (!Connected(graph, node.Id, port)) yield return (node.Id, port);
                }
        }
    }

    private const string ProviderName = "World Origin";
    /// <summary>The node this pass adds to provide the world identity (its edges are not the author's).</summary>
    public static bool IsProvider(GraphNodeSnapshot node) => node.Name == ProviderName &&
        (node.Kind.Value is "ToMatrix3x4" or "GroupInputMatrix" || SpawnInputMatrixLowering.IsNode(node.Kind));

    // Compilation lowers a graph more than once, and later passes consume placement edges; a scope that already holds
    // its world-identity provider was lowered (with its child scopes) and is left alone.
    private static bool Lowered(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Name == ProviderName && (node.Kind.Value is "ToMatrix3x4" or "GroupInputMatrix" || SpawnInputMatrixLowering.IsNode(node.Kind)));

    private static bool Needs(GraphSnapshot graph) => !Lowered(graph) && (Targets(graph).Any() ||
        graph.Nodes.Any(node => IsScope(node.Kind) && node.ChildGraph is { } child && Needs(child)));

    /// <summary>The world identity at the root: the reserved 4x4 World property, made 3x4 like every placement pin.</summary>
    internal static LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source Provide(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var affine = Create("ToMatrix3x4", Derived(Guid.Empty, "affine"), ProviderName);
        if (nodes.All(node => node.Id != affine.Id))
        {
            var property = Create("InputProperty", Derived(Guid.Empty, "property"), PortName,
                new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement(PortName)),
                new NodeParameterSnapshot("valueType", ValueTypeEnum, JsonSerializer.SerializeToElement(PropertyMatrix)));
            nodes.Add(property);
            nodes.Add(affine);
            edges.Add(new(property.Id, affine.Id, "matrix", "value"));
        }
        return new(affine.Id, "value");
    }

    // source: in a child scope, adds the node that provides the world identity there (called at most once).
    private static GraphSnapshot Scope(GraphSnapshot graph, Func<List<GraphNodeSnapshot>, (Guid Node, string? Port)>? source)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        (Guid Node, string? Port)? provider = null;
        (Guid Node, string? Port) Provider()
        {
            if (provider is { } found) return found;
            if (source is null)
            {
                var made = Provide(nodes, edges);
                provider = (made.Node, made.Port);
            }
            else provider = source(nodes);
            return provider.Value;
        }

        foreach (var (node, port) in Targets(graph).ToArray())
        {
            var (from, fromPort) = Provider();
            edges.Add(new(from, node, port, fromPort));
        }
        foreach (var group in nodes.ToArray())
        {
            if (!IsScope(group.Kind) || group.ChildGraph is not { } child || !Needs(child)) continue;
            var lowered = group with
            {
                ChildGraph = Scope(child, inner =>
                {
                    GraphNodeSnapshot input;
                    string port;
                    if (group.Kind == GraphNodeKind.GraphGroup)
                    {
                        input = Create("GroupInputMatrix", InputId(group.Id), ProviderName);
                        port = GroupBoundarySchema.InputPortId(input.Id);
                    }
                    else
                    {
                        // Live: an instance reads the parent's value before each update, like Owner Matrix.
                        input = Create(SpawnInputMatrixLowering.KindName, InputId(group.Id), ProviderName,
                            new NodeParameterSnapshot("bindingMode", BindingEnum, JsonSerializer.SerializeToElement(LiveBinding)));
                        port = SpawnableGroupSchema.PortId(input.Id);
                    }
                    inner.Insert(0, input);
                    var (from, fromPort) = Provider();
                    edges.Add(new(from, group.Id, port, fromPort));
                    return (input.Id, null);
                })
            };
            // The child scope may have added this scope's provider in front of the nodes: find the group again.
            nodes[nodes.FindIndex(item => item.Id == group.Id)] = lowered;
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static GraphNodeSnapshot Create(string kind, Guid id, string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }

    /// <summary>The input that brings the world identity into a group.</summary>
    internal static Guid InputId(Guid group) => Derived(group, "input");

    private static Guid Derived(Guid scope, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.world-origin:{scope:D}:{role}")).AsSpan(0, 16));
}
