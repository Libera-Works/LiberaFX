using System.Numerics;
using System.Runtime.CompilerServices;

namespace LiberaFx.Models.Graph;

/// <summary>What the renderers of a list do with one node: <paramref name="Support"/> is their common answer for <paramref name="Feature"/>.</summary>
public sealed record RendererAnswer(EngineFeature Feature, EngineFeatureSupport Support, IReadOnlyList<TargetRendererChoice> Renderers);

/// <summary>
/// The checked renderers' answers for a kind of node. Bit n stands for the judge's renderer n: in <paramref name="Missing"/> it does not
/// draw the node, in <paramref name="Stops"/> it does not start the effect because of it.
/// </summary>
/// <param name="NotDrawn">Why, one entry per renderer: its worst answer. Empty when every renderer draws it.</param>
/// <param name="Notes">Limits, and what nobody has checked. They never make a node grey.</param>
public sealed record RendererVerdict(BigInteger Missing, BigInteger Stops, IReadOnlyList<RendererAnswer> NotDrawn, IReadOnlyList<RendererAnswer> Notes)
{
    public bool IsNotDrawn => !Missing.IsZero;

    /// <summary>What is inside a node says nothing new when the node itself is missing in the same renderers, for the same consequence.</summary>
    internal bool Covers(NotDrawnInside inside) => (inside.Missing & ~Missing).IsZero && (inside.Stops & ~Stops).IsZero;
}

/// <summary>How many nodes below a graph are not drawn somewhere, and in which renderers.</summary>
public sealed record NotDrawnInside(int Count, BigInteger Missing, BigInteger Stops)
{
    public static NotDrawnInside None { get; } = new(0, BigInteger.Zero, BigInteger.Zero);
    internal NotDrawnInside Plus(NotDrawnInside other) => other.Count == 0 ? this : Count == 0 ? other
        : new(Count + other.Count, Missing | other.Missing, Stops | other.Stops);
}

/// <summary>
/// #391 (docs/design/target-renderers.md §§3, 7, 8): which nodes of an effect the project's checked renderers do not draw. It decides by the
/// kind of node; the needs of a kind and the renderers' answers are combined once. What is inside a graph is remembered for that
/// <see cref="GraphSnapshot"/> object: an edit makes new objects only on the way to the edited graph.
/// </summary>
public sealed class RendererJudge
{
    private static readonly object Gate = new();
    private static IReadOnlyList<TargetRenderer>? _list;
    private static IReadOnlyList<EngineDefinition>? _definitions;
    private static readonly List<(string[] Engines, RendererJudge? Judge)> Judges = [];

    private readonly Dictionary<IReadOnlyList<string>, RendererVerdict> _verdicts = new(ReferenceEqualityComparer.Instance);
    private readonly ConditionalWeakTable<GraphSnapshot, NotDrawnInside> _inside = [];

    internal RendererJudge(IReadOnlyList<TargetRendererChoice> renderers) => Renderers = renderers;

    public IReadOnlyList<TargetRendererChoice> Renderers { get; }

    /// <summary>How many graphs were walked, not looked up (the tests count them).</summary>
    internal int Walked { get; private set; }

    /// <summary>The judge for an effect with these target engines, or null when no renderer of theirs is checked. The same choice gives the same object.</summary>
    public static RendererJudge? For(IReadOnlyList<string> engines)
    {
        var list = TargetRenderers.Current;
        if (list.Count == 0) return null;
        lock (Gate)
        {
            if (!ReferenceEquals(_list, list) || !ReferenceEquals(_definitions, EngineTargets.Definitions))
            {
                (_list, _definitions) = (list, EngineTargets.Definitions);
                Judges.Clear();
            }
            foreach (var known in Judges)
                if (known.Engines.SequenceEqual(engines)) return known.Judge;
            var renderers = TargetRenderers.For(engines);
            var judge = renderers.Count == 0 ? null : new RendererJudge(renderers);
            Judges.Add(([.. engines], judge));
            return judge;
        }
    }

    /// <summary>Null when a node of this kind needs nothing that a renderer can lack.</summary>
    public RendererVerdict? Of(GraphNodeKind kind)
    {
        if (GraphNodeDefinition.Find(kind)?.Needs is not { Count: > 0 } needs) return null;
        lock (_verdicts)
        {
            if (!_verdicts.TryGetValue(needs, out var verdict)) _verdicts.Add(needs, verdict = Judge(needs));
            return verdict;
        }
    }

