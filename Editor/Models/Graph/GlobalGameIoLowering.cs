using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #290 (docs/design/global-game-io.md §3): what a compile does with an effect's global cards. <see cref="Refresh"/> takes names,
/// types and initial values from the project's list, <see cref="InnerGameIoLowering.Lift"/> brings the cards inside groups and
/// Effect nodes to the root, and <see cref="Fold"/> joins the cards of one id, so any number of them is one port.
/// </summary>
public static class GlobalGameIoLowering
{
    /// <param name="routes">The values that leave Spawnable Groups (<see cref="InnerGameIoLowering.Values"/>).</param>
    public static GraphSnapshot Lower(GraphSnapshot graph, out IReadOnlyList<SpawnableValueRoute> routes) =>
        InnerGameIoLowering.Values(Fold(InnerGameIoLowering.Lift(Refresh(graph))), out routes);

    /// <summary>Whether the effect has a global card, at the root or in a group.</summary>
    public static bool HasGlobals(GraphSnapshot graph) => Cards(graph).Any();

    /// <summary>The global cards of the root and of the groups in it, Effect nodes included.</summary>
    public static IEnumerable<GraphNodeSnapshot> Cards(GraphSnapshot graph) => graph.Nodes.Where(GlobalGameIoCard.IsGlobal)
        .Concat(graph.Nodes.Where(node => InnerGameIoLowering.IsPlace(node.Kind) && node.ChildGraph is not null).SelectMany(node => Cards(node.ChildGraph!)));

    // ---- The project's list ----

    /// <summary>
    /// The global cards as the project's list has them: a known id takes the entry's name, type and initial value, a
    /// provisional name that is in the list takes its id. What does not fit stays as it is and is told by <paramref name="problems"/>:
    /// a card whose wires do not fit the entry's new type keeps its old one, all others follow the list.
    /// </summary>
    /// <param name="misfit">The text for such cards, from their globals and types (the editor's language); English without it.</param>
    public static GraphSnapshot Refresh(GraphSnapshot graph, out IReadOnlyList<string> problems, Func<string, string>? misfit = null)
    {
        var found = new List<string>();
        problems = found;
        if (!HasGlobals(graph)) return graph;
        var retyped = new SortedDictionary<int, GlobalGameIoEntry>(); // by the card's place in the visit
        var kept = new SortedDictionary<int, GlobalGameIoEntry>();
        var visited = 0;
        bool? typed = null;
        var result = Build();
        while (retyped.Count > 0 && !Fits(result))
        {
            // One wrong wire must not hold back the other globals: each card is tried without the wires of the others.
            var wrong = retyped.ToArray().Where(item => !Fits(Build(item.Key))).ToArray();
            foreach (var (place, entry) in wrong.Length > 0 ? wrong : retyped.ToArray()) kept[place] = entry;
            result = Build();
        }
        if (kept.Count > 0)
        {
            var names = string.Join(", ", kept.Values.Select(entry => $"'{entry.Name}' ({entry.Type ?? "no value"})").Distinct(StringComparer.Ordinal));
            found.Add(misfit?.Invoke(names) ?? $"The project's list gave a global another type, and the wires of its card do not fit: {names}. The card keeps the old type. Pick the global again on the card, then connect it.");
        }
        return result;

        GraphSnapshot Build(int? only = null)
        {
            (visited, var before) = (0, retyped.ToArray());
            found.Clear();
            retyped.Clear();
            var built = Visit(graph, only);
            if (only is null) return built;
            retyped.Clear();
            foreach (var (place, entry) in before) retyped[place] = entry;
            return built;
        }
        bool Fits(GraphSnapshot candidate)
        {
            typed ??= Passes(GraphTypeDiagnostics.Validate, graph); // a wrong type elsewhere in the effect is not the list's fault
            return Passes(GraphValidator.Validate, candidate) && (typed == false || Passes(GraphTypeDiagnostics.Validate, candidate));
        }
        static bool Passes(Action<GraphSnapshot> check, GraphSnapshot candidate)
        {
            try { check(candidate); }
            catch (InvalidDataException) { return false; }
            return true;
        }
        GraphSnapshot Visit(GraphSnapshot scope, int? only)
        {
            var same = true;
            var (mine, others) = (Guid.Empty, new HashSet<Guid>());
            var nodes = scope.Nodes.Select(node =>
            {
                var fresh = InnerGameIoLowering.IsPlace(node.Kind) && node.ChildGraph is { } child && HasGlobals(child)
                    ? Visit(child, only) is var inner && ReferenceEquals(inner, child) ? node : node with { ChildGraph = inner } : Card(node, ref mine, others, only);
                same &= ReferenceEquals(fresh, node);
                return fresh;
            }).ToArray();
            if (same) return scope;
            return only is null || others.Count == 0 ? scope with { Nodes = nodes } : scope with
            {
                Nodes = nodes,
                Connections = scope.Connections.Where(edge => edge.SourceNodeId == mine || edge.TargetNodeId == mine ||
                    !(edge.SourcePortId == "value" && others.Contains(edge.SourceNodeId)) && !(edge.TargetPortId == "value" && others.Contains(edge.TargetNodeId))).ToArray()
            };
        }
        GraphNodeSnapshot Card(GraphNodeSnapshot node, ref Guid mine, HashSet<Guid> others, int? only)
        {
            var place = visited++;
            if (GlobalGameIoCard.Read(node) is not { } card) return node;
            if (Problem(card) is { } problem) { found.Add($"'{node.Name}': {problem}"); return node; }
            if (card.Entry is not { } entry) return node;
            var parameters = GlobalGameIoCard.Use(node.Parameters, entry);
            if (ReferenceEquals(parameters, node.Parameters)) return node;
            if (entry.TypeIndex != card.Type)
            {
                if (kept.ContainsKey(place)) return node;
                retyped[place] = entry;
                if (place == only) mine = node.Id;
                else others.Add(node.Id);
            }
            return node with { Parameters = parameters };
        }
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
        return Cards(Refresh(graph, out _)).Select(GlobalGameIoCard.Read).OfType<GlobalGameIoCard>().Where(card => card.IsProvisional && card.Name.Length > 0)
            .Select(card => $"Global {(card.IsOutput ? "output" : "input")} '{card.Name}' is not in the project's list, so the game cannot use it. Register it in the project, then export again.")
            .Distinct(StringComparer.Ordinal).ToArray();
    }

