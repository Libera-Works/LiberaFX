using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Project;

/// <summary>
/// The blocks of a graph plan (#358): each becomes a comment frame around its nodes, in the given order from top to bottom,
/// and a value that another block uses goes there by name (a Named Reroute), not by a long wire.
/// </summary>
internal static class GraphPlanBlocks
{
    /// <summary>From this many nodes on, a plan without blocks is refused: nobody can read such a graph.</summary>
    public const int Required = 40;

    /// <param name="usedNames">The named reroutes that the graph has already.</param>
    public static LiberaGraphEditPlan Expand(LiberaGraphEditPlan plan, IReadOnlyList<GraphNodeDefinition> definitions,
        IEnumerable<string> usedNames, double top)
    {
        if (plan.Blocks is not { Count: > 0 } blocks) return plan;
        if (plan.Nodes.Any(node => node is null || string.IsNullOrWhiteSpace(node.Key)) || plan.Nodes.DistinctBy(node => node.Key).Count() != plan.Nodes.Count)
            throw new ArgumentException("Node keys must not be empty and must be unique.");
        if (blocks.Any(block => block is null || string.IsNullOrWhiteSpace(block.Key) || string.IsNullOrWhiteSpace(block.Title)) ||
            blocks.DistinctBy(block => block.Key).Count() != blocks.Count)
            throw new ArgumentException("Every block needs a unique key and a title.");
        if (plan.Nodes.Any(node => node.IsPositionFixed)) throw new ArgumentException("Blocks place their nodes: omit x/y.");
        foreach (var node in plan.Nodes)
            if (blocks.All(block => block.Key != node.Block))
                throw new ArgumentException($"Node '{node.Key}' needs the key of one of the blocks: {string.Join(", ", blocks.Select(block => block.Key))}.");
        if (blocks.FirstOrDefault(block => plan.Nodes.All(node => node.Block != block.Key)) is { } empty)
            throw new ArgumentException($"Block '{empty.Key}' has no node.");

        var known = definitions.ToDictionary(definition => definition.Kind);
        if (plan.Nodes.FirstOrDefault(node => !known.ContainsKey(node.Kind)) is { } unknown)
            throw new ArgumentException($"Unsupported node kind '{unknown.Kind}'.");
        // The frames are behind their nodes, and in the order of the blocks.
        var specs = blocks.Select(block => new LiberaGraphNodeSpec(FrameKey(block.Key), GraphNodeKind.Comment, block.Title, 0, 0,
            [new("text", "string", JsonSerializer.SerializeToElement(block.Text ?? ""))])).Concat(plan.Nodes).ToList();
        var ids = specs.ToDictionary(spec => spec.Key, _ => Guid.NewGuid(), StringComparer.Ordinal);
        var nodes = specs.Select(spec => new GraphNodeSnapshot(ids[spec.Key], spec.Kind, spec.Name, 0, 0, known[spec.Kind].PortType,
            known[spec.Kind].PortCategory, ChildGraph: spec.ChildGraph, Parameters: spec.Parameters, IsPolymorphic: spec.IsPolymorphic)).ToArray();
        // A wire that is wrong stays as it is: the plan reports it.
        bool Possible(LiberaGraphConnectionSpec? wire) => wire is not null && ids.ContainsKey(wire.SourceKey ?? "") && ids.ContainsKey(wire.TargetKey ?? "") && wire.SourceKey != wire.TargetKey;
        var edges = plan.Connections.Where(Possible).Select(wire => new GraphConnectionSnapshot(ids[wire.SourceKey], ids[wire.TargetKey], wire.TargetPortId, wire.SourcePortId)).ToArray();
        var frames = plan.Nodes.ToDictionary(spec => ids[spec.Key], spec => ids[FrameKey(spec.Block!)]);
        // Each node keeps the key of the plan, so the cards that only read are not repeated here.
        var divided = known.ContainsKey(new("NamedRerouteDeclaration"))
            ? GraphDivision.Divide(new(nodes, edges), frames, usedNames, false, out _)
            : new GraphSnapshot(SnapshotLayout.Arrange(nodes, edges, frames), edges);

        var byId = specs.ToDictionary(spec => ids[spec.Key]);
        var keys = ids.ToDictionary(pair => pair.Value, pair => pair.Key);
        foreach (var node in divided.Nodes.Where(node => !keys.ContainsKey(node.Id)))
        {
            keys[node.Id] = $"\nnamed {keys.Count}";
            byId[node.Id] = new(keys[node.Id], node.Kind, node.Name, 0, 0);
        }
        return new([.. divided.Nodes.Select(node => byId[node.Id] with { X = node.X + 80, Y = node.Y + top, Parameters = node.Parameters })],
            [.. divided.Connections.Select(wire => new LiberaGraphConnectionSpec(keys[wire.SourceNodeId], keys[wire.TargetNodeId], wire.TargetPortId, wire.SourcePortId)),
                .. plan.Connections.Where(wire => !Possible(wire))]);
    }

    private static string FrameKey(string block) => "\nblock " + block;
}
