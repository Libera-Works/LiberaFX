using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia.Interactivity;
using Avalonia.Threading;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// #519: a card that shows only the inputs in use follows the wires of its canvas while it is in the window.
public partial class GraphNodeView
{
    private GraphNodeViewModel? _foldNode;
    private bool _foldRefreshQueued;

    private void AttachFoldNode()
    {
        if (DataContext is not GraphNodeViewModel { IsComment: false, IsReroute: false } node || _foldNode == node) return;
        _foldNode = node;
        node.Workspace.Connections.CollectionChanged += OnFoldWiresChanged;
        node.Workspace.PropertyChanged += OnFoldWorkspaceChanged;
    }

    private void DetachFoldNode()
    {
        if (_foldNode is null) return;
        _foldNode.Workspace.Connections.CollectionChanged -= OnFoldWiresChanged;
        _foldNode.Workspace.PropertyChanged -= OnFoldWorkspaceChanged;
        _foldNode.OfferFoldedInputs(false);
        _foldNode = null;
    }

    // Once for all wires of an edit.
    private void OnFoldWiresChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_foldRefreshQueued || _foldNode?.Definition.InputPorts is not { Count: >= GraphNodeViewModel.LeastFoldedInputs }) return;
        _foldRefreshQueued = true;
        Dispatcher.UIThread.Post(() =>
        {
            _foldRefreshQueued = false;
            _foldNode?.RefreshFoldedInputs();
        });
    }

    private void OnFoldWorkspaceChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.PendingOutputNode) && _foldNode is { } node)
            node.OfferFoldedInputs(node.Workspace.PendingOutputNode is { } source && source != node);
    }

    private void OnFoldInputsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphNodeViewModel node) node.Workspace.RunAuthoringAction(() => node.FoldInputs(!node.AreInputsFolded));
        e.Handled = true;
    }
}
