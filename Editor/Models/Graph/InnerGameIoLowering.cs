using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #369 R4 (docs/design/root-as-spawnable.md §8.5, header flag 8192): a value that goes from a running instance up to its
/// parent. With <paramref name="SignalNodeId"/> it is written just before that Signal reaches the parent, from the instance
/// that fired; without, after each step from the youngest running instance.
/// </summary>
public sealed record SpawnableValueRoute(Guid SourceContainerId, Guid SourceNodeId, Guid TargetNodeId, int Width, Guid? SignalNodeId);

/// <summary>
/// Game I/O and Current Camera cards inside Graph Groups, Spawnable Groups and Effect nodes (root-as-spawnable.md §8). The
/// runtime has ports at the root only, so a compile moves each card up to the root and wires it in: <see cref="Lift"/> one
/// graph at a time through Group and Spawn Inputs and Outputs, <see cref="Values"/> where a value leaves a Spawnable Group.
/// Owner Matrix has its own way (<see cref="OwnerMatrixLowering"/>), and Instance Game I/O stays in its group.
/// </summary>
public static class InnerGameIoLowering
{
    // On a Spawn Output (Signal) and on the Group Output with its value: the same text, so that they are found together
    // also in an Effect node's copy, whose ids are new.
    private const string PairParameter = "gameIoPair";
    // On a card or Group Output whose Matrix comes from a Spawnable Group: its rows are written, not computed.
    private const string WrittenParameter = "gameIoWritten";
    // #290: on an Output Signal whose position comes from Spawnable Groups (its wires are routes by then).
    private const string PositionParameter = "gameIoPosition";
    public const string PositionPort = "position";
    private const string BindingEnum = "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65";

    public static bool IsCard(GraphNodeKind kind) => GameIoSchema.IsNode(kind) && !GameIoSchema.IsInstanceNode(kind) && !OwnerMatrixLowering.IsNode(kind);

    /// <summary>The places a card may be in besides the root: directly in a Graph Group or a Spawnable Group.</summary>
    public static bool IsPlace(GraphNodeKind? owner) => owner == GraphNodeKind.GraphGroup || owner == GraphNodeKind.SpawnableGroup;

    public static GraphSnapshot Lower(GraphSnapshot graph, out IReadOnlyList<SpawnableValueRoute> routes) => Values(Lift(graph), out routes);

    // ---- Up to the root ----

    /// <summary>Every card below the root goes to the root.</summary>
    public static GraphSnapshot Lift(GraphSnapshot graph) => Lift(graph, node => IsCard(node.Kind) || IsDiscontinuity(node.Kind));

    /// <summary>#377: Owner Discontinuity stands at the root of an effect, so below the root it is that of a placed effect:
    /// the owner that jumps is the one of the effect the game plays.</summary>
    public static bool IsDiscontinuity(GraphNodeKind kind) => kind.Value == LiberaFx.Converter.Cpu.OwnerDiscontinuityLowering.Kind;

    /// <summary>The cards that become pins of an Effect node; global cards and Current Camera stay where they are, because
    /// the effect that is played in the end moves them.</summary>
    public static GraphSnapshot LiftPins(GraphSnapshot graph) =>
        Lift(graph, node => IsCard(node.Kind) && node.Kind.Value != "CurrentCamera" && !GlobalGameIoCard.IsGlobal(node));

    private static GraphSnapshot Lift(GraphSnapshot graph, Func<GraphNodeSnapshot, bool> takes) =>
        // A value that a use of the group gives the card goes with it: the group does not have the card afterwards.
        Needs(graph, takes) ? Level(GroupExposedItems.Materialize(graph, takes), takes, isRoot: true) : graph;

    private static bool Needs(GraphSnapshot graph, Func<GraphNodeSnapshot, bool> takes) =>
        graph.Nodes.Any(node => IsPlace(node.Kind) && node.ChildGraph is { } child && (child.Nodes.Any(takes) || Needs(child, takes)));

