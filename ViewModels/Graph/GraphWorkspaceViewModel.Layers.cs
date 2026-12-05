using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

// Field / Topology / Effect tabs (world-layers.md §1.5). The Field and Topology
// graphs are the child graphs of hidden root containers, so switching tabs is a
// navigation into that container; edits inside use the normal undo history.
public sealed partial class GraphWorkspaceViewModel
{
    public GraphLayer CurrentLayer => GraphLayers.LayerOf(_document._rootSnapshot, _document._graphPath);
    public bool IsFieldLayer => CurrentLayer == GraphLayer.Field;
    public bool IsTopologyLayer => CurrentLayer == GraphLayer.Topology;
    public bool IsEffectLayer => CurrentLayer == GraphLayer.Effect;

    private bool _showStartCards;

    // Shown once for a new file: Field / Topology / Effect cards, side by side.
    public bool ShowStartCards
    {
        get => _showStartCards;
        set => SetProperty(ref _showStartCards, value);
    }

    public bool HasLayer(GraphLayer layer) => layer == GraphLayer.Effect || GraphLayers.Find(_document.CreateSnapshot(), layer) is not null;

    // Opens a layer's graph, creating the layer (one undoable step) when the
    // document does not have it yet.
    public bool EnterLayer(GraphLayer layer)
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterLayer(layer);
        if (layer == CurrentLayer && (layer == GraphLayer.Effect ? _graphPath.Count == 0 : _graphPath.Count == 1)) return true;
        if (layer == GraphLayer.Effect)
        {
            NavigateToGraph(0);
            RaiseLayerChanged();
            return true;
        }
        var before = CreateSnapshot();
        if (GraphLayers.Find(before, layer) is null)
        {
            if (IsReadOnly) return false;
            var after = GraphLayers.Ensure(before, layer, out _);
            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after,
                layer == GraphLayer.Field ? "Add Field graph" : "Add Topology graph"));
        }
        var container = GraphLayers.Find(_rootSnapshot, layer)!;
        var previousKey = CurrentHierarchyKey;
        CacheCurrentHierarchy(previousKey);
        CreateSnapshot();
        HierarchyChanging?.Invoke(this, previousKey);
        _graphPath.Clear();
        _graphPath.Add(container.Id);
        RestoreHierarchy(container.ChildGraph!);
        RefreshBreadcrumbs();
        SetConnectionStatus("Messages.GraphLevelChanged");
        HierarchyChanged?.Invoke(this, CurrentHierarchyKey);
        RecordNavigation();
        RaiseLayerChanged();
        return true;
    }

    internal void RaiseLayerChanged()
    {
        OnPropertyChanged(nameof(CurrentLayer));
        OnPropertyChanged(nameof(IsFieldLayer));
        OnPropertyChanged(nameof(IsTopologyLayer));
        OnPropertyChanged(nameof(IsEffectLayer));
        OnPropertyChanged(nameof(EffectTags));
    }

    // Effect-level tags: stored on the Field layer container.
    public IReadOnlyList<string> EffectTags => GraphLayers.ReadTags(GraphLayers.Find(_document._rootSnapshot, GraphLayer.Field));

    public void SetEffectTags(IEnumerable<string> tags)
    {
        if (!ReferenceEquals(_document, this)) { _document.SetEffectTags(tags); return; }
        if (IsReadOnly) throw new InvalidOperationException("The graph is read-only.");
        var before = CreateSnapshot();
        var withLayer = GraphLayers.Ensure(before, GraphLayer.Field, out var container);
        var parameters = GraphLayers.WithTags(container.Parameters, tags);
        var after = withLayer with
        {
            Nodes = withLayer.Nodes.Select(node => node.Id == container.Id ? node with { Parameters = parameters } : node).ToArray()
        };
        if (GraphSnapshot.ContentEquals(before, after)) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, "Edit effect tags"));
        OnPropertyChanged(nameof(EffectTags));
    }

    public IReadOnlyList<string> NodeTags(Guid nodeId) =>
        GraphLayers.ReadTags(Nodes.FirstOrDefault(node => node.Id == nodeId) is { } node
            ? new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, 0, 0, node.BaseDefinition.PortType,
                node.BaseDefinition.PortCategory, Parameters: node.Parameters)
            : null);

    // Node tags on a node of the current graph.
    public void SetNodeTags(Guid nodeId, IEnumerable<string> tags)
    {
        if (IsReadOnly) throw new InvalidOperationException("The graph is read-only.");
        var node = Nodes.FirstOrDefault(item => item.Id == nodeId)
            ?? throw new ArgumentException("The node is not in the current graph.", nameof(nodeId));
        var parameters = GraphLayers.WithTags(node.Parameters, tags);
        var before = _document.CreateSnapshot();
        var after = MapNode(before, nodeId, item => item with { Parameters = parameters });
        if (GraphSnapshot.ContentEquals(before, after)) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(_document, before, after, $"Edit {node.Name}: tags"));
    }

    private static GraphSnapshot MapNode(GraphSnapshot scope, Guid id, Func<GraphNodeSnapshot, GraphNodeSnapshot> map) => scope with
    {
        Nodes = scope.Nodes.Select(node => node.Id == id ? map(node)
            : node.ChildGraph is { } child ? node with { ChildGraph = MapNode(child, id, map) } : node).ToArray()
    };
}
