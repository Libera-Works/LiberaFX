using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// Local Topology (#202, docs/design/local-topology.md): each scope (the Effect Graph root or a Spawnable Group) may hold a
// Local Topology graph next to its Local Field graph. It opens in the same top-to-bottom card flow as World Topology; its
// ◆ names are offered to the scope and the scopes below it.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>Whether the open graph is (inside) a scope's Local Topology graph.</summary>
    public bool IsLocalTopologyGraph => GraphLayers.IsLocalTopologyPath(_document._rootSnapshot, _document._graphPath);

    /// <summary>The scope whose Local Topology graph is open, or null outside one.</summary>
    public LocalFieldScope? CurrentLocalTopologyScope
    {
        get
        {
            if (!IsLocalTopologyGraph) return null;
            var path = _document._graphPath;
            var graph = _document._rootSnapshot;
            for (var depth = 0; depth < path.Count; depth++)
            {
                var node = graph.Nodes.FirstOrDefault(item => item.Id == path[depth]);
                if (node is null) return null;
                if (node.Kind == GraphLayers.LocalTopologyKind)
                    return LocalFieldScopes.ScopeOfPath(LocalFieldScopeTree(), path.Take(depth).ToArray());
                graph = node.ChildGraph!;
            }
            return null;
        }
    }

    /// <summary>Opens a scope's Local Topology graph, adding it (one undoable step) the first time.</summary>
    public bool EnterLocalTopologyGraph(IReadOnlyList<Guid> scopePath)
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterLocalTopologyGraph(scopePath);
        var before = CreateSnapshot();
        var scope = GraphAt(before, scopePath) ?? throw new ArgumentException("The scope is not in this document.", nameof(scopePath));
        if (scopePath.Count > 0 && GraphAt(before, scopePath.Take(scopePath.Count - 1).ToArray())?.Nodes.FirstOrDefault(node => node.Id == scopePath[^1]) is not
            { Kind.Value: "SpawnableGroup" })
            throw new InvalidOperationException("A Local Topology graph belongs to the Effect Graph root or a Spawnable Group.");
        if (GraphLayers.LocalTopology(scope) is null)
        {
            if (IsReadOnly) return false;
            var after = MapGraph(before, scopePath, graph => GraphLayers.EnsureLocalTopology(graph, out _));
            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, HostTexts.Get("History.AddLocalTopology", "Add Local Topology graph")) { Canvas = [.. scopePath] });
        }
        var container = GraphLayers.LocalTopology(GraphAt(_rootSnapshot, scopePath)!)!;
        LeaveRootOverview();
        NavigateToNode([.. scopePath, container.Id], Guid.Empty, frameSelection: false);
        RecordNavigation();
        RaiseLayerChanged();
        return _graphPath.Count == scopePath.Count + 1 && _graphPath[^1] == container.Id;
    }

    /// <summary>Opens the Local Topology graph of the scope the open graph belongs to (MCP "localTopology").</summary>
    public bool EnterCurrentLocalTopologyGraph()
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterCurrentLocalTopologyGraph();
        return EnterLocalTopologyGraph(LocalFieldScopes.ScopeOfPath(LocalFieldScopeTree(), _graphPath).GraphPath);
    }

    /// <summary>The number of ◆ names in every scope's Local Topology graph (the root's Local card).</summary>
    public int LocalTopologyCount => LocalFieldScopes.Build(_document._rootSnapshot, "Root").DepthFirst().Sum(scope => scope.TopologyNames.Count());

    /// <summary>#202: what the root page shows (Point Set badges, used arrows, the two triangles).</summary>
    public Models.Graph.RootFlow BuildRootFlow() => Models.Graph.RootFlow.Build(_document._rootSnapshot);
}
