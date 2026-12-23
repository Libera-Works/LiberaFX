using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Spawn Input (Matrix): a Matrix pin on a Spawnable Group, at any depth (root -> Spawnable -> Spawnable).
/// Spawn inputs carry at most four lanes, so compilation splits it into four Spawn Input (Vector4) rows with
/// the same binding mode, recomposed inside the group; outside, the wired Matrix is broken into rows that
/// each pass through a FloatX4 (a spawn input binds one value node). Unconnected, the rows are identity.
/// #273 Group Output (Matrix) is split the same way: a Matrix Break into four Group Output (Vector4) rows inside its
/// group; an edge from it into a sibling's Spawn Input (Matrix) (or Instance Matrix, lowered to one) is wired row to
/// row, so the Destroy -> Spawn route captures four Vector4 values from the expiring instance.
/// </summary>
public static class SpawnInputMatrixLowering
{
    public const string KindName = "SpawnInputMatrix";
    public const string OutputKindName = "SpawnOutputMatrix";
    private const string BindingEnum = "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65";

    /// <summary>#369: a pin that stands for a Game I/O card keeps all four rows, as the card does at the root. A Spawn Input
    /// (Matrix) placed by hand is a 3x4: its last row is 0 0 0 1.</summary>
    internal static NodeParameterSnapshot FullMark { get; } = new("gameIoMatrix", "bool", JsonSerializer.SerializeToElement(true));

    public static bool IsNode(GraphNodeKind kind) => kind.Value == KindName;
    public static bool IsOutputNode(GraphNodeKind kind) => kind.Value == OutputKindName;

