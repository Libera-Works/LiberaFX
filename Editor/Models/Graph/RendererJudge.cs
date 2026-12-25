using System.Numerics;
using System.Runtime.CompilerServices;
using LiberaFx.Services.Procedural;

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
/// kind of node and by the rules of <see cref="RendererNeeds"/>; the same needs are combined with the renderers' answers once. What is inside a
/// graph is remembered for that <see cref="GraphSnapshot"/> object and what its rules read from outside: an edit makes new objects only on the
/// way to the edited graph.
/// </summary>
public sealed class RendererJudge
{
    private static readonly object Gate = new();
    private static IReadOnlyList<TargetRenderer>? _list;
    private static IReadOnlyList<EngineDefinition>? _definitions;
    private static readonly List<(string[] Engines, RendererJudge? Judge)> Judges = [];

    private readonly Dictionary<IReadOnlyList<string>, RendererVerdict?[]> _verdicts = new(ReferenceEqualityComparer.Instance);
    private readonly ConditionalWeakTable<GraphSnapshot, Dictionary<string, NotDrawnInside>> _inside = [];
    private int _motion = TextureMotion.Version;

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

    /// <summary>By the kind alone, for a list of nodes that can be added. Null when a node of this kind needs nothing that a renderer can lack.</summary>
    public RendererVerdict? Of(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { } definition ? Of(definition.Needs, 0) : null;

    /// <summary>For a node where it stands: <paramref name="level"/> is the graph that holds it. Null when it needs nothing that a renderer can lack.</summary>
    public RendererVerdict? Of(GraphNodeSnapshot node, GraphSnapshot level, RendererNeedsScope scope) =>
        Of(RendererNeeds.Of(node, level, scope), scope.OffAt | FeatureLevelUse.OffAt(node, level) | scope.FluidOffAt(node, level));

    // offAt: the Feature Levels at which the node is switched off. Their renderers have nothing to draw there.
    private RendererVerdict? Of(IReadOnlyList<string> needs, int offAt)
    {
        if (needs.Count == 0) return null;
        lock (_verdicts)
        {
            if (!_verdicts.TryGetValue(needs, out var verdicts)) _verdicts.Add(needs, verdicts = new RendererVerdict?[8]);
            return verdicts[offAt] ??= Judge(needs, offAt);
        }
    }

    private RendererVerdict Judge(IReadOnlyList<string> needs, int offAt)
    {
        BigInteger missing = 0, stops = 0;
        var notDrawn = new List<(EngineFeature Feature, EngineFeatureSupport Support, TargetRendererChoice Renderer)>();
        var notes = new List<(EngineFeature Feature, EngineFeatureSupport Support, TargetRendererChoice Renderer)>();
        for (var index = 0; index < Renderers.Count; index++)
        {
            var renderer = Renderers[index];
            if (renderer.LiberaFeatureLevel is { } level && (offAt & DrawLevels.LevelBit(level)) != 0) continue;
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

    /// <summary>What is not drawn inside a node of <paramref name="level"/>. Nothing when the node itself says it already.</summary>
    public NotDrawnInside Inside(GraphNodeSnapshot node, GraphSnapshot level, RendererNeedsScope scope)
    {
        if (node.ChildGraph is not { } child) return NotDrawnInside.None;
        var inside = Inside(child, scope.Enter(node, level));
        return inside.Count != 0 && Of(node, level, scope)?.Covers(inside) == true ? NotDrawnInside.None : inside;
    }

    /// <summary>What is not drawn in a graph and below it.</summary>
    public NotDrawnInside Inside(GraphSnapshot graph, RendererNeedsScope scope)
    {
        lock (_inside)
        {
            // An answer about a texture came after the graphs around it were judged. That is rare: all are judged again.
            if (_motion != TextureMotion.Version)
            {
                _motion = TextureMotion.Version;
                _inside.Clear();
            }
            var known = _inside.GetOrCreateValue(graph);
            if (known.TryGetValue(scope.Key, out var sum)) return sum;
            Walked++;
            sum = NotDrawnInside.None;
            foreach (var node in graph.Nodes) sum = sum.Plus(WithItself(node, graph, scope));
            return known[scope.Key] = sum;
        }
    }

    /// <summary>A node and what is inside it.</summary>
    public NotDrawnInside WithItself(GraphNodeSnapshot node, GraphSnapshot level, RendererNeedsScope scope)
    {
        var inside = Inside(node, level, scope);
        return Of(node, level, scope) is { IsNotDrawn: true } own ? new NotDrawnInside(1, own.Missing, own.Stops).Plus(inside) : inside;
    }

    /// <summary>The nodes that <see cref="Inside(GraphSnapshot, RendererNeedsScope)"/> counts, in the order of the graphs: the path of each, with the node at its end.</summary>
    public IEnumerable<IReadOnlyList<Guid>> Paths(GraphSnapshot graph, IReadOnlyList<Guid> path, RendererNeedsScope scope) =>
        Found(graph, path, scope).Select(found => found.Path);

    /// <summary>The same nodes with their answers.</summary>
    public IEnumerable<NotDrawnNode> Found(GraphSnapshot graph, IReadOnlyList<Guid> path, RendererNeedsScope scope)
    {
        if (Inside(graph, scope).Count == 0) yield break;
        foreach (var node in graph.Nodes)
            foreach (var found in Found(node, graph, path, scope)) yield return found;
    }

    /// <summary>The node itself when it is not drawn, then the ones inside it. <paramref name="path"/>: the way to <paramref name="level"/>, the graph that holds the node.</summary>
    public IEnumerable<NotDrawnNode> Found(GraphNodeSnapshot node, GraphSnapshot level, IReadOnlyList<Guid> path, RendererNeedsScope scope, bool itself = true)
    {
        IReadOnlyList<Guid> own = [.. path, node.Id];
        if (itself && Of(node, level, scope) is { IsNotDrawn: true } verdict) yield return new(own, node, verdict);
        if (node.ChildGraph is not { } child || Inside(node, level, scope).Count == 0) yield break;
        foreach (var found in Found(child, own, scope.Enter(node, level))) yield return found;
    }
}

/// <summary>A node that a checked renderer does not draw. <paramref name="Path"/>: its owners from the root of the effect, and the node at the end.</summary>
public sealed record NotDrawnNode(IReadOnlyList<Guid> Path, GraphNodeSnapshot Node, RendererVerdict Verdict);
