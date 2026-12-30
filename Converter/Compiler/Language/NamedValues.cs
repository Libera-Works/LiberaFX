using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #395: a named reroute is a value with a name, so the text has it as one: <c>`Flake noise` = noise.value</c>, and whoever reads it writes that name. A reroute that has
/// the name of the line that it reads says nothing new and is no line at all. The cards that read a name (Named Reroute Usage) are never lines. What is no line stands
/// in the layout, beside the place of the line that has the name, with the pins that each card leads to.
/// </summary>
internal static class NamedValues
{
    public const string In = "in", Out = "out", Name = "name";
    /// <summary>In the layout of a line: its reroute that is no line, the pin of the line that this one reads, the cards that are read from, and where each card leads.</summary>
    public const string Hidden = "reroute", From = "from", Uses = "uses", To = "to";
    public static readonly GraphNodeKind Declaration = new("NamedRerouteDeclaration"), Usage = new("NamedRerouteUsage");

    /// <summary>What a card that is no line stands for: the pin of a line. <paramref name="Owner"/> is the declaration of a card that reads a name.</summary>
    internal readonly record struct Card(Guid Line, string? Port, Guid Owner);

    /// <summary>The cards that are no lines. One that has more to say, or that no declaration belongs to, stays a line.</summary>
    public static Dictionary<Guid, Card> Of(GraphSnapshot graph)
    {
        var result = new Dictionary<Guid, Card>();
        // The first one with a name has it, as in RerouteLowering.
        var declared = new Dictionary<string, GraphNodeSnapshot>(StringComparer.Ordinal);
        foreach (var node in graph.Nodes.Where(node => node.Kind == Declaration))
            if (LineNames.Parameter(node, Name)?.Trim() is { Length: > 0 } name) declared.TryAdd(name, node);
        if (declared.Count == 0) return result;
        var nodes = graph.Nodes.GroupBy(node => node.Id).Where(group => group.Count() == 1).ToDictionary(group => group.Key, group => group.First());
        var exposed = (graph.ExposedItems ?? []).SelectMany(item => item.Targets).Select(target => target.NodeId).ToHashSet();
        var leads = graph.Connections.ToLookup(wire => wire.SourceNodeId);
        var comes = graph.Connections.ToLookup(wire => wire.TargetNodeId);

        bool Plain(GraphNodeSnapshot card) => nodes.ContainsKey(card.Id) && !exposed.Contains(card.Id) && GraphNodeDefinition.Find(card.Kind) is { } definition &&
            card.Parameters is [{ Id: Name, Type: "string", Value.ValueKind: JsonValueKind.String } name] && name.Value.GetString() is { } text && text.Trim() == text &&
            card with { Parameters = null, IsPolymorphic = false } == new GraphNodeSnapshot(card.Id, card.Kind, card.Name, card.X, card.Y, definition.PortType, definition.PortCategory) &&
            leads[card.Id].All(wire => wire.SourcePortId == Out && nodes.TryGetValue(wire.TargetNodeId, out var target) && !EffectReader.IsClosed(target.Kind));

        // Two ways from one name to one pin cannot be told apart in the text.
        var ends = declared.Values.SelectMany(node => leads[node.Id].Select(wire => (node.Id, wire.TargetNodeId, wire.TargetPortId))).ToHashSet();
        foreach (var card in graph.Nodes.Where(node => node.Kind == Usage))
        {
            if (LineNames.Parameter(card, Name) is not { } name || !declared.TryGetValue(name, out var from) || LineNames.Parameter(from, Name) != name || !nodes.ContainsKey(from.Id) ||
                comes[card.Id].Any() || !Plain(card) || leads[card.Id].Any(wire => wire.TargetNodeId == from.Id)) continue;
            var own = leads[card.Id].Select(wire => (from.Id, wire.TargetNodeId, wire.TargetPortId)).ToArray();
            if (own.Distinct().Count() != own.Length || own.Any(ends.Contains)) continue;
            ends.UnionWith(own);
            result.Add(card.Id, new(from.Id, Out, from.Id));
        }
        var uses = result.ToLookup(item => item.Value.Owner, item => item.Key);
        foreach (var (name, node) in declared)
        {
            if (comes[node.Id].ToArray() is not [{ TargetPortId: In } wire] || !nodes.TryGetValue(wire.SourceNodeId, out var source) || source.Kind == Declaration || source.Kind == Usage ||
                EffectReader.IsClosed(source.Kind) || LineNames.Own(source) != name || !Plain(node)) continue;
            var pins = leads[node.Id].Concat(uses[node.Id].SelectMany(use => leads[use])).Select(item => (item.TargetNodeId, item.TargetPortId)).ToArray();
            var direct = leads[source.Id].Where(item => item.SourcePortId == wire.SourcePortId).Select(item => (item.TargetNodeId, item.TargetPortId)).ToHashSet();
            if (pins.Distinct().Count() != pins.Length || pins.Any(pin => pin.TargetNodeId == source.Id || direct.Contains(pin))) continue;
            result.Add(node.Id, new(source.Id, wire.SourcePortId, node.Id));
            foreach (var use in uses[node.Id]) result[use] = new(source.Id, wire.SourcePortId, node.Id);
        }
        return result;
    }

    /// <summary>The wires between the lines: a wire from a card that is no line comes from the line that it stands for.</summary>
    public static IReadOnlyList<GraphConnectionSnapshot> Wires(GraphSnapshot graph, Dictionary<Guid, Card> cards) => cards.Count == 0 ? graph.Connections
        : [.. graph.Connections.Where(wire => !cards.ContainsKey(wire.TargetNodeId)).Select(wire => cards.TryGetValue(wire.SourceNodeId, out var card) ? wire with { SourceNodeId = card.Line, SourcePortId = card.Port } : wire)];

    /// <summary>The cards that are no lines stand behind the others, in the order of the lines that have their names.</summary>
    public static void Order(List<GraphNodeSnapshot> nodes, Dictionary<Guid, Card> cards)
    {
        if (cards.Count == 0) return;
        var places = nodes.Select((node, index) => (node.Id, index)).DistinctBy(item => item.Id).ToDictionary(item => item.Id, item => item.index);
        var behind = nodes.Where(node => cards.ContainsKey(node.Id)).OrderBy(node => places[cards[node.Id].Line]).ThenBy(node => node.Kind == Usage).ToArray();
        nodes.RemoveAll(node => cards.ContainsKey(node.Id));
        nodes.AddRange(behind);
    }

    public static GraphNodeSnapshot Make(GraphNodeKind kind, Guid id, string name, string? title, double x, double y)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        return new(id, definition.Kind, string.IsNullOrWhiteSpace(title) ? definition.Name : title, x, y, definition.PortType, definition.PortCategory,
            Parameters: [new(Name, "string", JsonSerializer.SerializeToElement(name))]) { IsPolymorphic = GraphPolymorphism.TryFamily(definition.Kind, out _) };
    }

    /// <summary>A pin of a line, as the layout names it.</summary>
    public static string Pin(string line, NodePins pins, string? port) => line + "." + (port is null ? "``" : pins.InputText(port));
}
