using System.Text.Json;
using LiberaFx.Services.Settings;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Cards that go into a card of their own, a Graph Group (#358) or a Code node (#612): what the wires to the other cards become. One rule for both: a value that the
/// selection reads is one input pin, however many cards read it, and a value that the others read is one output pin.
/// </summary>
internal static class SelectedCards
{
    private const string Declaration = "NamedRerouteDeclaration", Usage = "NamedRerouteUsage";
    private static string Name(GraphNodeSnapshot node) => node.Parameters?.FirstOrDefault(value => value.Id == "name")?.Value is { ValueKind: JsonValueKind.String } text ? text.GetString()!.Trim() : "";

    // A card that is not chosen, reads a chosen one and is read by a chosen one, also by way of others.
    public static GraphNodeSnapshot? Between(GraphSnapshot level, HashSet<Guid> chosen)
    {
        HashSet<Guid> Reach(ILookup<Guid, Guid> next)
        {
            var found = new HashSet<Guid>();
            var open = new Stack<Guid>(chosen);
            while (open.TryPop(out var id))
                foreach (var other in next[id])
                    if (!chosen.Contains(other) && found.Add(other)) open.Push(other);
            return found;
        }
        // A name is a way too: from the card that gives it to every card that takes it.
        var taken = level.Nodes.Where(node => node.Kind.Value == Usage).ToLookup(Name, StringComparer.Ordinal);
        (Guid From, Guid To)[] ways = [.. level.Connections.Select(wire => (wire.SourceNodeId, wire.TargetNodeId)),
            .. level.Nodes.Where(node => node.Kind.Value == Declaration).SelectMany(node => taken[Name(node)].Select(use => (node.Id, use.Id)))];
        var behind = Reach(ways.ToLookup(way => way.From, way => way.To));
        behind.IntersectWith(Reach(ways.ToLookup(way => way.To, way => way.From)));
        return level.Nodes.FirstOrDefault(node => behind.Contains(node.Id));
    }

    public static string In(GraphConnectionSnapshot wire) => $"in {wire.SourceNodeId} {wire.SourcePortId}";
    public static string Out(GraphConnectionSnapshot wire) => $"out {wire.SourceNodeId} {wire.SourcePortId}";

    /// <param name="types">Of the level, so that a wire knows the type of its pin.</param>
    /// <param name="isCode">A Code node: every card and pin is a name of its text, and it takes no Signal.</param>
    /// <param name="called">The names of values, by <see cref="Out"/>, that say more than the card they come from.</param>
    public static (GraphNodeSnapshot Card, GraphSnapshot Inside, Dictionary<string, Guid> Pins) Gather(GraphSnapshot level, HashSet<Guid> ids,
        IReadOnlyDictionary<Guid, GraphNodeDefinition> types, bool isCode, IReadOnlyDictionary<string, string>? called = null)
    {
        var definition = GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!;
        var byId = level.Nodes.ToDictionary(node => node.Id);
        var nodes = level.Nodes.Where(node => ids.Contains(node.Id)).ToList();
        var taken = isCode ? nodes.Select(node => node.Name).ToHashSet(StringComparer.Ordinal) : new(StringComparer.Ordinal);
        var wires = new List<GraphConnectionSnapshot>();
        var pins = new Dictionary<string, Guid>(StringComparer.Ordinal);
        string Free(string name)
        {
            name = name.Trim() is { Length: > 0 } said ? isCode ? said.Replace('#', ' ') : said : "value";
            var free = name;
            for (var next = 2; !taken.Add(free); next++) free = $"{name} {next}";
            return free;
        }
        // The name that the author gave; a card that has only the name of its type says less than the pin.
        string Called(GraphNodeSnapshot node, string pin) => node.Name == GraphNodeDefinition.Find(node.Kind)?.Name ? pin : node.Name;
        Guid PinOf(string key, bool isInput, GraphConnectionSnapshot wire, string name)
        {
            if (pins.TryGetValue(key, out var known)) return known;
            var source = byId[wire.SourceNodeId];
            var type = types[source.Id].GetOutputPortType(wire.SourcePortId) ?? source.PortType;
            if (types[source.Id].GetOutputPortCategory(wire.SourcePortId) == GraphPortCategory.Signal && isCode) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.SignalWire", source.Name));
            if ((isCode ? GraphNodeDefinition.Core : GraphNodeDefinition.All).FirstOrDefault(item => item.PortType == type && (isInput ? GroupBoundarySchema.IsInput(item.Kind) : GroupBoundarySchema.IsOutput(item.Kind))) is not { } pin) throw new InvalidOperationException(LocalizationService.Shared.Get(isCode ? "Code.NoSuchPin" : "Messages.GroupNoSuchPin", source.Name, GraphNodeDefinition.DisplayPortType(type)));
            var node = new GraphNodeSnapshot(Guid.NewGuid(), pin.Kind, Free(name), 0, 0, pin.PortType, pin.PortCategory);
            nodes.Add(node);
            pins.Add(key, node.Id);
            return node.Id;
        }
        foreach (var wire in level.Connections)
        {
            var (from, to) = (ids.Contains(wire.SourceNodeId), ids.Contains(wire.TargetNodeId));
            if (from && to) wires.Add(wire);
            else if (to)
            {
                var target = types[wire.TargetNodeId];
                var label = target.InputPorts?.FirstOrDefault(port => port.Id == wire.TargetPortId)?.Name ?? "value";
                wires.Add(wire with { SourceNodeId = PinOf(In(wire), true, wire, called?.GetValueOrDefault(Out(wire)) ?? Called(byId[wire.SourceNodeId], label)), SourcePortId = null });
            }
            else if (from)
            {
                var isNew = !pins.ContainsKey(Out(wire));
                var source = byId[wire.SourceNodeId];
                var says = called?.GetValueOrDefault(Out(wire)) ?? Called(source, "result");
                // A card that only the outside reads gives its name to the output, and stands in its line.
                if (isNew && isCode && says == source.Name && !level.Connections.Any(other => other.SourceNodeId == source.Id && (ids.Contains(other.TargetNodeId) || other.SourcePortId != wire.SourcePortId)))
                {
                    nodes[nodes.FindIndex(node => node.Id == source.Id)] = source with { Name = GraphNodeDefinition.Find(source.Kind)!.Name };
                    taken.Remove(says);
                }
                var output = PinOf(Out(wire), false, wire, says);
                if (isNew) wires.Add(new(wire.SourceNodeId, output, null, wire.SourcePortId));
            }
        }
        var selected = nodes.Where(node => byId.ContainsKey(node.Id) && node.ExpressionOwner is null).ToArray();
        var card = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.GraphGroup, isCode ? LocalizationService.Shared.Get("Code.Name") : definition.Name, selected.Min(node => node.X), selected.Min(node => node.Y), definition.PortType, definition.PortCategory);
        // What a card outside gave by name.word stays as the number that it is.
        return (card, new([.. nodes.Select(node => node.ReadsParameter is { } read && !ids.Contains(read.NodeId) ? node with { ReadsParameter = null } : node)], wires), pins);
    }

    /// <summary>
    /// The level with the chosen cards in a Graph Group. Names do not go into a group or out of it, so where the selection parts a name from its value, the
    /// value goes by a pin with that name. The pins of the graph itself stay where they are.
    /// </summary>
    /// <param name="selected">The id of the new group.</param>
    public static GraphSnapshot Group(GraphSnapshot level, HashSet<Guid> chosen, OuterNames? outer, out Guid selected)
    {
        var ids = level.Nodes.Where(node => chosen.Contains(node.Id) && !GroupBoundarySchema.IsInput(node.Kind) && !GroupBoundarySchema.IsOutput(node.Kind)).Select(node => node.Id).ToHashSet();
        var usages = level.Nodes.Where(node => node.Kind.Value == Usage).ToLookup(Name, StringComparer.Ordinal);
        foreach (var node in level.Nodes.Where(node => node.Kind.Value == Declaration && usages[Name(node)].Any(use => !ids.Contains(use.Id)))) ids.Remove(node.Id);
        var called = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var named in level.Nodes.Where(node => node.Kind.Value == Declaration && Name(node).Length > 0).ToArray())
        {
            if (level.Connections.FirstOrDefault(wire => wire.TargetNodeId == named.Id) is not { } value) continue;
            called.TryAdd(Out(value), Name(named));
            if (ids.Contains(named.Id)) continue;
            var inside = usages[Name(named)].Where(use => ids.Contains(use.Id)).Select(use => use.Id).ToHashSet();
            if (inside.Count == 0) continue;
            ids.ExceptWith(inside);
            level = level with
            {
                Nodes = [.. level.Nodes.Where(node => !inside.Contains(node.Id))],
                Connections = [.. level.Connections.Select(wire => inside.Contains(wire.SourceNodeId) ? wire with { SourceNodeId = value.SourceNodeId, SourcePortId = value.SourcePortId } : wire)]
            };
        }
        if (!level.Nodes.Any(node => ids.Contains(node.Id) && node.ExpressionOwner is null)) throw new InvalidOperationException(LocalizationService.Shared.Get("Messages.GroupNothing"));
        if (Between(level, ids) is { } between) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.CardBetween", between.Name));
        var (card, cards, pins) = Gather(level, ids, GraphPolymorphism.Resolve(level, outer), false, called);
        // The one frame that goes with the cards says what they do.
        if (cards.Nodes.Where(node => node.Kind == GraphNodeKind.Comment).ToArray() is [{ Name.Length: > 0 } frame] && frame.Name != GraphNodeDefinition.Find(GraphNodeKind.Comment)!.Name)
            card = card with { Name = frame.Name };
        selected = card.Id;
        var wires = level.Connections.Where(wire => !(ids.Contains(wire.SourceNodeId) && ids.Contains(wire.TargetNodeId))).Select(wire =>
            ids.Contains(wire.TargetNodeId) ? wire with { TargetNodeId = card.Id, TargetPortId = GroupBoundarySchema.InputPortId(pins[In(wire)]) } :
            ids.Contains(wire.SourceNodeId) ? wire with { SourceNodeId = card.Id, SourcePortId = GroupBoundarySchema.OutputPortId(pins[Out(wire)]) } : wire);
        return level with
        {
            Nodes = [.. level.Nodes.Where(node => !ids.Contains(node.Id)), card with { ChildGraph = Placed(cards) }],
            Connections = [.. wires.Distinct()]
        };
    }

    // The inputs stand before the cards and the outputs behind them, each in a column.
    private static GraphSnapshot Placed(GraphSnapshot graph)
    {
        const double edge = 80, column = 360, row = 120;
        var pins = graph.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind)).Select(node => node.Id).ToHashSet();
        var cards = graph.Nodes.Where(node => !pins.Contains(node.Id)).ToArray();
        var (left, top, right) = (cards.Min(node => node.X), cards.Min(node => node.Y), cards.Max(node => node.X));
        var start = edge + (graph.Nodes.Any(node => GroupBoundarySchema.IsInput(node.Kind)) ? column : 0);
        var (inputs, outputs) = (0, 0);
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => !pins.Contains(node.Id) ? node with { X = node.X - left + start, Y = node.Y - top + edge } :
                GroupBoundarySchema.IsInput(node.Kind) ? node with { X = edge, Y = edge + row * inputs++ } : node with { X = right - left + start + column, Y = edge + row * outputs++ })]
        };
    }
}
