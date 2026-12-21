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
        var specs = plan.Nodes.ToList();
        var byKey = specs.ToDictionary(node => node.Key, StringComparer.Ordinal);
        var wires = new List<LiberaGraphConnectionSpec>();
        var names = usedNames.ToHashSet(StringComparer.Ordinal);
        var declared = new Dictionary<(string, string?), string>();
        var used = new Dictionary<(string, string?, string), string>();
        var number = 0;
        foreach (var wire in plan.Connections)
        {
            // A wire that is wrong stays as it is: the plan reports it. A Signal goes by wire, also from block to block.
            if (wire is null || !byKey.TryGetValue(wire.SourceKey ?? "", out var source) || !byKey.TryGetValue(wire.TargetKey ?? "", out var target) ||
                source.Block == target.Block || known[source.Kind].GetOutputPortCategory(wire.SourcePortId) == GraphPortCategory.Signal ||
                !known.ContainsKey(Kind("NamedRerouteDeclaration")))
            {
                wires.Add(wire!);
                continue;
            }
            var value = (source.Key, wire.SourcePortId);
            if (!declared.TryGetValue(value, out var name))
            {
                name = source.Name;
                if (names.Contains(name) && wire.SourcePortId is { } port) name = $"{source.Name} ({port})";
                for (var next = 2; names.Contains(name); next++) name = $"{source.Name} {next}";
                names.Add(name);
                declared[value] = name;
                wires.Add(new(source.Key, Add("NamedRerouteDeclaration", name, source.Block!), "in", wire.SourcePortId));
            }
            if (!used.TryGetValue((source.Key, wire.SourcePortId, target.Block!), out var usage))
                used[(source.Key, wire.SourcePortId, target.Block!)] = usage = Add("NamedRerouteUsage", name, target.Block!);
            wires.Add(new(usage, target.Key, wire.TargetPortId, "out"));
        }
        // The frames are behind their nodes, and in the order of the blocks.
        specs.InsertRange(0, blocks.Select(block => new LiberaGraphNodeSpec(FrameKey(block.Key), GraphNodeKind.Comment, block.Title, 0, 0,
            [new("text", "string", JsonSerializer.SerializeToElement(block.Text ?? ""))])));

        var ids = specs.ToDictionary(spec => spec.Key, _ => Guid.NewGuid(), StringComparer.Ordinal);
        var nodes = specs.Select(spec => new GraphNodeSnapshot(ids[spec.Key], spec.Kind, spec.Name, 0, 0, known[spec.Kind].PortType,
            known[spec.Kind].PortCategory, ChildGraph: spec.ChildGraph, Parameters: spec.Parameters, IsPolymorphic: spec.IsPolymorphic)).ToArray();
        var edges = wires.Where(wire => wire is not null && ids.ContainsKey(wire.SourceKey ?? "") && ids.ContainsKey(wire.TargetKey ?? "") && wire.SourceKey != wire.TargetKey)
            .Select(wire => new GraphConnectionSnapshot(ids[wire.SourceKey], ids[wire.TargetKey], wire.TargetPortId, wire.SourcePortId)).ToArray();
        var placed = SnapshotLayout.Arrange(nodes, edges, specs.Where(spec => spec.Block is not null).ToDictionary(spec => ids[spec.Key], spec => ids[FrameKey(spec.Block!)]))
            .ToDictionary(node => node.Id);
        return new([.. specs.Select(spec => placed[ids[spec.Key]] is var node ? spec with { X = node.X + 80, Y = node.Y + top, Parameters = node.Parameters } : spec)], wires);

        string Add(string type, string name, string block)
        {
            var key = $"\nnamed {number++}";
            specs.Add(new(key, Kind(type), known[Kind(type)].Name, 0, 0, [new("name", "string", JsonSerializer.SerializeToElement(name))], Block: block));
            return key;
        }
    }

    private static string FrameKey(string block) => "\nblock " + block;
    private static GraphNodeKind Kind(string type) => new(type);
}
