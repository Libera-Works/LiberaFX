using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;

namespace LiberaFx.Models.Graph;

/// <summary>#562: why a node does not run on the GPU, as a key and its names. The editor shows the key's text, a compile error the English one.</summary>
public sealed record RunsOnReason(string Key, params string[] Names)
{
    public string TextKey => "RunsOn.Why." + Key;
    public string English => string.Format(System.Globalization.CultureInfo.InvariantCulture, RunsOnProblems.Texts[Key], [.. Names]);
}

/// <summary>
/// #562 (docs/design/cpu-gpu-parity.md §4): what does not run when a Particle card is switched to the GPU, found without compiling the effect.
/// What sits in the card itself comes from the places of the nodes (<see cref="NodeAvailability"/>); here is what one card means for another.
/// </summary>
public static class RunsOnProblems
{
    public static readonly IReadOnlyDictionary<string, string> Texts = new Dictionary<string, string>(StringComparer.Ordinal)
    {
        ["Kernel"] = "{0}",
        ["Node"] = "it has no form for the GPU.",
        ["Type"] = "it carries {0} values.",
        ["Signal"] = "Signals run on the CPU only. What it starts does not happen; the rest plays.",
        ["Output"] = "it gives a value to the Effect Graph.",
        ["Renderer"] = "it draws CPU particles only.",
        ["Events"] = "'{0}' counts the events of this card on the CPU. Run '{0}' on the GPU too.",
        ["LateEvents"] = "it counts the points of '{0}' some frames late, while the particles read the newest ones. Add Events so far into the Requested total instead.",
        ["LineVelocity"] = "the Field '{0}' needs the velocity of its lines, which it reads from CPU particles only.",
        ["FieldLines"] = "the lines '{0}' are made of a Field, which needs a CPU particle beside it.",
        ["LineBounds"] = "'{0}' draws its lines with automatic bounds. Give that renderer fixed bounds."
    };

    /// <summary>Why the node of a problem in a card on the GPU does not run there; null in every other place.</summary>
    public static RunsOnReason? Reason(NodeAvailabilityProblem problem)
    {
        if (problem.Reason is { } known) return known;
        if (problem.Why is not null || problem.Place != NodePlace.GpuCard && !NodePlaces.IsGpuStage(problem.Place)) return null;
        var kind = problem.Node.Kind;
        if (CpuParticleSchema.IsOutput(kind) && !CpuParticleSchema.Name(kind).EndsWith("Signal", StringComparison.Ordinal)) return new("Output");
        if (problem.SignalOnly) return new("Signal");
        if (GraphNodeDefinition.Find(kind) is { RendererTarget: "Cpu" }) return new("Renderer");
        return problem.PortType is { } type ? new("Type", GraphNodeDefinition.DisplayPortType(type)) : new("Node");
    }

