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

    private void RefreshNotDrawn()
    {
        var judge = RendererJudge.For(EngineTargets.Effective(_document._rootSnapshot));
        if (judge is null && RendererJudge is null) return;
        foreach (var node in Nodes) node.NotDrawn = judge is null ? null : NotDrawnState.Of(judge, node.BaseDefinition.Kind, node.ChildGraph, node.IsEffectNode);
        if (ReferenceEquals(judge, RendererJudge)) return;
        RendererJudge = judge;
        OnPropertyChanged(nameof(RendererJudge));
    }

    /// <summary>For a tile that stands for graphs without a card: <paramref name="nodes"/> are their nodes, with the path of the graph that holds each.</summary>
    internal (NotDrawnState? State, Action Open) NotDrawnTile(Guid key, IEnumerable<(IReadOnlyList<Guid> Path, GraphNodeSnapshot Node)> nodes)
    {
        if (RendererJudge is not { } judge) return (null, () => { });
        var all = nodes.ToArray();
        return (NotDrawnState.Create(judge, null, all.Aggregate(NotDrawnInside.None, (sum, item) => sum.Plus(judge.WithItself(item.Node)))),
            () => OpenNextNotDrawn(key, all.SelectMany(item => judge.Paths(item.Node, item.Path))));
    }

    /// <summary>The Constraint or Topology graph of the particle that is open; its card stands for a graph no canvas shows.</summary>
    internal (NotDrawnState? State, Action Open) NotDrawnInParticle(GraphNodeKind container) =>
        NotDrawnTile(_graphPath.Count == 0 ? Guid.Empty : _graphPath[^1], RendererJudge is null ? []
            : Below(_graphPath.ToArray(), GraphAt(_document.CreateSnapshot(), _graphPath)?.Nodes.FirstOrDefault(node => node.Kind == container)));

    // The tiles of the root page need keys of their own.
    private static readonly Guid AttributeTile = new("391a0000-0000-4000-8000-000000000001"), EffectTile = new("391a0000-0000-4000-8000-000000000002"),
        WorldFieldTile = new("391a0000-0000-4000-8000-000000000003"), WorldTopologyTile = new("391a0000-0000-4000-8000-000000000004"),
        LocalFieldTile = new("391a0000-0000-4000-8000-000000000005"), LocalTopologyTile = new("391a0000-0000-4000-8000-000000000006");

    /// <summary>The cards and tiles of the root page, by name.</summary>
    internal IReadOnlyDictionary<string, (NotDrawnState? State, Action Open)> NotDrawnTiles()
    {
        var root = RendererJudge is null ? null : _document.CreateSnapshot();
        var scopes = root is null ? [] : LocalFieldScopeTree().DepthFirst().ToArray();
        IEnumerable<(IReadOnlyList<Guid>, GraphNodeSnapshot)> Layer(GraphLayer layer) => root is null ? [] : Below([], GraphLayers.Find(root, layer));
        return new Dictionary<string, (NotDrawnState? State, Action Open)>
        {
            ["Attribute"] = NotDrawnTile(AttributeTile, Layer(GraphLayer.Attribute)),
            ["Effect"] = NotDrawnTile(EffectTile, root is null ? [] : root.Nodes.Where(node => !GraphLayers.IsHidden(node.Kind)).Select(node => ((IReadOnlyList<Guid>)[], node))),
            ["WorldField"] = NotDrawnTile(WorldFieldTile, Layer(GraphLayer.Field)),
            ["WorldTopology"] = NotDrawnTile(WorldTopologyTile, Layer(GraphLayer.Topology)),
            ["LocalField"] = NotDrawnTile(LocalFieldTile, scopes.SelectMany(scope => Below(scope.GraphPath, scope.Container))),
            ["LocalTopology"] = NotDrawnTile(LocalTopologyTile, scopes.SelectMany(scope => Below(scope.GraphPath, scope.TopologyContainer)))
        };
    }

    private static IEnumerable<(IReadOnlyList<Guid> Path, GraphNodeSnapshot Node)> Below(IReadOnlyList<Guid> path, GraphNodeSnapshot? container) =>
        container?.ChildGraph?.Nodes.Select(node => ((IReadOnlyList<Guid>)[.. path, container.Id], node)) ?? [];

    /// <summary>Shows the next node inside <paramref name="owner"/> that is not drawn; an Effect node opens its file.</summary>
    internal void OpenNextNotDrawn(GraphNodeViewModel owner)
    {
        if (RendererJudge is not { } judge || !Nodes.Contains(owner)) return;
        if (owner.IsEffectNode) { OpenEffectFile(owner); return; }
        var node = CreateCurrentSnapshot().Nodes.First(item => item.Id == owner.Id);
        OpenNextNotDrawn(owner.Id, judge.Paths(node, _graphPath.ToArray(), itself: false));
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
            else ShowCardGraph(card, CardGraph.OpensAsNodes(card.Parameters), [path[^1]]);
            return;
        }
        NavigateToNode(parent, path[^1]);
    }
}
