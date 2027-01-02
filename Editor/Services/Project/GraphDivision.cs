using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Project;

/// <summary>
/// The one rule by which a graph is divided into named parts (#358), for the frames that a person drew, the blocks of a plan and
/// the blocks that an AI names: no wire goes from frame to frame. A value that another frame uses goes there by name (a Named
/// Reroute), and a card that only reads the particle or the emitter stands in each frame that uses it. What the graph calculates
/// stays the same. A Signal goes by wire, and so does everything from or to a card outside the frames.
/// </summary>
internal static class GraphDivision
{
    private const string Declaration = "NamedRerouteDeclaration", Usage = "NamedRerouteUsage";

    private static bool OnlyReads(GraphNodeSnapshot node) => node.Kind.Value is "CpuParticleAttributesInput" or "CpuParticleEmitterInput" or "CpuParticleId" ||
        GraphNodeDefinition.Find(node.Kind)?.TypeName is "CpuParticleAttributesInput" or "CpuParticleEmitterInput" or "CpuParticleId";

    public static bool IsNamed(GraphNodeSnapshot node) => node.Kind.Value is Declaration or Usage;

    /// <param name="frames">The comment that frames a card. The cards outside all frames are not in it.</param>
    /// <param name="usedNames">Names that the new values may not have, beside those of the graph.</param>
    /// <param name="repeatReaders">False for a plan, whose caller asks for each card by its key: a card that only reads is a value like any other, and no card goes.</param>
    /// <param name="inside">The frames of the result, with its new cards.</param>
    public static GraphSnapshot Divide(GraphSnapshot graph, IReadOnlyDictionary<Guid, Guid> frames, IEnumerable<string> usedNames,
        bool repeatReaders, out IReadOnlyDictionary<Guid, Guid> inside)
    {
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        var into = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var types = GraphPolymorphism.Resolve(graph);
        var block = new Dictionary<Guid, Guid>();
        foreach (var node in graph.Nodes)
            if (frames.TryGetValue(Shown(node).Id, out var frame)) block[node.Id] = frame;
        // A name stands beside the value it names, so that its own wire never leaves the frame.
        foreach (var node in graph.Nodes.Where(node => node.Kind.Value == Declaration))
            if (into[node.Id].FirstOrDefault() is { } wire && block.TryGetValue(wire.SourceNodeId, out var frame)) block[node.Id] = frame;

        var nodes = graph.Nodes.ToList();
        var edges = new List<GraphConnectionSnapshot>();
        var names = usedNames.Concat(graph.Nodes.Where(IsNamed).Select(Name)).ToHashSet(StringComparer.Ordinal);
        var declared = new Dictionary<(Guid, string?), string>();
        foreach (var edge in graph.Connections)
            if (byId.TryGetValue(edge.TargetNodeId, out var target) && target.Kind.Value == Declaration && Name(target).Length > 0)
                declared.TryAdd((edge.SourceNodeId, edge.SourcePortId), Name(target));
        var usages = new Dictionary<(string, Guid), Guid>();
        foreach (var node in graph.Nodes.Where(node => node.Kind.Value == Usage))
            if (block.TryGetValue(node.Id, out var frame)) usages.TryAdd((Name(node), frame), node.Id);
        var readers = new Dictionary<(Guid, Guid), Guid>();
        var left = new HashSet<Guid>();

        foreach (var wire in graph.Connections)
        {
            if (!block.TryGetValue(wire.SourceNodeId, out var from) || !block.TryGetValue(wire.TargetNodeId, out var to) || from == to ||
                types[wire.SourceNodeId].GetOutputPortCategory(wire.SourcePortId) == GraphPortCategory.Signal)
            {
                edges.Add(wire);
                continue;
            }
            var source = byId[wire.SourceNodeId];
            if (repeatReaders && OnlyReads(source))
            {
                if (!readers.TryGetValue((source.Id, to), out var copy))
                {
                    readers[(source.Id, to)] = copy = Guid.NewGuid();
                    nodes.Add(source with { Id = copy });
                    block[copy] = to;
                }
                left.Add(source.Id);
                edges.Add(wire with { SourceNodeId = copy });
                continue;
            }
            string name;
            if (IsNamed(source)) name = Name(source);
            else if (!declared.TryGetValue((source.Id, wire.SourcePortId), out name!))
            {
                declared[(source.Id, wire.SourcePortId)] = name = FreeName(source, wire.SourcePortId);
                edges.Add(new(source.Id, Add(Declaration, name, from), "in", wire.SourcePortId));
            }
            if (repeatReaders && source.Kind.Value == Usage) left.Add(source.Id);
            if (!usages.TryGetValue((name, to), out var usage)) usages[(name, to)] = usage = Add(Usage, name, to);
            edges.Add(new(usage, wire.TargetNodeId, wire.TargetPortId, "out"));
        }
        // A reader that its own frame does not use, unless it is all that the frame holds.
        var used = edges.Select(edge => edge.SourceNodeId).ToHashSet();
        foreach (var id in left.Where(id => !used.Contains(id)))
            if (nodes.Count(node => block.TryGetValue(node.Id, out var frame) && frame == block[id]) > 1)
            {
                nodes.RemoveAll(node => node.Id == id);
                block.Remove(id);
            }

        inside = block;
        return Place(graph with { Nodes = nodes, Connections = edges }, block);

        GraphNodeSnapshot Shown(GraphNodeSnapshot node)
        {
            for (var steps = 0; node.ExpressionOwner is { } owner && steps < byId.Count && byId.TryGetValue(owner.NodeId, out var card); steps++) node = card;
            return node;
        }

        string FreeName(GraphNodeSnapshot source, string? port)
        {
            for (var steps = 0; source.Kind.Value == "Reroute" && steps < byId.Count && into[source.Id].FirstOrDefault() is { } wire; steps++)
                (source, port) = (byId[wire.SourceNodeId], wire.SourcePortId);
            var name = source.Name;
            if (names.Contains(name) && port is not null) name = $"{source.Name} ({port})";
            for (var next = 2; names.Contains(name); next++) name = $"{source.Name} {next}";
            names.Add(name);
            return name;
        }

        Guid Add(string type, string name, Guid frame)
        {
            var definition = GraphNodeDefinition.Find(new(type))!;
            var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: [new("name", "string", JsonSerializer.SerializeToElement(name))]);
            nodes.Add(node);
            block[node.Id] = frame;
            return node.Id;
        }
    }

    // The frames stand in the order in which they were drawn, from top to bottom, and the graph stays where it was. The nodes of
    // a formula are not seen: their wires are those of their card.
    private static GraphSnapshot Place(GraphSnapshot graph, IReadOnlyDictionary<Guid, Guid> block)
    {
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        var seen = graph.Nodes.Where(node => node.ExpressionOwner is null).ToArray();
        var wires = new List<GraphConnectionSnapshot>();
        foreach (var wire in graph.Connections)
        {
            if (byId[wire.SourceNodeId].ExpressionOwner is not null) continue;
            var (target, port) = (byId[wire.TargetNodeId], wire.TargetPortId);
            for (var steps = 0; target.ExpressionOwner is { } owner && steps < byId.Count && byId.TryGetValue(owner.NodeId, out var card); steps++) (target, port) = (card, owner.PortId);
            wires.Add(wire with { TargetNodeId = target.Id, TargetPortId = port });
        }
        var drawn = block.Values.ToHashSet();
        var order = seen.Where(node => drawn.Contains(node.Id)).OrderBy(node => node.Y).ThenBy(node => node.X).Concat(seen.Where(node => !drawn.Contains(node.Id))).ToArray();
        var placed = SnapshotLayout.Arrange(order, wires, block.Where(pair => byId[pair.Key].ExpressionOwner is null).ToDictionary()).ToDictionary(node => node.Id);
        var (x, y) = seen.Length == 0 ? (0, 0) : (seen.Min(node => node.X), seen.Min(node => node.Y));
        return graph with { Nodes = [.. graph.Nodes.Select(node => placed.TryGetValue(node.Id, out var at) ? at with { X = at.X + x, Y = at.Y + y } : node)] };
    }

    private static string Name(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(value => value.Id == "name")?.Value is { ValueKind: JsonValueKind.String } text ? text.GetString()!.Trim() : "";
}
