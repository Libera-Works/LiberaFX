using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #187 the Motion graph of the preview (PreviewMotionGraph): the child graph of a hidden root container. It is made when the author
// opens it the first time, so a document that never had it open saves nothing.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The document's Motion graph as it stands now, with the edits on the open canvas; null when there is none.</summary>
    public GraphSnapshot? MotionGraph => PreviewMotionGraph.Find(_document._rootSnapshot) is null ? null
        : PreviewMotionGraph.Find(_document.CreateSnapshot())?.ChildGraph;

    public bool IsPreviewMotionGraph => CurrentPlace == NodePlace.PreviewMotion;

    /// <summary>
    /// Makes the preview play the Motion graph, one undoable step. From Circle, Sphere and Random scatter the graph starts as that motion
    /// with its settings, and replaces one that was there. From the other choices the document keeps its graph, or gets the
    /// ring that every new graph is. False when the document cannot be edited and has no graph.
    /// </summary>
    public bool UsePreviewMotionGraph()
    {
        if (!ReferenceEquals(_document, this)) return _document.UsePreviewMotionGraph();
        var before = CreateSnapshot();
        var motion = before.PreviewMotion ?? new PreviewMotion();
        var exists = PreviewMotionGraph.Find(before) is not null;
        if (motion.Kind == PreviewMotionKind.Graph && exists) return true;
        if (IsReadOnly) return exists;
        var ready = motion.Kind is PreviewMotionKind.Circle or PreviewMotionKind.Sphere or PreviewMotionKind.Scatter
            ? PreviewMotionGraph.ReadyMade(motion) : exists ? null : PreviewMotionGraph.CreateDefault();
        var after = (ready is null ? before : PreviewMotionGraph.With(before, ready)) with
        {
            PreviewMotion = motion with { Kind = PreviewMotionKind.Graph, ScatterCount = ready is null ? motion.ScatterCount : motion.CopiesAsGraph }
        };
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("Messages.History.PreviewMotion")));
        OnPropertyChanged(nameof(PreviewMotion));
        return true;
    }

    /// <summary>Edit Graph and Edit as graph: the preview plays the graph, and the canvas shows it.</summary>
    public bool EnterPreviewMotion() => UsePreviewMotionGraph() && ShowPreviewMotionNode([], Guid.Empty);

    /// <summary>Opens the Motion graph at a node; <paramref name="path"/> are the groups on the way, from the graph itself.</summary>
    public bool ShowPreviewMotionNode(IReadOnlyList<Guid> path, Guid node)
    {
        if (!ReferenceEquals(_document, this)) return _document.ShowPreviewMotionNode(path, node);
        if (PreviewMotionGraph.Find(_rootSnapshot) is not { } container) return false;
        LeaveRootOverview();
        NavigateToNode([container.Id, .. path], node, frameSelection: node != Guid.Empty);
        RaiseLayerChanged();
        return _graphPath.Count > 0 && _graphPath[0] == container.Id;
    }
}