    public static GraphSnapshot Lower(GraphSnapshot graph) => Contains(graph) ? Scope(graph) : graph;

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => IsNode(node.Kind) || IsOutputNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    private static GraphSnapshot Scope(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        // A sibling's Group Output (Matrix) pins, by (group, port): the output node they come from.
        var matrixOutputs = graph.Nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph is not null)
            .SelectMany(node => node.ChildGraph!.Nodes.Where(item => IsOutputNode(item.Kind))
                .Select(item => (Group: node.Id, Port: SpawnableGroupSchema.OutputPortId(item.Id), Output: item.Id)))
            .ToDictionary(item => (item.Group, item.Port), item => item.Output);
        for (var index = 0; index < nodes.Count; index++)
        {
            var group = nodes[index];
            if (group.ChildGraph is not { } child || !Contains(child)) continue;
            child = Scope(child);
            if (group.Kind == GraphNodeKind.SpawnableGroup) child = LowerOutputs(child);
            if (group.Kind != GraphNodeKind.SpawnableGroup || !child.Nodes.Any(node => IsNode(node.Kind)))
            {
                nodes[index] = group with { ChildGraph = child };
                continue;
            }
            var inner = new List<GraphNodeSnapshot>();
            var innerEdges = child.Connections.ToList();
            foreach (var input in child.Nodes)
            {
                if (!IsNode(input.Kind)) { inner.Add(input); continue; }
                var binding = input.Parameters?.FirstOrDefault(item => item.Id == "bindingMode")?.Value
                    ?? JsonSerializer.SerializeToElement(0);
                var compose = Create("MatrixCompose", ComposeId(input.Id), input.Name, input.X, input.Y,
                    input.Parameters?.Any(item => item.Id == FullMark.Id) == true
                        ? [new NodeParameterSnapshot("type", GraphMatrixTypes.TypeEnum, JsonSerializer.SerializeToElement(GraphMatrixTypes.TypeValue(GraphMatrixTypes.Matrix4x4)))] : []);
                var outer = edges.SingleOrDefault(edge => edge.TargetNodeId == group.Id &&
                    edge.TargetPortId == SpawnableGroupSchema.PortId(input.Id));
                GraphNodeSnapshot? split = null;
                if (outer is not null && outer.SourcePortId is { } port &&
                    matrixOutputs.TryGetValue((outer.SourceNodeId, port), out var output))
                {
                    // #273: row k of the sibling's Group Output (Matrix) feeds row k of this input.
                    edges.Remove(outer);
                    for (var row = 0; row < 4; row++)
                        edges.Add(new(outer.SourceNodeId, group.Id, SpawnableGroupSchema.PortId(RowId(input.Id, row)),
                            SpawnableGroupSchema.OutputPortId(OutputRowId(output, row))));
                }
                else if (outer is not null)
                {
                    edges.Remove(outer);
                    split = Create("MatrixBreak", Derived(group.Id, input.Id, "break"), $"{group.Name}: {input.Name}", group.X, group.Y);
                    nodes.Add(split);
                    edges.Add(new(outer.SourceNodeId, split.Id, "matrix", outer.SourcePortId));
                }
                for (var row = 0; row < 4; row++)
                {
                    var identity = Enumerable.Range(0, 4).Select(column => row == column ? 1d : 0d).ToArray();
                    var lane = Create("SpawnInputVector4", RowId(input.Id, row), $"{input.Name} row {row}", input.X, input.Y,
                        new NodeParameterSnapshot("value", "vector4", JsonSerializer.SerializeToElement(identity)), new NodeParameterSnapshot("bindingMode", BindingEnum, binding));
                    inner.Add(lane);
                    innerEdges.Add(new(lane.Id, compose.Id, $"row{row}"));
                    if (split is null) continue;
                    var pass = Create("FloatX4", Derived(group.Id, input.Id, $"pass{row}"), $"{group.Name}: {input.Name} row {row}",
                        group.X, group.Y);
                    nodes.Add(pass);
                    edges.Add(new(split.Id, pass.Id, null, $"row{row}"));
                    edges.Add(new(pass.Id, group.Id, SpawnableGroupSchema.PortId(lane.Id)));
                }
                inner.Add(compose);
                innerEdges = innerEdges.Select(edge => edge.SourceNodeId == input.Id
                    ? edge with { SourceNodeId = compose.Id, SourcePortId = "value" } : edge).ToList();
            }
            nodes[index] = group with { ChildGraph = child with { Nodes = inner.ToArray(), Connections = innerEdges.ToArray() } };
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    // Each Group Output (Matrix) becomes a Matrix Break into four Group Output (Vector4) rows (OutputRowId).
    private static GraphSnapshot LowerOutputs(GraphSnapshot child)
    {
        if (!child.Nodes.Any(node => IsOutputNode(node.Kind))) return child;
        var nodes = new List<GraphNodeSnapshot>();
        var edges = child.Connections.ToList();
        foreach (var node in child.Nodes)
        {
            if (!IsOutputNode(node.Kind)) { nodes.Add(node); continue; }
            if (InnerGameIoLowering.IsWritten(node))
            {
                // #369: the runtime writes the rows (a value from a Spawnable Group inside this one).
                for (var row = 0; row < 4; row++)
                    nodes.Add(Create("SpawnOutputVector4", OutputRowId(node.Id, row), $"{node.Name} row {row}", node.X, node.Y, new NodeParameterSnapshot("value", "vector4",
                        JsonSerializer.SerializeToElement(Enumerable.Range(0, 4).Select(column => row == column ? 1d : 0d).ToArray()))));
                continue;
            }
            var split = Create("MatrixBreak", Derived(node.Id, "output-break"), node.Name, node.X, node.Y);
            nodes.Add(split);
            edges = edges.Select(edge => edge.TargetNodeId == node.Id
                ? edge with { TargetNodeId = split.Id, TargetPortId = "matrix" } : edge).ToList();
            for (var row = 0; row < 4; row++)
            {
                var lane = Create("SpawnOutputVector4", OutputRowId(node.Id, row), $"{node.Name} row {row}", node.X, node.Y);
                nodes.Add(lane);
                edges.Add(new(split.Id, lane.Id, "a", $"row{row}"));
            }
        }
        return child with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    /// <summary>The id of row <paramref name="row"/>'s Group Output (Vector4) of a Group Output (Matrix).</summary>
    public static Guid OutputRowId(Guid output, int row) => Derived(output, $"output-row{row}");

    private static GraphNodeSnapshot Create(string typeName, Guid id, string name, double x, double y,
        params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
        return new(id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }

    /// <summary>The id of row <paramref name="row"/>'s Spawn Input (Vector4) of a Spawn Input (Matrix).</summary>
    /// <summary>The node that puts a split input together again inside its group.</summary>
    internal static Guid ComposeId(Guid input) => Derived(input, "compose");
    public static Guid RowId(Guid input, int row) => Derived(input, $"row{row}");

    private static Guid Derived(Guid id, string role) => Derived(id, Guid.Empty, role);

    private static Guid Derived(Guid group, Guid input, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.spawn-matrix:{group:D}:{input:D}:{role}")).AsSpan(0, 16));
}
