using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Models.Commands;

/// <summary>#417: two states of a graph that follow each other hold the same objects for all that did not change. An undo
/// history of whole states then costs little more than its changes, and what changed is found by comparing references.</summary>
internal static class GraphSharing
{
    internal static readonly JsonSerializerOptions Json = new() { Converters = { new JsonStringEnumConverter() } };
    private static readonly GraphNodeSnapshot[] NoNodes = [];
    private static readonly GraphConnectionSnapshot[] NoWires = [];

    /// <summary><paramref name="after"/>, with the objects of <paramref name="before"/> wherever the two say the same;
    /// <paramref name="before"/> itself when nothing differs.</summary>
    public static GraphSnapshot Share(GraphSnapshot? before, GraphSnapshot after)
    {
        if (before is null || ReferenceEquals(before, after)) return after;
        Dictionary<Guid, GraphNodeSnapshot>? byId = null;
        var nodes = new GraphNodeSnapshot[after.Nodes.Count];
        var sameNodes = nodes.Length == before.Nodes.Count;
        for (var index = 0; index < nodes.Length; index++)
        {
            var node = after.Nodes[index];
            var old = index < before.Nodes.Count && before.Nodes[index].Id == node.Id ? before.Nodes[index]
                : (byId ??= ById(before)).GetValueOrDefault(node.Id);
            nodes[index] = old is null ? node : ShareNode(old, node);
            sameNodes = sameNodes && ReferenceEquals(nodes[index], before.Nodes[index]);
        }
        var sameWires = ReferenceEquals(before.Connections, after.Connections) || before.Connections.SequenceEqual(after.Connections);
        var sameShell = ShellEquals(before, after);
        if (sameNodes && sameWires && sameShell) return before;
        return (sameShell ? before : after) with
        {
            Nodes = sameNodes ? before.Nodes : nodes,
            Connections = sameWires ? before.Connections : ShareWires(before.Connections, after.Connections)
        };
    }

    /// <summary>The graph without its nodes and wires: its settings. Two states that share have equal shells when no setting changed.</summary>
    public static GraphSnapshot Shell(GraphSnapshot graph) => graph with { Nodes = NoNodes, Connections = NoWires };

    public static Dictionary<Guid, GraphNodeSnapshot> ById(GraphSnapshot graph)
    {
        var result = new Dictionary<Guid, GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes) result.TryAdd(node.Id, node);
        return result;
    }

    // Lists compare by reference in a record, so a shell that seems different is compared as it would be written.
    private static bool ShellEquals(GraphSnapshot left, GraphSnapshot right)
    {
        left = Shell(left);
        right = Shell(right);
        return left == right || Written(left, right);
    }

    private static GraphNodeSnapshot ShareNode(GraphNodeSnapshot before, GraphNodeSnapshot after)
    {
        if (ReferenceEquals(before, after)) return before;
        var shared = after with
        {
            ChildGraph = after.ChildGraph is { } child ? Share(before.ChildGraph, child) : null,
            Curve = after.Curve is { } curve && before.Curve is { } oldCurve && oldCurve.Keys.SequenceEqual(curve.Keys) ? oldCurve : after.Curve,
            Parameters = ShareParameters(before.Parameters, after.Parameters),
            GroupOverrides = Written(before.GroupOverrides, after.GroupOverrides) ? before.GroupOverrides : after.GroupOverrides,
            SignalKeys = Written(before.SignalKeys, after.SignalKeys) ? before.SignalKeys : after.SignalKeys
        };
        return shared == before ? before : shared;
    }

    private static IReadOnlyList<NodeParameterSnapshot>? ShareParameters(IReadOnlyList<NodeParameterSnapshot>? before,
        IReadOnlyList<NodeParameterSnapshot>? after)
    {
        if (before is null || after is null || ReferenceEquals(before, after)) return after;
        var result = new NodeParameterSnapshot[after.Count];
        var same = result.Length == before.Count;
        for (var index = 0; index < result.Length; index++)
        {
            var old = index < before.Count ? before[index] : null;
            result[index] = old is not null && Same(old, after[index]) ? old : after[index];
            same = same && ReferenceEquals(result[index], old);
        }
        return same ? before : result;
    }

    // The very text of the value: 1 and 1.0 are the same number and still not the same state.
    private static bool Same(NodeParameterSnapshot left, NodeParameterSnapshot right) =>
        ReferenceEquals(left, right) || left.Id == right.Id && left.Type == right.Type && left.Value.ValueKind == right.Value.ValueKind &&
        (left.Value.ValueKind == JsonValueKind.Undefined ||
         JsonMarshal.GetRawUtf8Value(left.Value).SequenceEqual(JsonMarshal.GetRawUtf8Value(right.Value)));

    private static IReadOnlyList<GraphConnectionSnapshot> ShareWires(IReadOnlyList<GraphConnectionSnapshot> before,
        IReadOnlyList<GraphConnectionSnapshot> after)
    {
        var known = new Dictionary<GraphConnectionSnapshot, GraphConnectionSnapshot>();
        foreach (var wire in before) known.TryAdd(wire, wire);
        return after.Select(wire => known.GetValueOrDefault(wire, wire)).ToArray();
    }

    private static bool Written<T>(T? left, T? right) where T : class =>
        ReferenceEquals(left, right) || left is not null && right is not null &&
        JsonSerializer.SerializeToUtf8Bytes(left, Json).AsSpan().SequenceEqual(JsonSerializer.SerializeToUtf8Bytes(right, Json));
}
