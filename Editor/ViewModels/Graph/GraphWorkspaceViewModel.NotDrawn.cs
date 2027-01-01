using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.ViewModels.Graph;

// #391 (docs/design/target-renderers.md §7): nodes that a checked renderer does not draw are grey, and so are the owners of such nodes, with
// their number. That is no error: nothing here is a problem of the graph.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>Who judges this effect's nodes; null while the project checks no renderer of the effect's engines. Views with cards of their own
    /// refresh when it changes.</summary>
    public RendererJudge? RendererJudge { get; private set; }

    // By the owner that was clicked: the node that was shown last. In the document, because a jump changes the graph on the canvas.
    private readonly Dictionary<Guid, Guid> _lastNotDrawn = [];

    private void RefreshNotDrawn(GraphSnapshot level)
    {
        var judge = RendererJudge.For(EngineTargets.Effective(_document._rootSnapshot));
        if (judge is null && RendererJudge is null)
        {
            foreach (var node in Nodes) node.NotDrawn = NotDrawnState.Of(null, NotOnGpuAt(node.Id));
            return;
        }
        var nodes = judge is null ? null : level.Nodes.ToDictionary(node => node.Id);
        var scope = judge is null ? RendererNeedsScope.Empty : NeedsScope(_document._rootSnapshot);
        foreach (var node in Nodes) node.NotDrawn = NotDrawnState.Of(judge is null ? null : NotDrawnState.Of(judge, nodes![node.Id], level, scope, node.IsEffectNode), NotOnGpuAt(node.Id));
        if (!ReferenceEquals(judge, RendererJudge))
        {
            RendererJudge = judge;
            OnPropertyChanged(nameof(RendererJudge));
        }
        NotDrawnRefreshed?.Invoke();
    }

    /// <summary>For a menu: a new node of this kind, or a new renderer in this render-target slot. It can be added all the same.</summary>
    internal NotDrawnState? NotDrawnKind(GraphNodeDefinition definition, string? slot = null, IReadOnlyList<NodeParameterSnapshot>? parameters = null)
    {
        if (RendererJudge is not { } judge) return null;
        var node = new GraphNodeSnapshot(Guid.Empty, definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: slot is null ? parameters
            : [new(RenderTargets.ParameterId, "", System.Text.Json.JsonSerializer.SerializeToElement(slot))]);
        return NotDrawnState.Of(judge, node, new([node], []), RendererNeedsScope.Empty) is { IsNotDrawn: true } state ? state : null;
    }

    /// <summary>For a menu: a group asset, by the nodes inside it.</summary>
    internal NotDrawnState? NotDrawnGroup(GraphSnapshot graph) =>
        RendererJudge is { } judge ? NotDrawnState.Create(judge, null, judge.Inside(graph, RendererNeedsScope.Of(graph))) : null;

    /// <summary>Every node of the effect that is not drawn somewhere, for the Problems panel: made when it is asked for, never by an edit.</summary>
    internal IReadOnlyList<GraphNotDrawnViewModel> NotDrawnEverywhere()
    {
        if (RendererJudge is not { } judge) return [];
        var root = _document.CreateSnapshot();
        return [.. judge.Found(root, [], RendererNeedsScope.Of(root)).Select(found => new GraphNotDrawnViewModel(Names(root, found.Path),
            NotDrawnState.Create(judge, found.Verdict, NotDrawnInside.None)!.Text, () => _document.ShowNotDrawn(root, Reachable(root, found.Path))))];
    }

    private static string Names(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var names = new List<string>();
        GraphSnapshot? level = root;
        foreach (var id in path)
        {
            if (level?.Nodes.FirstOrDefault(node => node.Id == id) is not { } node) break;
            names.Add(node.Name);
            level = node.ChildGraph;
        }
        return string.Join(" / ", names);
    }

    /// <summary>The answers were made again: after an edit, another choice of renderers, or Core's answer for a texture.</summary>
    internal event Action? NotDrawnRefreshed;

    // What the nodes of the open graph need from outside it.
    private RendererNeedsScope NeedsScope(GraphSnapshot root) => RendererNeedsScope.At(root, _graphPath);

    /// <summary>The answer for a renderer inside a node of the open graph, whose card is on a page of its own.</summary>
    internal NotDrawnState? NotDrawnRenderer(GraphNodeViewModel owner, GraphNodeSnapshot renderer)
    {
        if (RendererJudge is not { } judge || owner.ChildGraph is not { } child) return null;
        var level = CreateCurrentSnapshot();
        return level.Nodes.FirstOrDefault(node => node.Id == owner.Id) is not { } node ? null
            : NotDrawnState.Of(judge, renderer, child, NeedsScope(_document._rootSnapshot).Enter(node, level));
    }

    /// <summary>For a tile that stands for graphs without a card: <paramref name="nodes"/> are their nodes, each with the graph that holds it and the way there.</summary>
    internal (NotDrawnState? State, Action Open) NotDrawnTile(GraphSnapshot? root, Guid key, IEnumerable<(IReadOnlyList<Guid> Path, GraphSnapshot Level, GraphNodeSnapshot Node)> nodes)
    {
        if (RendererJudge is not { } judge || root is null) return (null, () => { });
        var all = nodes.Select(item => (item.Path, item.Level, item.Node, Scope: RendererNeedsScope.At(root, item.Path))).ToArray();
        return (NotDrawnState.Create(judge, null, all.Aggregate(NotDrawnInside.None, (sum, item) => sum.Plus(judge.WithItself(item.Node, item.Level, item.Scope)))),
            () => OpenNextNotDrawn(key, all.SelectMany(item => judge.Found(item.Node, item.Level, item.Path, item.Scope)).Select(found => found.Path)));
    }

    /// <summary>One card of the Connect of the particle that is open; it stands for a graph no canvas shows.</summary>
    internal (NotDrawnState? State, Action Open) NotDrawnInConnect(GraphNodeSnapshot card)
    {
        var root = RendererJudge is null ? null : _document.CreateSnapshot();
        var stage = root is null ? null : GraphAt(root, _graphPath)?.Nodes.FirstOrDefault(node => node.Kind == GraphLayers.ParticleConnectKind);
        return NotDrawnTile(root, card.Id, stage is null ? [] : Below([.. _graphPath, stage.Id], card));
    }

    // The tiles of the root page need keys of their own.
    private static readonly Guid AttributeTile = new("391a0000-0000-4000-8000-000000000001"), EffectTile = new("391a0000-0000-4000-8000-000000000002"),
        WorldFieldTile = new("391a0000-0000-4000-8000-000000000003"), WorldTopologyTile = new("391a0000-0000-4000-8000-000000000004"),
        LocalFieldTile = new("391a0000-0000-4000-8000-000000000005"), LocalTopologyTile = new("391a0000-0000-4000-8000-000000000006");

    /// <summary>The cards and tiles of the root page, by name.</summary>
    internal IReadOnlyDictionary<string, (NotDrawnState? State, Action Open)> NotDrawnTiles()
    {
        var root = RendererJudge is null ? null : _document.CreateSnapshot();
        var scopes = root is null ? [] : LocalFieldScopeTree().DepthFirst().ToArray();
        IEnumerable<(IReadOnlyList<Guid>, GraphSnapshot, GraphNodeSnapshot)> Layer(GraphLayer layer) => root is null ? [] : Below([], GraphLayers.Find(root, layer));
        return new Dictionary<string, (NotDrawnState? State, Action Open)>
        {
            ["Attribute"] = NotDrawnTile(root, AttributeTile, Layer(GraphLayer.Attribute)),
            ["Effect"] = NotDrawnTile(root, EffectTile, root is null ? [] : root.Nodes.Where(node => !GraphLayers.IsHidden(node.Kind)).Select(node => ((IReadOnlyList<Guid>)[], root, node))),
            ["WorldField"] = NotDrawnTile(root, WorldFieldTile, Layer(GraphLayer.Field)),
            ["WorldTopology"] = NotDrawnTile(root, WorldTopologyTile, Layer(GraphLayer.Topology)),
            ["LocalField"] = NotDrawnTile(root, LocalFieldTile, scopes.SelectMany(scope => Below(scope.GraphPath, scope.Container))),
            ["LocalTopology"] = NotDrawnTile(root, LocalTopologyTile, scopes.SelectMany(scope => Below(scope.GraphPath, scope.TopologyContainer)))
        };
    }

    private static IEnumerable<(IReadOnlyList<Guid> Path, GraphSnapshot Level, GraphNodeSnapshot Node)> Below(IReadOnlyList<Guid> path, GraphNodeSnapshot? container) =>
        container?.ChildGraph?.Nodes.Select(node => ((IReadOnlyList<Guid>)[.. path, container.Id], container.ChildGraph, node)) ?? [];

    /// <summary>Shows the next node inside <paramref name="owner"/> that is not drawn; an Effect node opens its file.</summary>
    internal void OpenNextNotDrawn(GraphNodeViewModel owner)
    {
        if (Nodes.Contains(owner) && NotOnGpuAt(owner.Id) is { Inside.Count: > 0 } gpu)
        {
            OpenNextNotDrawn(owner.Id, gpu.Inside.Select(item => item.Path));
            return;
        }
        if (RendererJudge is not { } judge || !Nodes.Contains(owner)) return;
        if (owner.IsEffectNode) { OpenEffectFile(owner); return; }
        var level = CreateCurrentSnapshot();
        var node = level.Nodes.First(item => item.Id == owner.Id);
        OpenNextNotDrawn(owner.Id, judge.Found(node, level, _graphPath.ToArray(), NeedsScope(_document._rootSnapshot), itself: false).Select(found => found.Path));
    }

    private void OpenNextNotDrawn(Guid key, IEnumerable<IReadOnlyList<Guid>> paths)
    {
        var root = _document.CreateSnapshot();
        var ways = paths.Select(path => Reachable(root, path)).DistinctBy(path => path[^1]).ToArray();
        if (ways.Length == 0) return;
        var last = _document._lastNotDrawn.TryGetValue(key, out var shown) ? Array.FindIndex(ways, path => path[^1] == shown) : -1;
        var next = ways[(last + 1) % ways.Length];
        _document._lastNotDrawn[key] = next[^1];
        _document.ShowNotDrawn(root, next);
    }

    // The graph of an Effect node is a copy of another file, and a locked group does not open: the jump stops at them.
    private IReadOnlyList<Guid> Reachable(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        GraphSnapshot? graph = root;
        for (var depth = 0; depth < path.Count - 1; depth++)
        {
            if (graph?.Nodes.FirstOrDefault(node => node.Id == path[depth]) is not { } owner) break;
            if (EffectNodeSchema.IsEffect(owner) ||
                owner.GroupAsset is { } link && _document.GroupAssets?.Assets.FirstOrDefault(asset => asset.Id == link.Id) is not { Locked: false })
                return [.. path.Take(depth + 1)];
            graph = owner.ChildGraph;
        }
        return path;
    }

    private void ShowNotDrawn(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var parent = path.Take(path.Count - 1).ToArray();
        var owner = parent.Length == 0 ? null : GraphAt(root, parent[..^1])?.Nodes.FirstOrDefault(node => node.Id == parent[^1]);
        // Two kinds of owner have an editor of their own instead of a canvas.
        if (owner is not null && (CardGraph.IsOwner(owner.Kind) || owner.Kind == GpuParticleEditorService.Kind))
        {
            NavigateToNode(parent[..^1], owner.Id, frameSelection: false);
            if (Nodes.FirstOrDefault(node => node.Id == owner.Id) is not { } card) return;
            if (owner.Kind == GpuParticleEditorService.Kind) OpenGpuEditor(card);
            else ShowCardGraph(card, CardGraph.OpensAsNodes(card.Parameters, card.ChildGraph), [path[^1]]);
            return;
        }
        NavigateToNode(parent, path[^1]);
    }
}
