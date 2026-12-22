using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #262 (docs/design/instance-matrix.md): every Spawnable Group has a built-in Instance Matrix pin, and Instance Matrix
/// nodes inside it read the value. Compilation gives every Spawnable Group one hidden Spawn Input (Matrix) with a
/// derived id: the edge into the group's pin moves to that input, and every Instance Matrix node inside is replaced by
/// it. Unconnected, the input is the world identity (<see cref="WorldOriginLowering"/>) or the identity, like every
/// other matrix; a group whose pin is unconnected and that no Instance Matrix node reads gets no input at all (the
/// runtime then uses the identity). An Effect node's copy (#180) already has its Matrix input; that is its instance matrix.
/// The runtime finds the input again by <see cref="InputId"/> (package header flag 256).
/// </summary>
public static class InstanceMatrixLowering
{
    public const string KindName = "InstanceMatrix";
    public const string PortId = "instanceMatrix";
    public const string BindingParameterId = "instanceMatrixBinding";
    // Set by this pass on each Spawnable Group: the id of its instance matrix's Spawn Input (Matrix).
    private const string InputParameterId = "__instanceMatrixInput";
    private const string BindingEnum = "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65";

    public static bool IsNode(GraphNodeKind kind) => kind.Value == KindName;

    /// <summary>The hidden Spawn Input (Matrix) of a Spawnable Group (before SpawnInputMatrixLowering splits it).</summary>
    public static Guid InputId(Guid group) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.instance-matrix:{group:D}")).AsSpan(0, 16));

    /// <summary>The instance matrix's Spawn Input (Matrix) of a group's template: its Effect node Matrix input, or the
    /// hidden input this pass adds.</summary>
    public static Guid MatrixInputId(Guid group, GraphSnapshot? template) =>
        EffectNodeSchema.MatrixInput(template)?.Id ?? InputId(group);

    /// <summary>The template node id of row 0 of a lowered Spawnable Group's instance matrix (null before this pass).</summary>
    public static Guid? RowZero(GraphNodeSnapshot group) => InputOf(group) is { } input ? SpawnInputMatrixLowering.RowId(input, 0) : null;

    /// <summary>The template node id of a lowered Spawnable Group's matrix input, whose rows are SpawnInputMatrixLowering.RowId.</summary>
    internal static Guid? InputOf(GraphNodeSnapshot group) =>
        group.Parameters?.FirstOrDefault(item => item.Id == InputParameterId)?.Value is { ValueKind: JsonValueKind.String } value
        && Guid.TryParse(value.GetString(), out var input) ? input : null;

    public static GraphSnapshot Lower(GraphSnapshot graph) => Scope(graph, inSpawnable: false);

    private static GraphSnapshot Scope(GraphSnapshot graph, bool inSpawnable)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        for (var index = 0; index < nodes.Count; index++)
        {
            var group = nodes[index];
            if (group.ChildGraph is not { } child) continue;
            var isSpawnable = group.Kind == GraphNodeKind.SpawnableGroup;
            // Instance Matrix is read directly in its Spawnable Group (wire it into a Graph Group like any value).
            child = Scope(child, isSpawnable);
            if (!isSpawnable)
            {
                nodes[index] = group with { ChildGraph = child };
                continue;
            }
            var effectInput = EffectNodeSchema.MatrixInput(child);
            var pin = edges.SingleOrDefault(edge => edge.TargetNodeId == group.Id && edge.TargetPortId == PortId);
            Guid inputId;
            var inner = child.Nodes.ToList();
            var innerEdges = child.Connections.ToList();
            var readers = inner.Where(node => IsNode(node.Kind)).Select(node => node.Id).ToHashSet();
            if (effectInput is null && pin is null && readers.Count == 0)
            {
                // Unconnected and unread: no input; the runtime takes the identity (no lanes spent).
                nodes[index] = group with { ChildGraph = child };
                continue;
            }
            if (effectInput is not null)
            {
                inputId = effectInput.Id;
                // An Effect node copy shows its own Matrix pin; an edge on the built-in pin (from an old file) moves there.
                if (pin is not null)
                {
                    edges.Remove(pin);
                    if (!edges.Any(edge => edge.TargetNodeId == group.Id && edge.TargetPortId == SpawnableGroupSchema.PortId(inputId)))
                        edges.Add(pin with { TargetPortId = SpawnableGroupSchema.PortId(inputId) });
                }
            }
            else
            {
                inputId = InputId(group.Id);
                var binding = group.Parameters?.FirstOrDefault(item => item.Id == BindingParameterId)?.Value
                    ?? JsonSerializer.SerializeToElement(0);
                var definition = GraphNodeDefinition.All.Single(item => item.TypeName == SpawnInputMatrixLowering.KindName);
                inner.Insert(0, new GraphNodeSnapshot(inputId, definition.Kind, "Instance Matrix", group.X, group.Y,
                    definition.PortType, definition.PortCategory,
                    Parameters: [new NodeParameterSnapshot("bindingMode", BindingEnum, binding)]));
                if (pin is not null)
                {
                    edges.Remove(pin);
                    edges.Add(pin with { TargetPortId = SpawnableGroupSchema.PortId(inputId) });
                }
            }
            if (readers.Count != 0)
            {
                innerEdges = innerEdges.Select(edge => readers.Contains(edge.SourceNodeId)
                    ? edge with { SourceNodeId = inputId, SourcePortId = null } : edge).ToList();
                inner.RemoveAll(node => readers.Contains(node.Id));
            }
            var parameters = (group.Parameters ?? []).Where(item => item.Id != InputParameterId)
                .Append(new NodeParameterSnapshot(InputParameterId, "string", JsonSerializer.SerializeToElement(inputId.ToString("D"))));
            nodes[index] = group with
            {
                Parameters = parameters.ToArray(),
                ChildGraph = child with { Nodes = inner.ToArray(), Connections = innerEdges.ToArray() }
            };
        }
        if (!inSpawnable && nodes.Any(node => IsNode(node.Kind)))
            throw new InvalidDataException(
                "Instance Matrix can only be placed directly in a Spawnable Group. Wire it into Graph Groups and particle systems from there.");
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
