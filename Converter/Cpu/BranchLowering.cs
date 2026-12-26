using System.Text.Json;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #361 Branch (docs/design/value-logic.md) lowers into one Signal node per output. Each of them gets a guard: Core looks at the
/// condition when a Signal arrives and drops the Signal when the guard is closed, as it does behind an Enum Select. So every
/// Signal goes one way with the values it carries, also when several come in one step, and Core and the package need nothing
/// new. Without a wire the condition is the checkbox, and the way that is never taken has no input.
/// </summary>
internal static class BranchLowering
{
    public const string Kind = "Branch";
    public const string ConditionKind = "LogicRuntimeBranchCondition";
    private static readonly string[] Outputs = ["whenFalse", "whenTrue"];

    /// <summary>A Signal node that passes only while the condition node has this value (0 or 1).</summary>
    public readonly record struct Guard(Guid Condition, int Value);

    public static (GraphSnapshot Graph, IReadOnlyDictionary<Guid, Guard> Guards) Lower(GraphSnapshot graph)
    {
        var guards = new Dictionary<Guid, Guard>();
        var branches = graph.Nodes.Where(node => node.Kind.Value == Kind).ToArray();
        if (branches.Length == 0) return (graph, guards);
        var nodes = graph.Nodes.Where(node => node.Kind.Value != Kind).ToList();
        var edges = graph.Connections.ToList();
        foreach (var branch in branches) Lower(branch, nodes, edges, guards);
        return (graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() }, guards);
    }

    private static void Lower(GraphNodeSnapshot branch, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, Dictionary<Guid, Guard> guards)
    {
        var b = new CameraLoweringBuilder("Branch", branch, nodes, edges);
        Guid? condition = null;
        if (edges.FirstOrDefault(edge => edge.TargetNodeId == branch.Id && edge.TargetPortId == "condition") is { } wire)
        {
            edges.Remove(wire);
            var number = b.Op("BoolToFloat", "number", ("a", new Source(wire.SourceNodeId, wire.SourcePortId)));
            condition = b.Op(ConditionKind, "condition", ("value", b.Op("FloatToInt32", "integer", ("a", number)))).Node;
        }
        var fixedWay = branch.Parameters?.FirstOrDefault(item => item.Id == "condition")?.Value.ValueKind == JsonValueKind.False ? 0 : 1;
        var ways = new List<Guid>();
        for (var value = 1; value >= 0; value--)
        {
            // True keeps the id of the card. A way without a wire is not needed.
            var port = Outputs[value];
            if (!edges.Any(edge => edge.SourceNodeId == branch.Id && edge.SourcePortId == port)) continue;
            var id = value == 1 ? branch.Id : b.Id(port);
            nodes.Add(branch with { Id = id, Kind = GraphNodeKind.Signal, Parameters = null });
            for (var index = 0; index < edges.Count; index++)
                if (edges[index].SourceNodeId == branch.Id && edges[index].SourcePortId == port)
                    edges[index] = edges[index] with { SourceNodeId = id, SourcePortId = null };
            if (condition is { } selector) guards.Add(id, new(selector, value));
            else if (value != fixedWay) continue;
            ways.Add(id);
        }
        // In the place of the authored wire: the order of the wires is the order of the Signals.
        for (var index = edges.Count - 1; index >= 0; index--)
        {
            if (edges[index] is not { TargetPortId: "signal" } edge || edge.TargetNodeId != branch.Id) continue;
            edges.RemoveAt(index);
            edges.InsertRange(index, ways.Select(way => edge with { TargetNodeId = way, TargetPortId = null }));
        }
    }
}