    private RendererVerdict Judge(IReadOnlyList<string> needs)
    {
        BigInteger missing = 0, stops = 0;
        var notDrawn = new List<(EngineFeature Feature, EngineFeatureSupport Support, TargetRendererChoice Renderer)>();
        var notes = new List<(EngineFeature Feature, EngineFeatureSupport Support, TargetRendererChoice Renderer)>();
        for (var index = 0; index < Renderers.Count; index++)
        {
            var renderer = Renderers[index];
            var answers = needs.Select(id => (Feature: EngineFeatures.Find(id)!, Support: renderer.Renderer!.Support(id), Renderer: renderer)).ToArray();
            // One reason is enough: the one that stops the effect, else the first.
            var worst = answers.Where(answer => answer.Support.Is == EngineFeatureSupport.No)
                .OrderBy(answer => answer.Support.Then == EngineFeatureSupport.EffectDoesNotStart ? 0 : 1).Take(1).ToArray();
            if (worst.Length == 0)
            {
                notes.AddRange(answers.Where(answer => answer.Support.Is is EngineFeatureSupport.Limited or EngineFeatureSupport.NotKnown));
                continue;
            }
            notDrawn.AddRange(worst);
            missing |= BigInteger.One << index;
            if (worst[0].Support.Then == EngineFeatureSupport.EffectDoesNotStart) stops |= BigInteger.One << index;
        }
        // Renderers with the same consequence and the same reason share an entry.
        static IReadOnlyList<RendererAnswer> Group(List<(EngineFeature Feature, EngineFeatureSupport Support, TargetRendererChoice Renderer)> answers) =>
            [.. answers.GroupBy(answer => (answer.Feature.Id, answer.Support.Is, answer.Support.Then, answer.Support.Why))
                .Select(group => new RendererAnswer(group.First().Feature, group.First().Support, [.. group.Select(answer => answer.Renderer)]))];
        return new(missing, stops, Group(notDrawn), Group(notes));
    }

    /// <summary>The renderers of a mask, in the order of the settings.</summary>
    public IReadOnlyList<TargetRendererChoice> In(BigInteger mask) => [.. Renderers.Where((_, index) => !(mask >> index).IsEven)];

    /// <summary>What is not drawn inside a node. Nothing when the node itself says it already.</summary>
    public NotDrawnInside Inside(GraphNodeSnapshot node) => Inside(node.Kind, node.ChildGraph);

    public NotDrawnInside Inside(GraphNodeKind kind, GraphSnapshot? child)
    {
        if (child is null) return NotDrawnInside.None;
        var inside = Inside(child);
        return inside.Count != 0 && Of(kind)?.Covers(inside) == true ? NotDrawnInside.None : inside;
    }

    /// <summary>What is not drawn in a graph and below it.</summary>
    public NotDrawnInside Inside(GraphSnapshot graph)
    {
        if (_inside.TryGetValue(graph, out var known)) return known;
        Walked++;
        var sum = NotDrawnInside.None;
        foreach (var node in graph.Nodes) sum = sum.Plus(WithItself(node));
        _inside.AddOrUpdate(graph, sum);
        return sum;
    }

    /// <summary>A node and what is inside it.</summary>
    public NotDrawnInside WithItself(GraphNodeSnapshot node)
    {
        var inside = Inside(node);
        return Of(node.Kind) is { IsNotDrawn: true } own ? new NotDrawnInside(1, own.Missing, own.Stops).Plus(inside) : inside;
    }

    /// <summary>The nodes that <see cref="Inside(GraphSnapshot)"/> counts, in the order of the graphs: the path of each, with the node at its end.</summary>
    public IEnumerable<IReadOnlyList<Guid>> Paths(GraphSnapshot graph, IReadOnlyList<Guid> path)
    {
        if (Inside(graph).Count == 0) yield break;
        foreach (var node in graph.Nodes)
            foreach (var found in Paths(node, path)) yield return found;
    }

    /// <summary>The node itself when it is not drawn, then the ones inside it. <paramref name="path"/>: the graph that holds the node.</summary>
    public IEnumerable<IReadOnlyList<Guid>> Paths(GraphNodeSnapshot node, IReadOnlyList<Guid> path, bool itself = true)
    {
        IReadOnlyList<Guid> own = [.. path, node.Id];
        if (itself && Of(node.Kind) is { IsNotDrawn: true }) yield return own;
        if (node.ChildGraph is not { } child || Inside(node).Count == 0) yield break;
        foreach (var found in Paths(child, own)) yield return found;
    }
}