    /// <summary>The Render Graph of a card on the GPU is one of the GPU's: what does not run there runs on the CPU.</summary>
    private static RunsOnReason? InRenderGraph(GraphSnapshot root, NodeAvailabilityProblem problem)
    {
        if (problem.Place != NodePlace.GpuRender || problem.Why is not null) return null;
        var graph = root;
        foreach (var id in problem.Path)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == id) is not { } owner) return null;
            if (RunsOnSetting.OnGpu(owner)) return problem.PortType is { } type ? new("Type", GraphNodeDefinition.DisplayPortType(type)) : new("Node");
            if (owner.ChildGraph is not { } child) return null;
            graph = child;
        }
        return null;
    }

    /// <summary>Everything that does not run on the GPU in the document, each with its reason. The kernels of a card are asked only when nothing else is wrong in it.</summary>
    public static IReadOnlyList<(NodeAvailabilityProblem Problem, RunsOnReason Reason)> All(GraphSnapshot root)
    {
        if (!RunsOnSetting.Uses(root)) return [];
        var found = NodeAvailability.Problems(root, NodePlace.Effect, []).Concat(Across(root))
            .Select(problem => (Problem: problem, Reason: (Reason(problem) ?? InRenderGraph(root, problem))!)).Where(item => item.Reason is not null).ToList();
        foreach (var (card, path, error) in RunsOnLowering.Refused(root))
        {
            if (found.Any(item => !item.Problem.Plays && item.Problem.Path.Contains(card.Id))) continue;
            var (node, at, start) = (card, path, $"'{card.Name}' cannot run on the GPU: ");
            var text = error.Message;
            var other = NodeAvailability.TryGetNode(error, out var id, out var owners) && id != card.Id;
            if (other && At(root, owners, id) is { } user && NodeContent.Is(user.Kind))
            {
                // The card whose content has the line: who shows the problem names the card, and the text the line.
                (node, at) = (user, owners);
                text = text.Replace(start, "", StringComparison.Ordinal);
                var named = $"'{node.Name}' (";
                if (text.StartsWith(named, StringComparison.Ordinal) && text.IndexOf("): ", StringComparison.Ordinal) is > 0 and var end) text = text[named.Length..end] + text[(end + 1)..];
            }
            else if (other && CodeText.Find(card.ChildGraph, id) is { } line)
            {
                // The line of a Code node: who shows the problem says which one it is.
                (node, at) = (line.Node, [.. path, card.Id, .. line.Path.SkipLast(1)]);
                start += $"'{line.Card.Name}', line {line.Place.Line}: ";
            }
            if (text.StartsWith(start, StringComparison.Ordinal)) text = text[start.Length..];
            var reason = new RunsOnReason("Kernel", text);
            found.Add((new(node, at, NodePlace.Effect, null) { Reason = reason }, reason));
        }
        return found;
    }

    private static GraphNodeSnapshot? At(GraphSnapshot? graph, IReadOnlyList<Guid> path, Guid id)
    {
        foreach (var owner in path) graph = graph?.Nodes.FirstOrDefault(node => node.Id == owner)?.ChildGraph;
        return graph?.Nodes.FirstOrDefault(node => node.Id == id);
    }

    /// <summary>What the cards on the GPU take away from other cards of the document. Fast without such a card.</summary>
    public static IReadOnlyList<NodeAvailabilityProblem> Across(GraphSnapshot root)
    {
        var problems = new List<NodeAvailabilityProblem>();
        Effect(root, [], problems);
        return problems;
    }

    private sealed record Card(GraphNodeSnapshot Node, IReadOnlyList<Guid> Path, NodePlace Place, bool OnGpu);

    private static void Effect(GraphSnapshot effect, IReadOnlyList<Guid> path, List<NodeAvailabilityProblem> problems)
    {
        var cards = new List<Card>();
        var nodes = new List<(GraphNodeSnapshot Node, GraphSnapshot Graph)>();
        void Collect(GraphSnapshot graph, IReadOnlyList<Guid> at, NodePlace place)
        {
            foreach (var node in graph.Nodes)
            {
                nodes.Add((node, graph));
                if (CpuParticleSchema.IsContainer(node.Kind)) cards.Add(new(node, at, place, RunsOnSetting.OnGpu(node)));
                if (node.ChildGraph is not { } child) continue;
                if (EffectNodeSchema.IsEffect(node)) Effect(child, [.. at, node.Id], problems); // its names are its own
                else Collect(child, [.. at, node.Id], NodeAvailability.ChildPlace(node, place));
            }
        }
        Collect(effect, path, NodePlace.Effect);
        if (!cards.Any(card => card.OnGpu)) return;

        void Add(Card card, string key, params string[] names)
        {
            var reason = new RunsOnReason(key, names);
            if (!problems.Any(known => known.Node.Id == card.Node.Id && known.Reason is { } other && other.English == reason.English))
                problems.Add(new(card.Node, card.Path, card.Place, null) { Reason = reason });
        }

        Events(cards, nodes, Add, problems);
        Lines(cards, nodes, Add);
    }

    private static void Events(List<Card> cards, List<(GraphNodeSnapshot Node, GraphSnapshot Graph)> nodes, Action<Card, string, string[]> add, List<NodeAvailabilityProblem> problems)
    {
        // Point Set Output by name → the particle system whose Event Points it holds.
        var sources = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (node, graph) in nodes)
            if (node.Kind.Value == PointSetTable.OutputKind && Upstream(graph, node).FirstOrDefault(item => item.Kind.Value == "PointSetEvents") is { } events)
                sources[TopologyLayer.Text(node, "name")] = TopologyLayer.Text(events, "system");
        if (sources.Count == 0) return;
        foreach (var reader in cards)
        {
            if (reader.Node.ChildGraph is not { } child || ParticleEmission.Stage(child) is not { ChildGraph: { } emission } stage) continue;
            foreach (var count in emission.Nodes.Where(node => node.Kind.Value is PointSetCountBinding.Kind or EventBurstLowering.BurstKind))
            {
                var set = TopologyLayer.Text(count, "pointSet");
                if (!sources.TryGetValue(set, out var system) || cards.FirstOrDefault(card => card.OnGpu && card.Node.Name == system) is not { } source) continue;
                var soFar = count.Kind.Value == EventBurstLowering.BurstKind || TopologyLayer.Text(count, "domain") == "events";
                if (soFar && !reader.OnGpu) add(source, "Events", [reader.Node.Name]);
                if (!soFar && reader.OnGpu)
                    problems.Add(new(count, [.. reader.Path, reader.Node.Id, stage.Id], NodePlace.Emission, null) { Reason = new("LateEvents", set), Plays = true });
            }
        }
    }

    private static void Lines(List<Card> cards, List<(GraphNodeSnapshot Node, GraphSnapshot Graph)> nodes, Action<Card, string, string[]> add)
    {
        // Topology by name → the name of what it is made of, or the card whose own Topology it is.
        var made = new List<(string Topology, string Source, Card? Owner)>();
        var owned = new HashSet<Guid>();
        foreach (var card in cards)
            foreach (var topology in ParticleConnect.Topologies(card.Node))
            {
                owned.UnionWith((topology.ChildGraph?.Nodes ?? []).Select(node => node.Id));
                made.AddRange(ParticleConnect.Names(topology).Select(name => (name, "", (Card?)card)));
            }
        foreach (var (node, graph) in nodes)
            if (node.Kind == TopologyLayer.OutputKind && !owned.Contains(node.Id))
                made.AddRange(Upstream(graph, node).Where(item => item.Kind == TopologyLayer.SourceKind)
                    .Select(item => TopologyLayer.Text(item, TopologyLayer.SourceParameter)).Where(source => source.Length > 0)
                    .Select(source => (TopologyLayer.Text(node, TopologyLayer.OutputParameter), source,
                        cards.FirstOrDefault(card => TopologyLayer.Text(card.Node, TopologyLayer.ProducerParameter) == source))));
        if (made.Count == 0) return;
        var fields = nodes.Where(item => LiberaFx.Converter.Cpu.WorldFieldTable.IsFieldKind(item.Node.Kind.Value)).Select(item => item.Node.Name).ToHashSet(StringComparer.Ordinal);
        foreach (var (node, graph) in nodes)
        {
            if (node.Kind.Value == "WorldFieldLineVelocity")
                foreach (var line in made.Where(line => line.Owner is { OnGpu: true } && line.Topology == TopologyLayer.Text(node, "topology")))
                    add(line.Owner!, "LineVelocity", [node.Name]);
            if (!RibbonRendererSchema.Is(node.Kind)) continue;
            foreach (var line in made.Where(line => line.Topology == TopologyLayer.Text(node, TopologyLayer.DrawParameter)))
            {
                var inCard = cards.Any(card => card.OnGpu && card.Node.ChildGraph == graph);
                if (line.Owner is { OnGpu: true } && !inCard && Automatic(node)) add(line.Owner, "LineBounds", [node.Name]);
                if (line.Owner is null && fields.Contains(line.Source) && cards.All(card => card.OnGpu)) add(cards[0], "FieldLines", [line.Topology]);
            }
        }
    }

    // A renderer that says nothing has the bounds of its definition, as the compiler reads it.
    private static bool Automatic(GraphNodeSnapshot renderer) =>
        (renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == RendererBounds.ModeParameterId)?.Value ??
            GraphNodeDefinition.Find(renderer.Kind)?.Parameters.FirstOrDefault(parameter => parameter.Id == RendererBounds.ModeParameterId)?.DefaultValue)
        is { ValueKind: JsonValueKind.String } mode && mode.GetString() == RendererBounds.Auto;

    private static IEnumerable<GraphNodeSnapshot> Upstream(GraphSnapshot graph, GraphNodeSnapshot node)
    {
        var seen = new HashSet<Guid> { node.Id };
        var next = new Queue<Guid>([node.Id]);
        while (next.TryDequeue(out var id))
            foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id && seen.Add(edge.SourceNodeId)))
                if (graph.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId) is { } source)
                {
                    yield return source;
                    next.Enqueue(source.Id);
                }
    }
}
