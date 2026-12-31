using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>#117: the dependency list this project was loaded with; a save keeps entries for nodes missing now.</summary>
    public LiberaFx.Models.Project.ProjectDependencies? SavedDependencies { get; set; }

    /// <summary>
    /// #117: replaces an unknown node with an installed node type as one undoable edit. Returns the wires that found no
    /// matching port (they are removed) so the caller can list them.
    /// </summary>
    public IReadOnlyList<GraphConnectionSnapshot> ReplaceUnknownNode(GraphNodeViewModel node, GraphNodeKind kind)
    {
        if (!Nodes.Contains(node)) throw new InvalidOperationException("The node is not in this graph.");
        if (!node.IsUnknownNode) throw new InvalidOperationException("Only an unknown node can be replaced.");
        var definition = GraphNodeDefinition.Find(kind) ?? throw new InvalidOperationException("Unknown replacement node type.");
        if (!CanCreateNode(kind, out var reason)) throw new InvalidOperationException(reason ?? "This node type cannot be placed here.");
        var current = CreateCurrentSnapshot();
        var before = CreateSnapshot();
        var updated = UnknownNodes.Replace(current, node.Id, definition, out var dropped);
        var after = Converter.Language.ExpressionNodes.DropInvalidMarks(ReplaceGraph(before, _graphPath, 0, updated));
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after,
            LocalizationService.Shared.Get("Editor.UnknownNode.ReplaceHistory"),
            allowRemovingHidden: HiddenIds(node.ChildGraph)) { Canvas = [.. _graphPath] }); // the graphs of the unknown node go with it
        return dropped;
    }

    private static HashSet<Guid>? HiddenIds(GraphSnapshot? graph)
    {
        if (graph is null) return null;
        HashSet<Guid> ids = [];
        void Collect(GraphSnapshot inside)
        {
            foreach (var item in inside.Nodes)
            {
                if (GraphLayers.IsHidden(item.Kind)) ids.Add(item.Id);
                if (item.ChildGraph is { } child) Collect(child);
            }
        }
        Collect(graph);
        return ids;
    }
}
