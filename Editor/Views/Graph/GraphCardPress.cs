using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>What the left mouse button does on a card: select it, open it, move it. The same for a whole card and for one that is drawn small.</summary>
internal sealed class GraphCardPress(Control owner)
{
    private GraphEditorView? _editor;
    private GraphNodeViewModel? _node;
    private (GraphNodeViewModel Node, double X, double Y)[] _nodes = [];
    private Point _start;

    /// <summary>The card that is pressed, or null.</summary>
    public GraphNodeViewModel? Node => _node;

    public Vector Moved(PointerEventArgs e) => _editor is null ? default : e.GetPosition(_editor) - _start;

    /// <param name="moves">Called before the card can move.</param>
    public void Press(GraphNodeViewModel node, Control grip, PointerPressedEventArgs e, Action? moves = null)
    {
        if (e.ClickCount >= 2 && Open(node, e.KeyModifiers))
        {
            e.Handled = true;
            return;
        }

        _editor = owner.FindAncestorOfType<GraphEditorView>();
        if (_editor is null) return;
        _editor.Focus();
        if (e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            node.Workspace.ToggleSelection(node);
            e.Handled = true;
            return;
        }

        moves?.Invoke();
        _node = node;
        _nodes = (node.IsSelected
            ? node.Workspace.GetMoveTargets(node.Workspace.SelectedNodes)
            : node.Workspace.GetMoveTargets([node]))
            .Select(selected => (selected, selected.X, selected.Y)).ToArray();
        _start = e.GetPosition(_editor);
        e.Pointer.Capture(grip);
        e.Handled = true;
        if (!node.IsSelected)
        {
            Dispatcher.UIThread.Post(() =>
            {
                if (!node.IsSelected && node.Workspace.Nodes.Contains(node))
                    node.SelectCommand.Execute(null);
            }, DispatcherPriority.Background);
        }
    }

    private bool Open(GraphNodeViewModel node, KeyModifiers modifiers)
    {
        if (node.IsGpuParticle) node.Workspace.OpenGpuEditor(node);
        else if (ProceduralResourceSchema.IsMetadata(node.Definition.Kind)) node.Workspace.OpenProceduralEditor(node);
        else if (node.Definition.Kind.Value == PointSetTable.OutputKind) PointSets.PointSetViewerLauncher.Open(owner, node);
        else if (node.IsGraphGroup && modifiers == KeyModifiers.None) node.Workspace.EnterGraph(node);
        else return false;
        return true;
    }

    public void Move(PointerEventArgs e)
    {
        if (_node is null || _editor is null) return;
        var moved = Moved(e) / _editor.DebugZoom;
        foreach (var item in _nodes)
            item.Node.PreviewMoveTo(item.X + moved.X, item.Y + moved.Y);
        var dragged = _nodes.Select(item => item.Node).ToHashSet();
        _editor.ShowInteractionWires(_node.Workspace,
            _node.Workspace.Connections.Where(edge => dragged.Contains(edge.Source) || dragged.Contains(edge.Target)));
        e.Handled = true;
    }

    public void Release(PointerReleasedEventArgs e)
    {
        if (_node is not { } dragged) return;
        var graph = dragged.Workspace;
        var positions = _nodes.Select(item => (item.Node, item.Node.DisplayX, item.Node.DisplayY)).ToArray();
        var nodes = _nodes.Select(item => item.Node).ToArray();
        var moved = Moved(e);
        var destination = Math.Abs(moved.X) + Math.Abs(moved.Y) > 4 ? _editor?.FindDropContainer(e.GetPosition(_editor), nodes) : null;
        End();
        e.Pointer.Capture(null);
        if (!dragged.IsSelected && graph.Nodes.Contains(dragged))
            dragged.SelectCommand.Execute(null);
        try
        {
            graph.RunAuthoringAction(() =>
            {
                if (destination is null || !graph.MoveNodesIntoGraph(nodes, destination)) graph.MoveNodes(positions);
            });
        }
        finally
        {
            foreach (var node in nodes) node.CancelPreviewMove();
        }
        e.Handled = true;
    }

    /// <summary>The pointer was taken away: everything stays where it was.</summary>
    public void Cancel()
    {
        foreach (var item in _nodes) item.Node.CancelPreviewMove();
        End();
    }

    public void End()
    {
        _editor?.ClearInteractionWires();
        _editor = null;
        _node = null;
        _nodes = [];
    }
}
