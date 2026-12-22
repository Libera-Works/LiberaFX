using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #290 (docs/design/global-game-io.md §3): what a compile does with the global cards of an effect's root. Three steps:
/// <see cref="Lift"/> brings the globals of the effects it plays to its own root, <see cref="Refresh"/> takes names, types
/// and initial values from the project's list, <see cref="Fold"/> joins the cards of one id, so any number of them is one port.
/// </summary>
public static class GlobalGameIoLowering
{
    /// <summary>The hidden parameter of a Spawn Input or Output that stands for a global card of a played effect.</summary>
    public const string BoundaryParameter = "globalGameIo";
    private const string ValueRole = "value";
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull
    };

    private sealed record Boundary(string Kind, Guid Id, string Name, int? Type, IReadOnlyList<double> Initial, string? Role = null)
    {
        public GlobalGameIoCard Card => new(Kind, Id, Name, Type, Initial);
    }

    public static GraphSnapshot Lower(GraphSnapshot graph) => Fold(Refresh(Lift(graph)));

    public static bool HasGlobals(GraphSnapshot graph) => graph.Nodes.Any(GlobalGameIoCard.IsGlobal);

    // ---- The project's list ----

    /// <summary>
    /// The root's global cards as the project's list has them: a known id takes the entry's name, type and initial value, a
    /// provisional name that is in the list takes its id. What does not fit stays as it is and is told by <paramref name="problems"/>.
    /// </summary>
    public static GraphSnapshot Refresh(GraphSnapshot graph, out IReadOnlyList<string> problems)
    {
        var found = new List<string>();
        problems = found;
        if (!HasGlobals(graph)) return graph;
        var retyped = new List<string>();
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (GlobalGameIoCard.Read(node) is not { } card) return node;
            if (Problem(card) is { } problem) { found.Add($"'{node.Name}': {problem}"); return node; }
            if (card.Entry is not { } entry) return node;
            var parameters = GlobalGameIoCard.Use(node.Parameters, entry);
            if (ReferenceEquals(parameters, node.Parameters)) return node;
            if (entry.TypeIndex != card.Type) retyped.Add($"'{entry.Name}' is {entry.Type ?? "a Signal without a value"} in the project's list");
            changed = true;
            return node with { Parameters = parameters };
        }).ToArray();
        if (!changed) return graph;
        var result = graph with { Nodes = nodes };
        if (retyped.Count == 0) return result;
        try { GraphValidator.Validate(result); }
        catch (InvalidDataException)
        {
            found.Add($"Global {string.Join(", ", retyped)}, and the wires of its card do not fit that type. Connect the card again.");
            return graph;
        }
        return result;
    }

    /// <summary>The same for a compile: a card that does not fit the list is an error.</summary>
    public static GraphSnapshot Refresh(GraphSnapshot graph)
    {
        var result = Refresh(graph, out var problems);
        return problems.Count == 0 ? result : throw new InvalidDataException(string.Join(" ", problems));
    }

    /// <summary>Why a card and the list's entry of its name do not go together, or null.</summary>
    public static string? Problem(GlobalGameIoCard card)
    {
        if (card.Entry is not null || GlobalGameIo.FindName(card.IsOutput, card.Name) is not { } entry || entry.Id == Guid.Empty) return null;
        return entry.Kind != card.Kind
            ? $"global '{entry.Name}' is an {entry.Kind} in the project's list, the card an {card.Kind}. Choose another name."
            : $"global '{entry.Name}' is {entry.Type ?? "a Signal without a value"} in the project's list, the card {TypeName(card)}. Pick it from the list, or choose another name.";
    }

    /// <summary>What an export should say: names the game cannot set yet, because they are not in the project's list.</summary>
    public static IReadOnlyList<string> Notes(GraphSnapshot graph)
    {
        var lifted = Refresh(Lift(graph), out _);
        return lifted.Nodes.Select(GlobalGameIoCard.Read).OfType<GlobalGameIoCard>().Where(card => card.IsProvisional && card.Name.Length > 0)
            .Select(card => $"Global {(card.IsOutput ? "output" : "input")} '{card.Name}' is not in the project's list, so the game cannot use it. Register it in the project, then export again.")
            .Distinct(StringComparer.Ordinal).ToArray();
    }

    private static string TypeName(GlobalGameIoCard card) => card.Type is { } type ? GlobalGameIo.TypeNames[type] : "a Signal without a value";

    // ---- One port per id ----

    /// <summary>
    /// The cards of one id become one card. Input Signals that lead to several places go through a Sequence, in the order of
    /// the cards in the effect. Output Signals with a value stay apart: each has a value of its own (ports /2, /3, … of one id).
    /// </summary>
    public static GraphSnapshot Fold(GraphSnapshot graph)
    {
        if (!HasGlobals(graph)) return graph;
        var cards = graph.Nodes.Select(node => (Node: node, Card: GlobalGameIoCard.Read(node))).Where(item => item.Card is not null)
            .Select(item => (item.Node, Card: item.Card!)).ToArray();
        foreach (var (node, card) in cards)
        {
            if (card.Name.Length == 0) throw new InvalidDataException($"'{node.Name}' is a global card without a name. Pick a global of the project, or type a name.");
            GlobalGameIo.RequireName(card.Name);
        }
        var replaced = new Dictionary<Guid, Guid>();
        var kept = new Dictionary<Guid, GraphNodeSnapshot>();
        var added = new List<GraphNodeSnapshot>();
        var edges = graph.Connections.ToList();
        foreach (var group in cards.GroupBy(item => (item.Card.IsOutput, item.Card.EffectiveId)))
        {
            var (first, card) = group.First();
            foreach (var (_, other) in group.Skip(1))
                if (other.Kind != card.Kind || other.Type != card.Type)
                    throw new InvalidDataException($"Global '{card.Name}' is used as {Describe(card)} and as {Describe(other)} in one effect. One name has one type; choose another name for one of them.");
            var others = group.Skip(1).Select(item => item.Node).ToArray();
            if (others.Length == 0 || card.Kind == GlobalGameIo.OutputSignal && card.Type is not null) continue;
            foreach (var other in others) replaced[other.Id] = first.Id;
            if (card.Kind != GlobalGameIo.InputSignal) continue;
            var keys = group.SelectMany(item => item.Node.SignalKeys ?? []).DistinctBy(key => key.Id).OrderBy(key => key.TimeSeconds)
                .Take(SignalTimeline.MaximumKeysPerNode).ToArray();
            if (keys.Length > 0) kept[first.Id] = first with { SignalKeys = keys };
            var ids = group.Select(item => item.Node.Id).ToList();
            var targets = edges.Where(edge => ids.Contains(edge.SourceNodeId) && edge.SourcePortId == "then")
                .OrderBy(edge => ids.IndexOf(edge.SourceNodeId)).ToList();
            if (targets.Count < 2) continue;
            edges.RemoveAll(targets.Contains);
            Branch(first, targets, added, edges);
        }
        if (replaced.Count == 0) return graph;
        return graph with
        {
            Nodes = [.. graph.Nodes.Where(node => !replaced.ContainsKey(node.Id)).Select(node => kept.GetValueOrDefault(node.Id) ?? node), .. added],
            Connections = edges.Select(edge => edge with
            {
                SourceNodeId = replaced.GetValueOrDefault(edge.SourceNodeId, edge.SourceNodeId),
                TargetNodeId = replaced.GetValueOrDefault(edge.TargetNodeId, edge.TargetNodeId)
            }).ToArray()
        };
    }

    private static string Describe(GlobalGameIoCard card) => $"an {card.Kind} ({(card.Type is { } type ? GlobalGameIo.TypeNames[type] : "no value")})";

    // A Signal pin has one destination: a Sequence (or a chain of them, 32 places each) gives the others.
    private static void Branch(GraphNodeSnapshot signal, List<GraphConnectionSnapshot> targets, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var (from, port) = (signal.Id, "then");
        for (var number = 0; targets.Count > 0; number++)
        {
            var more = targets.Count > SequenceSchema.MaximumOutputs;
            var here = targets.Take(more ? SequenceSchema.MaximumOutputs - 1 : targets.Count).ToArray();
            targets.RemoveRange(0, here.Length);
            var sequence = Create("Sequence", Derived(signal.Id, "sequence" + number), signal.Name, signal,
                new NodeParameterSnapshot(SequenceSchema.OutputCountParameter, "int", JsonSerializer.SerializeToElement(here.Length + (more ? 1 : 0))));
            nodes.Add(sequence);
            edges.Add(new(from, sequence.Id, "signal", port));
            for (var index = 0; index < here.Length; index++)
                edges.Add(here[index] with { SourceNodeId = sequence.Id, SourcePortId = SequenceSchema.OutputId(index) });
            (from, port) = (sequence.Id, SequenceSchema.OutputId(here.Length));
        }
    }

    // ---- Effect nodes ----

    /// <summary>Whether a Spawn Input or Output stands for a global card: it is no pin, and <see cref="Lift"/> connects it.</summary>
    public static bool IsBoundary(GraphNodeSnapshot node) => node.Parameters?.Any(item => item.Id == BoundaryParameter) == true;

    /// <summary>A boundary's identity across copies of the effect, or null for an ordinary one.</summary>
    public static string? BoundaryKey(GraphNodeSnapshot node) => ReadBoundary(node) is not { } boundary ? null
        : $"global:{boundary.Card.PortName}:{boundary.Role}";

    /// <summary>
    /// For a played effect's copy (EffectNodeAssets.ToTemplate): the marks for the Spawn Input or Output that a global card
    /// becomes, and for the live Spawn Input that carries an Input Signal's value.
    /// </summary>
    public static NodeParameterSnapshot BoundaryMark(GlobalGameIoCard card, bool value = false) => new(BoundaryParameter, "string",
        JsonSerializer.SerializeToElement(JsonSerializer.Serialize(new Boundary(card.Kind, card.Id, card.Name, card.Type, card.Initial, value ? ValueRole : null), Options)));

    private static Boundary? ReadBoundary(GraphNodeSnapshot node)
    {
        if (node.Parameters?.FirstOrDefault(item => item.Id == BoundaryParameter)?.Value is not { ValueKind: JsonValueKind.String } text) return null;
        Boundary? boundary = null;
        try { boundary = JsonSerializer.Deserialize<Boundary>(text.GetString()!, Options); }
        catch (JsonException) { } // reported below
        return boundary is { Name.Length: > 0, Initial: not null } && GlobalGameIo.Kinds.Contains(boundary.Kind) ? boundary
            : throw new InvalidDataException($"'{node.Name}': the global of a played effect cannot be read; open the project in the editor and save it again.");
    }

    private readonly record struct Pin(Boundary Boundary, Guid NodeId, string PortId, bool Output);

    /// <summary>
    /// Global cards of the effects that this effect plays: each becomes a card of this root, wired to the copy's hidden pin,
    /// through the Graph Groups around it. Cards of the same id are joined by <see cref="Fold"/> afterwards.
    /// </summary>
    public static GraphSnapshot Lift(GraphSnapshot graph)
    {
        if (!Needs(graph)) return graph;
        graph = Open(graph, out var pins);
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var cards = new Dictionary<(Guid Copy, string Key), GraphNodeSnapshot>();
        foreach (var pin in pins)
        {
            var card = pin.Boundary.Card;
            if (!cards.TryGetValue((pin.NodeId, card.PortName), out var node))
            {
                var definition = GraphNodeDefinition.All.Single(item => GlobalGameIoCard.KindOf(item.Kind) == card.Kind);
                node = new GraphNodeSnapshot(Derived(pin.NodeId, card.PortName), definition.Kind, card.Name, 0, 0, definition.PortType, definition.PortCategory,
                    Parameters: GlobalGameIoCard.Write(null, card));
                cards[(pin.NodeId, card.PortName)] = node;
                nodes.Add(node);
            }
            edges.Add(pin.Output ? new(pin.NodeId, node.Id, "signal", pin.PortId)
                : new(node.Id, pin.NodeId, pin.PortId, card.Kind == GlobalGameIo.InputSignal && pin.Boundary.Role is null ? "then" : "value"));
        }
        return graph with { Nodes = nodes, Connections = edges };
    }

    private static bool Needs(GraphSnapshot graph) =>
        graph.Nodes.Any(node => IsBoundary(node) || node.ChildGraph is { } child && Needs(child));

    // Makes the hidden pins of this level ordinary ones and lists them; a Graph Group hands its own up through group pins.
    private static GraphSnapshot Open(GraphSnapshot graph, out List<Pin> pins)
    {
        var found = pins = [];
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.ChildGraph is not { } child || !Needs(child)) return node;
            if (node.Kind == GraphNodeKind.SpawnableGroup && child.Nodes.Any(IsBoundary))
            {
                if (child.Nodes.Any(inner => inner.ChildGraph is { } deeper && Needs(deeper))) throw InsideGroup(node);
                return node with
                {
                    ChildGraph = child with
                    {
                        Nodes = child.Nodes.Select(inner =>
                        {
                            if (ReadBoundary(inner) is not { } boundary) return inner;
                            var output = SpawnableGroupSchema.IsSignalOutput(inner.Kind);
                            found.Add(new(boundary, node.Id, output ? SpawnableGroupSchema.OutputPortId(inner.Id) : SpawnableGroupSchema.PortId(inner.Id), output));
                            var parameters = inner.Parameters!.Where(item => item.Id != BoundaryParameter).ToArray();
                            return inner with { Parameters = parameters.Length == 0 ? null : parameters };
                        }).ToArray()
                    }
                };
            }
            if (node.Kind != GraphNodeKind.GraphGroup) throw InsideGroup(node);
            var opened = Open(child, out var inside);
            var innerNodes = opened.Nodes.ToList();
            var innerEdges = opened.Connections.ToList();
            foreach (var pin in inside)
            {
                var signal = pin.Boundary.Kind != GlobalGameIo.InputProperty && pin.Boundary.Role is null;
                var suffix = signal ? "Signal" : pin.Boundary.Type switch
                {
                    0 => "Float", 1 => "Vector2", 2 or GlobalGameIo.WorldPositionType => "Vector3", 3 => "Vector4", 4 => "Color", GlobalGameIo.MatrixType => "Matrix", _ => "Bool"
                };
                var pass = Create((pin.Output ? "GroupOutput" : "GroupInput") + suffix, Derived(node.Id, $"{pin.NodeId:D}:{pin.PortId}"), pin.Boundary.Name, node);
                innerNodes.Add(pass);
                var target = GraphNodeDefinition.All.Single(item => item.Kind == pass.Kind);
                innerEdges.Add(pin.Output ? new(pin.NodeId, pass.Id, target.InputPorts?[0].Id, pin.PortId) : new(pass.Id, pin.NodeId, pin.PortId, target.OutputPorts?[0].Id));
                found.Add(pin with { NodeId = node.Id, PortId = pin.Output ? GroupBoundarySchema.OutputPortId(pass.Id) : GroupBoundarySchema.InputPortId(pass.Id) });
            }
            return node with { ChildGraph = opened with { Nodes = innerNodes, Connections = innerEdges } };
        }).ToArray();
        return graph with { Nodes = nodes };
    }

    private static InvalidDataException InsideGroup(GraphNodeSnapshot node) => new(
        $"'{node.Name}' holds an Effect node whose effect uses Global Game I/O. That works in the effect graph and in Graph Groups, not inside a Spawnable Group yet. Move the Effect node out, or give the effect's cards the scope Effect.");

    private static GraphNodeSnapshot Create(string typeName, Guid id, string name, GraphNodeSnapshot at, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
        return new(id, definition.Kind, name, at.X, at.Y, definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
    }

    private static Guid Derived(Guid scope, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.global-game-io:{scope:D}:{role}")).AsSpan(0, 16), bigEndian: true);
}