    // The groups of this graph first, so their cards arrive here and go on from here.
    private static GraphSnapshot Level(GraphSnapshot graph, Func<GraphNodeSnapshot, bool> takes, bool isRoot)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var arrived = new List<GraphNodeSnapshot>();
        for (var index = 0; index < nodes.Count; index++)
        {
            var group = nodes[index];
            if (!IsPlace(group.Kind) || group.ChildGraph is not { } child) continue;
            if (Needs(child, takes)) child = Level(child, takes, isRoot: false);
            else if (!child.Nodes.Any(takes)) continue;
            else child = Merge(child, takes, null);
            nodes[index] = group with { ChildGraph = Hoist(group, child, takes, arrived, edges) };
        }
        nodes.AddRange(arrived);
        var own = isRoot ? graph.Nodes.Where(takes).Select(node => node.Id).ToHashSet() : [];
        return Merge(graph with { Nodes = nodes, Connections = edges }, takes, isRoot ? own : null);
    }

    // Moves the cards of a group's graph to the graph around it; boundaries of the group take their places.
    private static GraphSnapshot Hoist(GraphNodeSnapshot group, GraphSnapshot child, Func<GraphNodeSnapshot, bool> takes,
        List<GraphNodeSnapshot> arrived, List<GraphConnectionSnapshot> outer)
    {
        var spawnable = group.Kind == GraphNodeKind.SpawnableGroup;
        if (spawnable) child = Place(group, child, takes, outer);
        var cards = child.Nodes.Where(takes).ToDictionary(node => node.Id);
        var nodes = child.Nodes.Where(node => !cards.ContainsKey(node.Id)).ToList();
        var boundaries = new Dictionary<(Guid Card, string Port, bool Out), (Guid Id, string? Port)>();
        (Guid Id, string? Port) Boundary(GraphNodeSnapshot card, string port, bool output)
        {
            if (boundaries.TryGetValue((card.Id, port, output), out var found)) return found;
            var definition = GameIoSchema.Effective(GraphNodeDefinition.Find(card.Kind)!, card.Parameters);
            var type = output ? definition.InputPorts!.Single(item => item.Id == port).PortType : definition.OutputPorts!.Single(item => item.Id == port).PortType;
            type ??= definition.PortType;
            var parameters = new List<NodeParameterSnapshot>();
            if (spawnable && !output && type != "Signal") parameters.Add(new("bindingMode", BindingEnum, JsonSerializer.SerializeToElement(1)));
            if (spawnable && !output && type == "Matrix") parameters.Add(SpawnInputMatrixLowering.FullMark);
            if (spawnable && output && card.Kind.Value == "OutputSignal" && (IsPlaced(child, card) || GameIoSchema.SignalValueType(GraphNodeDefinition.Find(card.Kind)!, card.Parameters) is not null))
                parameters.Add(PairMark(card.Id));
            if (spawnable && EffectNodeSchema.IsEffect(group) && EffectPlaceLowering.MarkOf(card, port) is { } world) parameters.Add(world); // #396
            var signalValue = port == "value" && (card.Kind.Value is "InputSignal" or "OutputSignal");
            var label = Name(card) + (port is "then" or "signal" || port == "value" && !signalValue ? "" : ": " + port);
            var made = Create((spawnable ? "Spawn" : "Group") + (output ? "Output" : "Input") + Suffix(type), Derived(group.Id, card.Id, port), label, card, parameters);
            nodes.Add(made);
            var ports = GraphNodeDefinition.Find(made.Kind)!;
            if (output) outer.Add(new(group.Id, card.Id, port, SpawnableGroupSchema.OutputPortId(made.Id))); // a Graph Group names its pins alike
            else outer.Add(new(card.Id, group.Id, SpawnableGroupSchema.PortId(made.Id), port));
            return boundaries[(card.Id, port, output)] = (made.Id, output ? ports.InputPorts?[0].Id : ports.OutputPorts?.FirstOrDefault()?.Id);
        }
        var edges = child.Connections.Select(edge =>
        {
            if (cards.TryGetValue(edge.SourceNodeId, out var source))
            {
                var from = Boundary(source, edge.SourcePortId ?? "value", output: false);
                edge = edge with { SourceNodeId = from.Id, SourcePortId = from.Port };
            }
            if (cards.TryGetValue(edge.TargetNodeId, out var target))
            {
                var to = Boundary(target, edge.TargetPortId ?? "value", output: true);
                edge = edge with { TargetNodeId = to.Id, TargetPortId = to.Port };
            }
            return edge;
        }).ToArray();
        arrived.AddRange(child.Nodes.Where(node => cards.ContainsKey(node.Id)).Select(node => node with { X = group.X, Y = group.Y }));
        return child with { Nodes = nodes, Connections = edges };
    }

    // An Output Signal in a Spawnable Group that has an Instance Matrix is sent from there, unless it has a position of its own.
    private static GraphSnapshot Place(GraphNodeSnapshot group, GraphSnapshot child, Func<GraphNodeSnapshot, bool> takes, IReadOnlyList<GraphConnectionSnapshot> outer)
    {
        var cards = child.Nodes.Where(node => takes(node) && node.Kind.Value == "OutputSignal" && !IsPlaced(child, node)).ToArray();
        var matrix = EffectNodeSchema.MatrixInput(child); // of an Effect node; without a wire it is the owner's, as outside
        var pin = matrix is null ? InstanceMatrixLowering.PortId : SpawnableGroupSchema.PortId(matrix.Id);
        if (cards.Length == 0 || !outer.Any(edge => edge.TargetNodeId == group.Id && edge.TargetPortId == pin)) return child;
        var nodes = child.Nodes.ToList();
        var edges = child.Connections.ToList();
        if (matrix is null) nodes.Add(matrix = Create(InstanceMatrixLowering.KindName, Derived(group.Id, group.Id, "matrix"), "Instance Matrix", cards[0], []));
        var position = PositionOf(matrix, nodes, edges);
        edges.AddRange(cards.Select(card => position with { TargetNodeId = card.Id, TargetPortId = PositionPort }));
        return child with { Nodes = nodes, Connections = edges };
    }

    /// <summary>Adds what gives the position of a node's Matrix; the wire from it has no end yet.</summary>
    public static GraphConnectionSnapshot PositionOf(GraphNodeSnapshot matrix, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        // The point (0, 0, 0): unlike Decompose Transform, also right for a matrix with a scale of 0.
        var point = Create("TransformPoint", Derived(matrix.Id, matrix.Id, PositionPort), matrix.Name, matrix, []);
        nodes.Add(point);
        var definition = GraphNodeDefinition.Find(point.Kind)!;
        edges.Add(new(matrix.Id, point.Id, definition.InputPorts!.First(port => port.PortType == "Matrix").Id, GraphNodeDefinition.Find(matrix.Kind)!.OutputPorts?.FirstOrDefault()?.Id));
        return new(point.Id, Guid.Empty, null, definition.OutputPorts?.FirstOrDefault()?.Id);
    }

    /// <summary>Whether something is wired into the position of an Output Signal.</summary>
    public static bool IsPlaced(GraphSnapshot graph, GraphNodeSnapshot card) => graph.Connections.Any(edge => edge.TargetNodeId == card.Id && edge.TargetPortId == PositionPort);

    // One name is one entry (§8.3). authored: the root's own cards, of which two with one name stay two, so that the ports
    // refuse them as before; null inside a group.
    private static GraphSnapshot Merge(GraphSnapshot graph, Func<GraphNodeSnapshot, bool> takes, IReadOnlySet<Guid>? authored)
    {
        var groups = new List<IReadOnlyList<GraphNodeSnapshot>>();
        foreach (var cards in graph.Nodes.Where(takes).GroupBy(Key).Where(cards => cards.Count() > 1).Select(cards => cards.ToArray()))
        {
            var first = cards[0];
            if (cards.FirstOrDefault(card => Describe(card) != Describe(first)) is { } other)
                throw new InvalidDataException($"Game I/O '{Name(first)}' is used as {Describe(first)} ('{first.Name}') and as {Describe(other)} ('{other.Name}') in one effect. One name has one kind and one type; choose another name for one of them.");
            // #424: the game sets one value under this name, so it has one to start with.
            if (cards.FirstOrDefault(card => !SameStart(card, first)) is { } start)
                throw new InvalidDataException($"Input Property '{Name(first)}' starts at {StartText(first)} on '{first.Name}' and at {StartText(start)} on '{start.Name}'. Give its cards the same Initial value, or choose another name for one of them.");
            var global = GlobalGameIoCard.IsGlobal(first);
            // Global cards at the root are joined by GlobalGameIoLowering.Fold; two of the root's own cards stay an error.
            if (authored is not null && (global || cards.Count(card => authored.Contains(card.Id)) > 1)) continue;
            // An Output Signal with a value or a position: each card has its own, so they stay apart until the root.
            var placed = first.Kind.Value == "OutputSignal" ? cards.Count(card => IsPlaced(graph, card)) : 0;
            if (first.Kind.Value == "OutputSignal" && authored is null && (placed > 0 || GameIoSchema.SignalValueType(GraphNodeDefinition.Find(first.Kind)!, first.Parameters) is not null)) continue;
            var ids = cards.Select(card => card.Id).ToHashSet();
            var values = graph.Connections.Where(edge => ids.Contains(edge.TargetNodeId) && (edge.TargetPortId ?? "value") == "value").ToArray();
            // An Output Signal's value travels with its Signal, so one wire outside of Spawnable Groups may join theirs.
            var own = values.Count(edge => !ComesFromSpawnable(graph, edge));
            if (values.Length > 1 && own > (first.Kind.Value == "OutputSignal" ? 1 : 0))
                throw new InvalidDataException($"Game I/O '{Name(first)}' gets its value in several places ({string.Join(", ", cards.Select(card => $"'{card.Name}'"))}). " + (first.Kind.Value == "OutputSignal"
                    ? "Outside of Spawnable Groups only one card can give it a value; choose another name for one of them."
                    : "Only cards inside Spawnable Groups can share an Output Property; choose another name for one of them."));
            // The same for the position, and a card without one would send that of the other.
            var places = placed == 0 ? 0 : graph.Connections.Count(edge => ids.Contains(edge.TargetNodeId) && edge.TargetPortId == PositionPort && !ComesFromSpawnable(graph, edge));
            if (places > 1 || places == 1 && placed < cards.Length)
                throw new InvalidDataException($"Game I/O '{Name(first)}' is sent from several places ({string.Join(", ", cards.Select(card => $"'{card.Name}'"))}), and one of the cards has a position of its own. Outside of Spawnable Groups the cards of one name share one position; choose another name for one of them.");
            groups.Add(cards);
        }
        return groups.Count == 0 ? graph : GlobalGameIoLowering.Join(graph, groups);
    }

    private static bool SameStart(GraphNodeSnapshot left, GraphNodeSnapshot right) => StartText(left) == StartText(right);

    private static string StartText(GraphNodeSnapshot card)
    {
        if (!IsProperty(card)) return "";
        var value = GameIoSchema.InitialValue(card) ?? GameIoSchema.Effective(GraphNodeDefinition.Find(card.Kind)!, card.Parameters)
            .Parameters.FirstOrDefault(item => item.Id == "initialValue")?.DefaultValue;
        if (value is not { } start) return "nothing";
        // As numbers: 1 and 1.0 are the same value.
        return start.ValueKind == JsonValueKind.Array ? $"({string.Join(", ", start.EnumerateArray().Select(Number))})" : Number(start);
        static string Number(JsonElement item) => item.ValueKind == JsonValueKind.Number ? item.GetDouble().ToString("R", System.Globalization.CultureInfo.InvariantCulture) : item.ToString();
    }

    private static bool IsProperty(GraphNodeSnapshot card) => card.Kind == GraphNodeKind.InputProperty && !GlobalGameIoCard.IsGlobal(card);

    // Kind and type, as the message says them.
    private static string Describe(GraphNodeSnapshot card)
    {
        if (card.Kind.Value == "CurrentCamera") return "a Current Camera";
        if (IsDiscontinuity(card.Kind)) return "an Owner Discontinuity";
        var definition = GraphNodeDefinition.Find(card.Kind)!;
        var type = card.Kind.Value is "InputSignal" or "OutputSignal"
            ? GameIoSchema.SignalValuePropertyIndex(definition, card.Parameters)
            : GameIoSchema.ValueTypeValue(definition, card.Parameters) is { } value && value.TryGetInt32(out var number) ? number : null;
        return $"an {definition.Name} ({(type is >= 0 and <= GlobalGameIo.WorldPositionType ? GlobalGameIo.TypeNames[type.Value] : "no value")})";
    }

    private static string Key(GraphNodeSnapshot card) =>
        card.Kind.Value == "CurrentCamera" ? "camera:" + GameIoSchema.CameraView(card) : IsDiscontinuity(card.Kind) ? "discontinuity" :
        GlobalGameIoCard.Read(card) is { Name.Length: > 0 } global ? "global:" + global.PortName :
        Text(card) is { Length: > 0 } name && !GlobalGameIoCard.IsGlobal(card) ? "name:" + name : "id:" + card.Id;

    private static string Text(GraphNodeSnapshot card) =>
        (card.Parameters?.FirstOrDefault(item => item.Id == "name")?.Value ?? GraphNodeDefinition.Find(card.Kind)?.Parameters?.FirstOrDefault(item => item.Id == "name")?.DefaultValue)
        is { ValueKind: JsonValueKind.String } value ? value.GetString()! : "";

    private static string Name(GraphNodeSnapshot card) => Text(card) is { Length: > 0 } name ? name : card.Name;

    // ---- Values out of a Spawnable Group ----

    /// <summary>The marks of a Signal and its value on an Effect node's copy (EffectNodeAssets.ToTemplate).</summary>
    public static NodeParameterSnapshot PairMark(Guid card) => new(PairParameter, "string", JsonSerializer.SerializeToElement(card.ToString("N")));

    public static bool IsWritten(GraphNodeSnapshot node) => node.Parameters?.Any(item => item.Id == WrittenParameter) == true;
    public static NodeParameterSnapshot WrittenMark { get; } = new(WrittenParameter, "bool", JsonSerializer.SerializeToElement(true));

    /// <summary>
    /// A wire from a Spawnable Group's value output to an output card, or to a Group Output of the Spawnable Group around it,
    /// becomes a route: the runtime writes the value there. The end of the wire is a value of its own from then on, so it
    /// keeps what was written last. Wires to a sibling Spawnable Group stay (they are read when the instance ends).
    /// </summary>
    public static GraphSnapshot Values(GraphSnapshot graph, out IReadOnlyList<SpawnableValueRoute> routes)
    {
        var found = new List<SpawnableValueRoute>();
        routes = found;
        if (!HasValues(graph)) return graph;
        var root = new Scope(graph, null, null);
        Split(root);
        Route(root, found);
        Unmark(root);
        return root.Build();
    }

    private static bool HasValues(GraphSnapshot graph) => graph.Nodes.Any(node => IsPlace(node.Kind) && node.ChildGraph is { } child &&
        (node.Kind == GraphNodeKind.SpawnableGroup && child.Nodes.Any(item => Pair(item) is not null) ||
         node.Kind == GraphNodeKind.SpawnableGroup && graph.Connections.Any(edge => IsValueOutput(node, edge) &&
             graph.Nodes.FirstOrDefault(target => target.Id == edge.TargetNodeId)?.Kind != GraphNodeKind.SpawnableGroup) || HasValues(child)));

    // The value of an Effect node's output Signal that has a wire in its own graph and values of groups in it: the runtime
    // tells the two apart at the root only, so the Signals of the groups leave by an output of their own, to the same places.
    private static void Split(Scope scope)
    {
        foreach (var child in scope.Children.Values) Split(child);
        if (scope.Owner?.Kind != GraphNodeKind.SpawnableGroup) return;
        foreach (var signal in scope.Nodes.Where(node => SpawnableGroupSchema.IsSignalOutput(node.Kind) && Pair(node) is not null).ToArray())
        {
            // The value, the position (#290), or both.
            var values = scope.Nodes.Where(node => SpawnableGroupSchema.IsOutput(node.Kind) && Pair(node) == Pair(signal)).Select(node =>
            {
                var wires = scope.Edges.Where(edge => edge.TargetNodeId == node.Id).ToArray();
                return (Node: node, Wires: wires, Theirs: wires.Where(edge => Origin(scope, edge) is not null).ToArray());
            }).ToArray();
            if (values.All(value => value.Theirs.Length == 0) || values.All(value => value.Theirs.Length == value.Wires.Length)) continue;
            var from = values.SelectMany(value => value.Theirs).Select(edge => Origin(scope, edge)!.Value).ToArray();
            var signals = scope.Edges.Where(edge => edge.TargetNodeId == signal.Id && Origin(scope, edge) is { } origin &&
                from.Any(item => item.Group == origin.Group && Pair(item.Output) == Pair(origin.Output))).ToArray();
            var mark = PairMark(Derived(signal.Id, signal.Id, "groups"));
            foreach (var (output, moved) in values.Select(value => (value.Node, value.Theirs)).Append((signal, signals)))
            {
                var copy = output with { Id = Derived(output.Id, signal.Id, "groups"), Parameters = [.. output.Parameters!.Where(item => item.Id != PairParameter), mark] };
                scope.Nodes.Add(copy);
                foreach (var edge in moved) scope.Edges[scope.Edges.IndexOf(edge)] = edge with { TargetNodeId = copy.Id };
                // Theirs too when the groups bring none of this one.
                if (moved.Length == 0) scope.Edges.AddRange(scope.Edges.Where(edge => edge.TargetNodeId == output.Id).Select(edge => edge with { TargetNodeId = copy.Id }).ToArray());
                var outer = scope.Parent!.Edges;
                outer.AddRange(outer.Where(edge => edge.SourceNodeId == scope.Owner.Id && edge.SourcePortId == SpawnableGroupSchema.OutputPortId(output.Id))
                    .Select(edge => edge with { SourcePortId = SpawnableGroupSchema.OutputPortId(copy.Id) }).ToArray());
            }
        }
    }

    // The output of a Spawnable Group that a wire begins at, directly or through Graph Groups.
    private static (Scope Group, GraphNodeSnapshot Output)? Origin(Scope scope, GraphConnectionSnapshot edge)
    {
        if (!scope.Children.TryGetValue(edge.SourceNodeId, out var child) ||
            child.Nodes.FirstOrDefault(node => (SpawnableGroupSchema.IsOutput(node.Kind) || SpawnableGroupSchema.IsSignalOutput(node.Kind) ||
                GroupBoundarySchema.IsOutput(node.Kind)) && SpawnableGroupSchema.OutputPortId(node.Id) == edge.SourcePortId) is not { } output) return null;
        if (child.Owner!.Kind == GraphNodeKind.SpawnableGroup) return (child, output);
        var inside = child.Edges.Where(inner => inner.TargetNodeId == output.Id).ToArray();
        return inside.Length == 1 ? Origin(child, inside[0]) : null;
    }

    private static void Route(Scope scope, List<SpawnableValueRoute> routes)
    {
        foreach (var child in scope.Children.Values) Route(child, routes); // inner scopes first
        foreach (var group in scope.Children.Values.Where(child => child.Owner!.Kind == GraphNodeKind.SpawnableGroup))
            foreach (var output in group.Nodes.Where(node => SpawnableGroupSchema.IsOutput(node.Kind)).ToArray())
                foreach (var edge in scope.Edges.Where(edge => edge.SourceNodeId == group.Owner!.Id && edge.SourcePortId == SpawnableGroupSchema.OutputPortId(output.Id)).ToArray())
                {
                    var ends = new List<(Scope Scope, GraphNodeSnapshot Node, bool IsPosition)>();
                    if (!Follow(scope, edge, ends)) continue;
                    foreach (var (at, target, isPosition) in ends)
                    {
                        var signal = Signal(scope, group, output, at, target);
                        if (signal is null && Pair(output) is not null) continue; // the group never fires it, so nobody gets the value
                        AddRoutes(routes, group.Owner!.Id, output, target, isPosition, signal);
                        if (isPosition) at.Replace(target.Id, node => WithPosition(node, signal is null ? SignalPosition.Always : SignalPosition.Travelling));
                        // An Output Signal sends the value that came with the Signal, and that of its own wire for the other Signals.
                        var own = at.Edges.Any(other => other.TargetNodeId == target.Id && (isPosition ? other.TargetPortId == PositionPort : other.TargetPortId is "value" or "a") &&
                            !ComesFromSpawnable(at.Current(), other) && Origin(at, other) is null); // Origin: the outputs that Split made
                        if (own && (signal is null || target.Kind.Value != "OutputSignal"))
                            throw new InvalidDataException($"'{target.Name}' gets its value from the Spawnable Group '{group.Owner.Name}' and from its own graph. Choose one of them.");
                        if (!own && output.PortType == "Matrix" && !IsWritten(at.Nodes.Single(node => node.Id == target.Id)))
                            at.Replace(target.Id, node => node with { Parameters = [.. node.Parameters ?? [], WrittenMark] });
                    }
                }
    }

    // Two copies of one effect must be alike when the package shares their bodies.
    private static void Unmark(Scope scope)
    {
        foreach (var child in scope.Children.Values) Unmark(child);
        foreach (var node in scope.Nodes.Where(node => Pair(node) is not null).ToArray())
        {
            var rest = node.Parameters!.Where(parameter => parameter.Id != PairParameter).ToArray();
            scope.Replace(node.Id, item => item with { Parameters = rest.Length == 0 ? null : rest });
        }
    }

    // Takes the wire away if everything at its end can be written; a Graph Group on the way passes it on.
    private static bool Follow(Scope scope, GraphConnectionSnapshot edge, List<(Scope, GraphNodeSnapshot, bool)> ends)
    {
        var target = scope.Nodes.Single(node => node.Id == edge.TargetNodeId);
        var isPosition = target.Kind.Value == "OutputSignal" && edge.TargetPortId == PositionPort;
        if (IsCard(target.Kind) && target.Kind.Value is "OutputProperty" or "OutputSignal" && edge.TargetPortId == "value" || isPosition || SpawnableGroupSchema.IsOutput(target.Kind))
        {
            ends.Add((scope, target, isPosition));
            scope.Edges.Remove(edge);
            return true;
        }
        if (!GroupBoundarySchema.IsOutput(target.Kind) || scope.Owner?.Kind != GraphNodeKind.GraphGroup || scope.Parent is not { } parent) return false;
        var on = parent.Edges.Where(next => next.SourceNodeId == scope.Owner.Id && next.SourcePortId == GroupBoundarySchema.OutputPortId(target.Id)).ToArray();
        if (on.Length == 0) return false;
        var all = true;
        foreach (var next in on) all &= Follow(parent, next, ends);
        if (all) scope.Edges.Remove(edge);
        return all;
    }

    // The Signal that a value belongs to: the one with the same mark, or the only one of the group wired to the same card.
    private static Guid? Signal(Scope scope, Scope group, GraphNodeSnapshot output, Scope at, GraphNodeSnapshot target)
    {
        if (Pair(output) is { } pair) return group.Nodes.SingleOrDefault(node => SpawnableGroupSchema.IsSignalOutput(node.Kind) && Pair(node) == pair)?.Id;
        // The card, or the Signal pin beside the value pin that an Effect node's copy has for it.
        var card = target.Kind.Value == "OutputSignal" ? target.Id : Pair(target) is { } mark
            ? at.Nodes.SingleOrDefault(node => SpawnableGroupSchema.IsSignalOutput(node.Kind) && Pair(node) == mark)?.Id : null;
        if (card is null || at != scope) return null;
        var signals = group.Nodes.Where(node => SpawnableGroupSchema.IsSignalOutput(node.Kind) && scope.Edges.Any(edge =>
            edge.SourceNodeId == group.Owner!.Id && edge.SourcePortId == SpawnableGroupSchema.OutputPortId(node.Id) && edge.TargetNodeId == card)).ToArray();
        return signals.Length <= 1 ? signals.SingleOrDefault()?.Id
            : throw new InvalidDataException($"Several Signals of the Spawnable Group '{group.Owner!.Name}' lead to '{target.Name}', which takes one value from it. Give each Signal its own card.");
    }

    private static void AddRoutes(List<SpawnableValueRoute> routes, Guid container, GraphNodeSnapshot output, GraphNodeSnapshot target, bool isPosition, Guid? signal)
    {
        var card = isPosition ? GameIoSchema.SignalPositionNodeId(target.Id) : target.Kind.Value == "OutputSignal" ? GameIoSchema.SignalValueNodeId(target.Id) : target.Id;
        if (output.PortType != "Matrix")
        {
            routes.Add(new(container, output.Id, card, SpawnableGroupSchema.InputWidth(output.PortType), signal));
            return;
        }
        for (var row = 0; row < 4; row++)
            routes.Add(new(container, SpawnInputMatrixLowering.OutputRowId(output.Id, row), SpawnableGroupSchema.IsOutput(target.Kind)
                ? SpawnInputMatrixLowering.OutputRowId(target.Id, row) : GraphTypedMatrixLowering.OutputRowId(card, row), 4, signal));
    }

    /// <summary>What a card's position from Spawnable Groups gives, when it has no wire of its own.</summary>
    public static SignalPosition PositionOf(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(item => item.Id == PositionParameter)?.Value is { } value ? (SignalPosition)value.GetInt32() : SignalPosition.None;

    private static GraphNodeSnapshot WithPosition(GraphNodeSnapshot card, SignalPosition kind) => PositionOf(card) == SignalPosition.Always ? card : card with
    {
        Parameters = [.. (card.Parameters ?? []).Where(item => item.Id != PositionParameter), new(PositionParameter, "int", JsonSerializer.SerializeToElement((int)kind))]
    };

    private static string? Pair(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(item => item.Id == PairParameter)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;

    private static bool IsValueOutput(GraphNodeSnapshot group, GraphConnectionSnapshot edge) => edge.SourceNodeId == group.Id &&
        group.ChildGraph!.Nodes.Any(node => SpawnableGroupSchema.IsOutput(node.Kind) && SpawnableGroupSchema.OutputPortId(node.Id) == edge.SourcePortId);

    /// <summary>An output whose value travels with a Signal: an Output Signal, or what an Effect node's copy has for its value.</summary>
    public static bool IsSignalValue(GraphNodeSnapshot node) => node.Kind.Value == "OutputSignal" || SpawnableGroupSchema.IsOutput(node.Kind) && Pair(node) is not null;

    /// <summary>Whether a wire's value leaves a Spawnable Group, directly or through Graph Groups.</summary>
    public static bool ComesFromSpawnable(GraphSnapshot graph, GraphConnectionSnapshot edge)
    {
        if (graph.Nodes.FirstOrDefault(node => node.Id == edge.SourceNodeId) is not { ChildGraph: { } child } source) return false;
        if (source.Kind == GraphNodeKind.SpawnableGroup)
            return child.Nodes.Any(node => SpawnableGroupSchema.IsOutput(node.Kind) && SpawnableGroupSchema.OutputPortId(node.Id) == edge.SourcePortId);
        if (source.Kind != GraphNodeKind.GraphGroup) return false;
        var inside = child.Nodes.Where(node => GroupBoundarySchema.IsOutput(node.Kind) && GroupBoundarySchema.OutputPortId(node.Id) == edge.SourcePortId)
            .SelectMany(node => child.Connections.Where(inner => inner.TargetNodeId == node.Id)).ToArray();
        return inside.Length > 0 && inside.All(inner => ComesFromSpawnable(child, inner));
    }

    // A graph and its groups while wires are taken out of several of them.
    private sealed class Scope
    {
        private readonly GraphSnapshot _graph;
        public Scope(GraphSnapshot graph, GraphNodeSnapshot? owner, Scope? parent)
        {
            (_graph, Owner, Parent, Nodes, Edges) = (graph, owner, parent, graph.Nodes.ToList(), graph.Connections.ToList());
            Children = graph.Nodes.Where(node => IsPlace(node.Kind) && node.ChildGraph is not null).ToDictionary(node => node.Id, node => new Scope(node.ChildGraph!, node, this));
        }
        public GraphNodeSnapshot? Owner { get; }
        public Scope? Parent { get; }
        public List<GraphNodeSnapshot> Nodes { get; }
        public List<GraphConnectionSnapshot> Edges { get; }
        public Dictionary<Guid, Scope> Children { get; }
        public void Replace(Guid id, Func<GraphNodeSnapshot, GraphNodeSnapshot> change)
        {
            var index = Nodes.FindIndex(node => node.Id == id);
            Nodes[index] = change(Nodes[index]);
        }
        public GraphSnapshot Current() => _graph with { Nodes = Nodes, Connections = Edges };
        public GraphSnapshot Build() => _graph with
        {
            Nodes = Nodes.Select(node => Children.TryGetValue(node.Id, out var child) ? node with { ChildGraph = child.Build() } : node).ToArray(),
            Connections = Edges.ToArray()
        };
    }

    // ---- Nodes ----

    private static string Suffix(string type) => type switch
    {
        "FloatX2" => "Vector2", "FloatX3" => "Vector3", "FloatX4" => "Vector4",
        "Float" or "Bool" or "Color" or "Matrix" or "Signal" => type,
        _ => throw new InvalidDataException($"Game I/O cannot carry {type} values into a group.")
    };

    private static GraphNodeSnapshot Create(string typeName, Guid id, string name, GraphNodeSnapshot at, IReadOnlyList<NodeParameterSnapshot> parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
        return new(id, definition.Kind, name, at.X, at.Y, definition.PortType, definition.PortCategory, Parameters: parameters.Count == 0 ? null : parameters);
    }

    private static Guid Derived(Guid group, Guid card, string port) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.inner-game-io:{group:D}:{card:D}:{port}")).AsSpan(0, 16), bigEndian: true);
}
