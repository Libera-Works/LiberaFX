using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #648 (docs/design/nodes-out-of-the-body.md section 3.2): a card whose definition has a content becomes the nodes that its lines are, before any other step looks at the graph.
/// Each line is a node of its own, with an id from the card and the name of the line. Nothing is calculated and nothing is joined here. No content is read before a graph has such a card.
/// </summary>
public static class NodeContent
{
    /// <summary>The line of a content that a node is, for messages and lists. <paramref name="Card"/> is the card of the author, also for a content inside a content.</summary>
    /// <param name="Where">"Two Points, line 9 of its content".</param>
    /// <param name="Line">"length", or "matrix/part" for a content inside.</param>
    public sealed record Owner(Guid Card, IReadOnlyList<Guid> Path, string CardName, string Where, string Line);

    /// <summary>Nodes that one card can become, with the contents inside.</summary>
    private const int Most = 256;

    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { Content: not null };
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => Is(node.Kind) || node.ChildGraph is { } child && Contains(child));

    /// <param name="owners">Gets the line of each node that is made.</param>
    public static GraphSnapshot Expand(GraphSnapshot graph, IDictionary<Guid, Owner>? owners = null) =>
        // The own values of each use of a group go in first, as their cards are replaced.
        Contains(graph) ? Level(GroupExposedItems.Materialize(graph), [], null, null, owners ?? new Dictionary<Guid, Owner>()) : graph;

    /// <summary>As <see cref="Expand(GraphSnapshot, IDictionary{Guid, Owner}?)"/>, and says which line gives each output of one card of the graph, also one that nothing reads.</summary>
    /// <param name="outputs">By the id of the pin, "" for one without an id. Empty for a card without a content.</param>
    public static GraphSnapshot Expand(GraphSnapshot graph, Guid card, out IReadOnlyDictionary<string, (Guid Node, string? Port)> outputs)
    {
        outputs = new Dictionary<string, (Guid, string?)>();
        if (graph.Nodes.FirstOrDefault(node => node.Id == card) is not { } node || GraphNodeDefinition.Find(node.Kind) is not { Content: not null } definition) return Expand(graph);
        var read = GraphNodeDefinition.Find(NamedValues.Declaration)!;
        var ends = (definition.OutputPorts?.Select(port => (string?)port.Id) ?? [null]).Select((port, index) => (Port: port, Node: new GraphNodeSnapshot(Id(definition, card, $"#read{index}"), read.Kind, read.Name, 0, 0, read.PortType, read.PortCategory))).ToArray();
        var made = Expand(graph with { Nodes = [.. graph.Nodes, .. ends.Select(end => end.Node)], Connections = [.. graph.Connections, .. ends.Select(end => new GraphConnectionSnapshot(card, end.Node.Id, NamedValues.In, end.Port))] });
        outputs = ends.ToDictionary(end => end.Port ?? "", end => made.Connections.Single(wire => wire.TargetNodeId == end.Node.Id) is var wire ? (wire.SourceNodeId, wire.SourcePortId) : default);
        var own = ends.Select(end => end.Node.Id).ToHashSet();
        return made with { Nodes = [.. made.Nodes.Where(item => !own.Contains(item.Id))], Connections = [.. made.Connections.Where(wire => !own.Contains(wire.TargetNodeId))] };
    }

    /// <summary>A mistake at one of the nodes that were made, said at the card of the author; null for any other one.</summary>
    internal static InvalidDataException? Said(Exception error, Dictionary<Guid, Owner> owners) =>
        NodeAvailability.TryGetNode(error, out var id, out _) && owners.TryGetValue(id, out var owner) ||
        NodeAvailability.Marked(error) is { } node && owners.TryGetValue(node, out owner) ? At(owner, error.Message) : null; // a step may say it at the Particle: the node that failed is the marked one

    private static InvalidDataException At(Owner owner, string message) =>
        NodeAvailability.NodeError($"'{owner.CardName}' ({owner.Where}): {message}", owner.Card, owner.Path);

    internal static string NeedEachOther(IReadOnlyList<GraphNodeDefinition> open, GraphNodeDefinition again) => open[^1] == again
        ? $"The content of '{again.Name}' uses '{again.Name}' itself."
        : $"These contents need each other: {EffectReader.List(open.SkipWhile(item => item != again).Select(item => $"'{item.Name}'"))}.";

    private static GraphSnapshot Level(GraphSnapshot graph, IReadOnlyList<Guid> path, GraphSnapshot? around, GraphNodeKind? parent, IDictionary<Guid, Owner> owners)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child && Contains(child) ? node with { ChildGraph = Level(child, [.. path, node.Id], graph, node.Kind, owners) } : node).ToList();
        var edges = graph.Connections.ToList();
        // The contents that each node stands in, from the card inwards, and how many nodes each card has become.
        var inside = new Dictionary<Guid, IReadOnlyList<GraphNodeDefinition>>();
        var count = new Dictionary<Guid, int>();
        var names = around is null ? null : OuterNames.Of(around, parent);
        // The pins of a card are gone afterwards, and a line may take what its pin does not. So its wires are looked at now.
        var cards = nodes.Where(node => Is(node.Kind)).Select(node => node.Id).ToHashSet();
        if (edges.Any(wire => cards.Contains(wire.TargetNodeId)))
            GraphTypeDiagnostics.Refuse([.. GraphTypeDiagnostics.Analyze(graph, includeChildren: false, outer: names).Where(wrong => cards.Contains(wrong.NodeId) && PackIsOn(graph, wrong.NodeId, path))]);
        // One round for the cards, and one more for each level of contents inside.
        while (nodes.Any(node => Is(node.Kind)))
        {
            var now = graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
            var types = nodes.Any(node => GraphNodeDefinition.Find(node.Kind) is { Content: not null, AnyPins.Count: > 0 }) ? GraphPolymorphism.Resolve(now, names) : null;
            var next = new List<GraphNodeSnapshot>();
            foreach (var node in nodes)
            {
                if (GraphNodeDefinition.Find(node.Kind) is not { Content: not null } definition) { next.Add(node); continue; }
                var open = inside.GetValueOrDefault(node.Id) ?? [];
                var owner = open.Count > 0 ? owners[node.Id] : null;
                if (open.Contains(definition)) throw At(owner!, NeedEachOther(open, definition));
                // The cards of the author were looked at before (UnknownNodes.RequireNone).
                if (owner is not null && definition.NodePack is not null && PackNodes.Unlinked(definition) is { } gone) throw At(owner, gone);
                var card = new Card(node, definition, path, owner, owners);
                if (types is not null) card.Widen(now, types);
                var made = card.Put(edges);
                var author = owner?.Card ?? node.Id;
                if ((count[author] = count.GetValueOrDefault(author) + made.Count) > Most)
                    throw At(card.OwnerOf("", 1), $"The content is more than {Most} calculations, with the contents inside.");
                foreach (var line in made) inside[line.Id] = [.. open, definition];
                next.AddRange(made);
            }
            nodes = next;
            Drop(nodes, edges, inside);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    /// <summary>A card of a pack that is off says that first, and not what is wrong with its wires.</summary>
    private static bool PackIsOn(GraphSnapshot graph, Guid card, IReadOnlyList<Guid> path) =>
        graph.Nodes.First(node => node.Id == card) is var node && GraphNodeDefinition.Find(node.Kind) is { NodePack: not null } own && PackNodes.Unlinked(own) is { } gone
            ? throw NodeAvailability.NodeError($"'{node.Name}': {gone}", card, path) : true;

    /// <summary>A line that nothing reads goes, and then those that only it read.</summary>
    private static void Drop(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, Dictionary<Guid, IReadOnlyList<GraphNodeDefinition>> made)
    {
        var readers = edges.GroupBy(edge => edge.SourceNodeId).ToDictionary(group => group.Key, group => group.Count());
        var into = edges.ToLookup(edge => edge.TargetNodeId);
        var gone = new HashSet<Guid>();
        var look = new Stack<Guid>(nodes.Where(node => made.ContainsKey(node.Id) && !readers.ContainsKey(node.Id)).Select(node => node.Id));
        while (look.TryPop(out var id))
        {
            if (!gone.Add(id)) continue;
            foreach (var edge in into[id])
                if (--readers[edge.SourceNodeId] == 0 && made.ContainsKey(edge.SourceNodeId)) look.Push(edge.SourceNodeId);
        }
        if (gone.Count == 0) return;
        nodes.RemoveAll(node => gone.Contains(node.Id));
        edges.RemoveAll(edge => gone.Contains(edge.TargetNodeId));
    }

    /// <summary>The id of a line: from the card and the name of the line, so it is the same at each conversion. One line can have the id of the card.</summary>
    internal static Guid Id(GraphNodeDefinition definition, Guid card, string line) => line == definition.Content!.ResultLine ? card
        : new(SHA256.HashData(Encoding.UTF8.GetBytes($"{definition.QualifiedName}.v1:{card:D}:{line}")).AsSpan(0, 16), true);

    /// <summary>One card, while its lines take its place.</summary>
    /// <param name="around">For a card that is itself the line of a content: that line.</param>
    private sealed class Card(GraphNodeSnapshot node, GraphNodeDefinition definition, IReadOnlyList<Guid> path, Owner? around, IDictionary<Guid, Owner> owners)
    {
        private readonly Dictionary<string, NodeParameterSnapshot> _values = node.Parameters?.ToDictionary(item => item.Id) ?? [];
        private readonly Dictionary<string, Source> _wires = new(StringComparer.Ordinal), _sources = new(StringComparer.Ordinal);
        private readonly HashSet<string> _narrow = new(StringComparer.Ordinal);
        private readonly List<GraphNodeSnapshot> _constants = [], _lines = [];
        private string _width = GraphPolymorphism.ScalarType;
        private ContentReading _reading = null!;

        public Owner OwnerOf(string line, int place) => around is null
            ? new(node.Id, path, node.Name, $"{definition.Name}, line {place} of its content", line)
            : around with { Where = $"{around.Where}; {definition.Name}, line {place} of its content", Line = $"{around.Line}/{line}" };

        /// <summary>The width of the <c>Any</c> pins, and which of them have only a number.</summary>
        public void Widen(GraphSnapshot graph, IReadOnlyDictionary<Guid, GraphNodeDefinition> types)
        {
            var own = types[node.Id];
            if (definition.InputPorts?.FirstOrDefault(port => definition.AnyPins.Contains(port.Id)) is not { } any) return;
            _width = own.GetInputPortType(any.Id)!;
            if (_width == GraphPolymorphism.ScalarType) return;
            foreach (var wire in graph.Connections.Where(wire => wire.TargetNodeId == node.Id && definition.AnyPins.Contains(wire.TargetPortId!)))
                if (types[wire.SourceNodeId].GetOutputPortType(wire.SourcePortId) == GraphPolymorphism.ScalarType) _narrow.Add(wire.TargetPortId!);
        }

        public IReadOnlyList<GraphNodeSnapshot> Put(List<GraphConnectionSnapshot> edges)
        {
            _reading = ContentReading.Of(definition, _values.ToDictionary(item => item.Key, item => item.Value.Value), _width);
            if (_reading.Problem is { } problem) throw At(OwnerOf("", problem.Line), problem.Message);
            foreach (var edge in edges.Where(edge => edge.TargetNodeId == node.Id)) _wires.TryAdd(edge.TargetPortId!, new(edge.SourceNodeId, edge.SourcePortId));
            edges.RemoveAll(edge => edge.TargetNodeId == node.Id);

            var added = new List<GraphConnectionSnapshot>();
            foreach (var line in _reading.Lines)
            {
                var kind = GraphNodeDefinition.Find(line.Node.Kind)!;
                var parameters = line.Node.Parameters;
                var id = Id(definition, node.Id, line.Node.Name);
                foreach (var (pin, from) in line.Wires)
                {
                    // A number of the card goes into the box of each line that reads it, as if somebody had typed it there.
                    if (from.Input is { } input && !_wires.ContainsKey(input) && Box(input) is { } box && !IsWide(input) && kind.Parameters.Any(item => item.Id == (pin ?? "a") && item.Type == box.Type))
                        parameters = [.. (parameters ?? []).Where(item => item.Id != (pin ?? "a")), box with { Id = pin ?? "a" }];
                    else
                    {
                        var source = From(from, added);
                        added.Add(new(source.Node, id, pin, source.Port));
                    }
                }
                _lines.Add(line.Node with { Id = id, Name = id == node.Id ? node.Name : kind.Name, X = node.X, Y = node.Y, Parameters = parameters, ExpressionOwner = null });
                owners[id] = OwnerOf(line.Node.Name, line.Place);
            }
            for (var index = 0; index < edges.Count; index++)
            {
                if (edges[index].SourceNodeId != node.Id) continue;
                var source = From(_reading.Outputs[edges[index].SourcePortId ?? definition.OutputPorts?.FirstOrDefault()?.Id ?? "value"], added);
                edges[index] = edges[index] with { SourceNodeId = source.Node, SourcePortId = source.Port };
            }
            edges.AddRange(added);
            return [.. _constants, .. _lines];
        }

        private bool IsWide(string input) => _width != GraphPolymorphism.ScalarType && definition.AnyPins.Contains(input);

        private NodeParameterSnapshot? Box(string input) => definition.Parameters.FirstOrDefault(item => item.Id == input) is not { } box ? null
            : _values.TryGetValue(input, out var own) && own.Type == box.Type ? own : new(box.Id, box.Type, box.DefaultValue);

        private Source From(ContentWire wire, List<GraphConnectionSnapshot> added)
        {
            if (wire.Input is not { } input) return new(Id(definition, node.Id, wire.Line!), wire.Port);
            if (_sources.TryGetValue(input, out var known)) return known;
            Source source;
            if (_wires.TryGetValue(input, out var outside))
            {
                source = outside;
                if (_narrow.Contains(input))
                {
                    // Once for the pin, so every line behind it has the width of the others.
                    var converter = GraphPolymorphism.BroadcastConverter(_width);
                    source = Add(input, input + "#wide", converter, null);
                    added.Add(new(outside.Node, source.Node, converter.InputPorts![0].Id, outside.Port));
                }
            }
            else if (Box(input) is { } box)
            {
                var constant = (IsWide(input) ? GraphNodeDefinition.Find(new(_width)) : ContentReading.Constant(box.Type))
                    ?? throw At(OwnerOf("", _reading.Inputs[input]), $"The value '{input}' of the card cannot stand alone. Put a wire on its pin.");
                var value = IsWide(input) ? JsonSerializer.SerializeToElement(Enumerable.Repeat(box.Value.GetDouble(), _width[^1] - '0')) : box.Value;
                // A line may have the name of the pin; then it has the id too.
                source = Add(input, _reading.Lines.Any(line => line.Node.Name == input) ? input + "#card" : input, constant, [new(constant.Parameters[0].Id, constant.Parameters[0].Type, value)]);
            }
            else source = From(_reading.Defaults[input], added);
            return _sources[input] = source;
        }

        private Source Add(string input, string role, GraphNodeDefinition kind, IReadOnlyList<NodeParameterSnapshot>? parameters)
        {
            var id = Id(definition, node.Id, role);
            _constants.Add(new(id, kind.Kind, kind.Name, node.X, node.Y, kind.PortType, kind.PortCategory, Parameters: parameters));
            owners[id] = OwnerOf(role, _reading.Inputs[input]);
            return new(id, kind.OutputPorts?.FirstOrDefault()?.Id);
        }
    }
}
