using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Models.Commands;

/// <summary>#417: what turns one state of a graph into another: the settings, the nodes and the wires that differ. A node that
/// changed is written whole, without its child graph, whose own change stands beside it. Null means "as before".</summary>
internal sealed record GraphChange
{
    [JsonPropertyName("settings"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GraphSnapshot? Settings { get; init; }
    [JsonPropertyName("nodes"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public List<NodeStep>? Nodes { get; init; }
    [JsonPropertyName("wires"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public List<WireStep>? Wires { get; init; }

    /// <summary><paramref name="From"/> and <paramref name="Count"/>: that many nodes of the state before, from this place on.
    /// With <paramref name="Node"/>: this node instead of the one at the place, or a new one. <paramref name="KeepChild"/>: it has the
    /// child graph from before, with <paramref name="Child"/> as its change; without a node, only the child graph changed.</summary>
    internal sealed record NodeStep(
        [property: JsonPropertyName("from"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] int? From = null,
        [property: JsonPropertyName("count"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] int Count = 0,
        [property: JsonPropertyName("node"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] GraphNodeSnapshot? Node = null,
        [property: JsonPropertyName("keepChild"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool KeepChild = false,
        [property: JsonPropertyName("child"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] GraphChange? Child = null);

    internal sealed record WireStep(
        [property: JsonPropertyName("from"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] int From = 0,
        [property: JsonPropertyName("count"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] int Count = 0,
        [property: JsonPropertyName("wire"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] GraphConnectionSnapshot? Wire = null);

    /// <summary>The change from <paramref name="before"/> to <paramref name="after"/>, which shares its objects with it
    /// (<see cref="GraphSharing.Share"/>): what is not the same object has changed.</summary>
    public static GraphChange Between(GraphSnapshot before, GraphSnapshot after) => ReferenceEquals(before, after) ? new() : new()
    {
        Settings = GraphSharing.Shell(before) == GraphSharing.Shell(after) ? null : GraphSharing.Shell(after),
        Nodes = ReferenceEquals(before.Nodes, after.Nodes) ? null : NodeSteps(before, after),
        Wires = ReferenceEquals(before.Connections, after.Connections) ? null : WireSteps(before.Connections, after.Connections)
    };

    public GraphSnapshot Apply(GraphSnapshot before)
    {
        if (Settings is null && Nodes is null && Wires is null) return before;
        return (Settings ?? before) with
        {
            Nodes = Nodes is null ? before.Nodes : ApplyNodes(before.Nodes, Nodes),
            Connections = Wires is null ? before.Connections : ApplyWires(before.Connections, Wires)
        };
    }

    private static List<NodeStep> NodeSteps(GraphSnapshot before, GraphSnapshot after)
    {
        var places = new Dictionary<Guid, int>(before.Nodes.Count);
        for (var index = 0; index < before.Nodes.Count; index++) places.TryAdd(before.Nodes[index].Id, index);
        var steps = new List<NodeStep>();
        foreach (var node in after.Nodes)
        {
            if (!places.TryGetValue(node.Id, out var place)) { steps.Add(new(Node: node)); continue; }
            var old = before.Nodes[place];
            if (ReferenceEquals(old, node))
            {
                if (steps.Count > 0 && steps[^1] is { Count: > 0, From: { } from } last && from + last.Count == place)
                    steps[^1] = last with { Count = last.Count + 1 };
                else steps.Add(new(place, 1));
                continue;
            }
            var keep = old.ChildGraph is not null && node.ChildGraph is not null;
            var child = keep && !ReferenceEquals(old.ChildGraph, node.ChildGraph) ? Between(old.ChildGraph!, node.ChildGraph!) : null;
            var onlyChild = child is not null && old with { ChildGraph = null } == node with { ChildGraph = null };
            steps.Add(new(place, 0, onlyChild ? null : keep ? node with { ChildGraph = null } : node, keep, child));
        }
        return steps;
    }

    private static GraphNodeSnapshot[] ApplyNodes(IReadOnlyList<GraphNodeSnapshot> before, List<NodeStep> steps)
    {
        var nodes = new List<GraphNodeSnapshot>(before.Count + steps.Count);
        foreach (var step in steps)
        {
            if (step.Node is null && !step.KeepChild)
                for (var index = 0; index < step.Count; index++) nodes.Add(before[step.From!.Value + index]);
            else if (!step.KeepChild) nodes.Add(step.Node!);
            else
            {
                var old = before[step.From!.Value];
                nodes.Add((step.Node ?? old) with { ChildGraph = step.Child?.Apply(old.ChildGraph!) ?? old.ChildGraph });
            }
        }
        return nodes.ToArray();
    }

    private static List<WireStep> WireSteps(IReadOnlyList<GraphConnectionSnapshot> before, IReadOnlyList<GraphConnectionSnapshot> after)
    {
        var places = new Dictionary<GraphConnectionSnapshot, int>(before.Count);
        for (var index = 0; index < before.Count; index++) places.TryAdd(before[index], index);
        var steps = new List<WireStep>();
        foreach (var wire in after)
        {
            if (!places.TryGetValue(wire, out var place)) steps.Add(new(Wire: wire));
            else if (steps.Count > 0 && steps[^1] is { Count: > 0 } last && last.From + last.Count == place)
                steps[^1] = last with { Count = last.Count + 1 };
            else steps.Add(new(place, 1));
        }
        return steps;
    }

    private static GraphConnectionSnapshot[] ApplyWires(IReadOnlyList<GraphConnectionSnapshot> before, List<WireStep> steps)
    {
        var wires = new List<GraphConnectionSnapshot>(before.Count + steps.Count);
        foreach (var step in steps)
            if (step.Wire is not null) wires.Add(step.Wire);
            else for (var index = 0; index < step.Count; index++) wires.Add(before[step.From + index]);
        return wires.ToArray();
    }
}