    private static string TypeName(GlobalGameIoCard card) => card.Type is { } type ? GlobalGameIo.TypeNames[type] : "a Signal without a value";

    // ---- One port per id ----

    /// <summary>
    /// The cards of one id become one card. Input Signals that lead to several places go through a Sequence, in the order of
    /// the cards in the effect. Output Signals with a value or a position stay apart: each has its own (ports /2, /3, … of one id).
    /// </summary>
    public static GraphSnapshot Fold(GraphSnapshot graph)
    {
        if (!graph.Nodes.Any(GlobalGameIoCard.IsGlobal)) return graph;
        var cards = graph.Nodes.Select(node => (Node: node, Card: GlobalGameIoCard.Read(node))).Where(item => item.Card is not null)
            .Select(item => (item.Node, Card: item.Card!)).ToArray();
        foreach (var (node, card) in cards)
        {
            if (card.Name.Length == 0) throw new InvalidDataException($"'{node.Name}' is a global card without a name. Pick a global of the project, or type a name.");
            GlobalGameIo.RequireName(card.Name);
        }
        var groups = new List<IReadOnlyList<GraphNodeSnapshot>>();
        foreach (var group in cards.GroupBy(item => (item.Card.IsOutput, item.Card.EffectiveId)))
        {
            var (_, card) = group.First();
            foreach (var (_, other) in group.Skip(1))
                if (other.Kind != card.Kind || other.Type != card.Type)
                    throw new InvalidDataException($"Global '{card.Name}' is used as {Describe(card)} and as {Describe(other)} in one effect. One name has one type; choose another name for one of them.");
            if (group.Count() > 1 && (card.Kind != GlobalGameIo.OutputSignal || card.Type is null && !group.Any(item => InnerGameIoLowering.IsPlaced(graph, item.Node)))) groups.Add(group.Select(item => item.Node).ToArray());
        }
        return groups.Count == 0 ? graph : Join(graph, groups);
    }

    /// <summary>
    /// The cards of each group become its first card, which takes the wires of all. An Input Signal that then leads to several
    /// places goes through a Sequence, in the order of the cards.
    /// </summary>
    internal static GraphSnapshot Join(GraphSnapshot graph, IReadOnlyList<IReadOnlyList<GraphNodeSnapshot>> groups)
    {
        var replaced = new Dictionary<Guid, Guid>();
        var kept = new Dictionary<Guid, GraphNodeSnapshot>();
        var added = new List<GraphNodeSnapshot>();
        var edges = graph.Connections.ToList();
        foreach (var group in groups)
        {
            var first = group[0];
            foreach (var other in group.Skip(1)) replaced[other.Id] = first.Id;
            if (first.Kind != GraphNodeKind.InputSignal) continue;
            var keys = group.SelectMany(node => node.SignalKeys ?? []).DistinctBy(key => key.Id).OrderBy(key => key.TimeSeconds)
                .Take(SignalTimeline.MaximumKeysPerNode).ToArray();
            if (keys.Length > 0) kept[first.Id] = first with { SignalKeys = keys };
            var ids = group.Select(node => node.Id).ToList();
            var targets = edges.Where(edge => ids.Contains(edge.SourceNodeId) && edge.SourcePortId == "then")
                .OrderBy(edge => ids.IndexOf(edge.SourceNodeId)).ToList();
            if (targets.Count < 2) continue;
            edges.RemoveAll(targets.Contains);
            Branch(first, targets, added, edges);
        }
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

    private static GraphNodeSnapshot Create(string typeName, Guid id, string name, GraphNodeSnapshot at, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
        return new(id, definition.Kind, name, at.X, at.Y, definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
    }

    private static Guid Derived(Guid scope, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.global-game-io:{scope:D}:{role}")).AsSpan(0, 16), bigEndian: true);
}
