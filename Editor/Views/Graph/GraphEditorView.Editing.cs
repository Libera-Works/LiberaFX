using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Services.Language;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using Avalonia.Controls.Templates;
using Avalonia.Threading;

namespace LiberaFx.Views.Graph;

public partial class GraphEditorView : UserControl
{
    private async void OnGraphKeyDown(object? sender, KeyEventArgs e)
    {
        try { await HandleGraphKeyDownAsync(e); }
        catch (Exception error) { ReportHandlerFailure(error); }
    }

    // An exception that escaped an async void handler: logged, and shown in the graph's status line.
    private void ReportHandlerFailure(Exception error)
    {
        var message = HandlerFailure.Report(this, error);
        if (DataContext is GraphWorkspaceViewModel graph) graph.SetConnectionStatus("Editor.CommandFailed", MessageLocalization.Error(error.Message));
        else if (TopLevel.GetTopLevel(this)?.DataContext is MainViewModel main) main.Log.Add("Editor", message);
    }

    private async Task HandleGraphKeyDownAsync(KeyEventArgs e)
    {
        if (e.Handled || !OwnsInput(e.Source)) return;
        if (DataContext is not GraphWorkspaceViewModel graph)
        {
            return;
        }

        var shortcuts = ShortcutService.Shared;
        if (graph.IsCpuParticleOverview &&
            !shortcuts.Matches("undo", e) && !shortcuts.Matches("redo", e))
        {
            return;
        }
        if (e.Source is Visual source && source.GetSelfAndVisualAncestors().OfType<TextBox>().Any())
        {
            return;
        }
        if (graph.IsReadOnly && new[] { "graph.cut", "graph.paste", "graph.delete", "graph.group", "graph.search" }
            .Any(id => shortcuts.Matches(id, e)))
        {
            graph.SetConnectionStatus("Inline.Locked");
            e.Handled = true;
            return;
        }
        if (e.Key == Key.F9 && TopLevel.GetTopLevel(this)?.DataContext is MainViewModel f9Main)
        {
            f9Main.ExecutionDebugger.BreakpointCommand.Execute(null);
            e.Handled = true;
            return;
        }
        if (shortcuts.Matches("undo", e))
        {
            graph.History.Undo();
            e.Handled = true;
        }
        else if (shortcuts.Matches("redo", e))
        {
            graph.History.Redo();
            e.Handled = true;
        }
        else if (shortcuts.Matches("graph.copy", e))
        {
            e.Handled = true;
            await CopySelectionAsync(false);
        }
        else if (shortcuts.Matches("graph.cut", e))
        {
            e.Handled = true;
            await CopySelectionAsync(true);
        }
        else if (shortcuts.Matches("graph.paste", e))
        {
            e.Handled = true;
            await PasteAsync();
        }
        else if (shortcuts.Matches("graph.all", e))
        {
            graph.SetSelection(graph.Nodes.Where(node => !node.IsExpressionNode));
            e.Handled = true;
        }
        else if (shortcuts.Matches("graph.delete", e))
        {
            graph.RunAuthoringAction(graph.DeleteSelection);
            e.Handled = true;
        }
        else if (shortcuts.Matches("graph.search", e))
        {
            var center = new Point(
                (GraphScrollViewer.Offset.X + GraphScrollViewer.Viewport.Width / 2) / _zoom - _graphOrigin.X,
                (GraphScrollViewer.Offset.Y + GraphScrollViewer.Viewport.Height / 2) / _zoom - _graphOrigin.Y);
            ShowNodeSearch(_lastGraphPointer ?? center);
            e.Handled = true;
        }
        else if (shortcuts.Matches("graph.frame", e))
        {
            FrameSelection();
            e.Handled = true;
        }
        else if (shortcuts.Matches("graph.group", e))
        {
            graph.RunAuthoringAction(() => graph.GroupSelection());
            e.Handled = true;
        }
        else if (shortcuts.Matches("graph.zoomIn", e) || shortcuts.Matches("graph.zoomOut", e))
        {
            ZoomBy(shortcuts.Matches("graph.zoomIn", e) ? 1.25 : 1 / 1.25);
            e.Handled = true;
        }
        else if (e.KeyModifiers == KeyModifiers.None && !graph.IsReadOnly &&
                 TryGetQuickMathKind(e.Key) is { } mathKind && graph.CanCreateNode(mathKind, out _))
        {
            var center = new Point(
                (GraphScrollViewer.Offset.X + GraphScrollViewer.Viewport.Width / 2) / _zoom - _graphOrigin.X,
                (GraphScrollViewer.Offset.Y + GraphScrollViewer.Viewport.Height / 2) / _zoom - _graphOrigin.Y);
            var pos = _lastGraphPointer ?? center;
            graph.RunAuthoringAction(() =>
                graph.CreateNode(mathKind, pos.X, pos.Y, GraphPolymorphism.TryFamily(mathKind, out _)));
            e.Handled = true;
        }
    }

    private static GraphNodeKind? TryGetQuickMathKind(Key key) => key switch
    {
        Key.Add => GraphNodeKind.Add,
        Key.Subtract => GraphNodeKind.Subtract,
        Key.Multiply => GraphNodeKind.Multiply,
        Key.Divide or Key.OemQuestion => GraphNodeKind.Divide,
        _ => null
    };

    private NodeCatalogEntryViewModel[]? _searchEntries;

    private void OnGraphContextMenuKeyDown(object? sender, KeyEventArgs e)
    {
        if (e.KeyModifiers is not (KeyModifiers.None or KeyModifiers.Shift)) return;
        string? initial = e.Key switch
        {
            >= Key.A and <= Key.Z => ((char)((e.KeyModifiers.HasFlag(KeyModifiers.Shift) ? 'A' : 'a') + (e.Key - Key.A))).ToString(),
            >= Key.D0 and <= Key.D9 when !e.KeyModifiers.HasFlag(KeyModifiers.Shift) => ((char)('0' + (e.Key - Key.D0))).ToString(),
            >= Key.NumPad0 and <= Key.NumPad9 => ((char)('0' + (e.Key - Key.NumPad0))).ToString(),
            _ => null
        };
        if (initial is null) return;
        (sender as ContextMenu)?.Close();
        ShowNodeSearchCore(_pastePosition, initial);
        e.Handled = true;
    }

    private void OnGraphContextMenuTextInput(object? sender, TextInputEventArgs e)
    {
        if (NodeSearchPopup.IsOpen || string.IsNullOrEmpty(e.Text) || char.IsControl(e.Text[0])) return;
        (sender as ContextMenu)?.Close();
        ShowNodeSearchCore(_pastePosition, e.Text);
        e.Handled = true;
    }

    private (GraphNodeViewModel Source, string? SourcePortId)? _pendingSearchConnection;

    internal void ShowNodeSearchForPendingOutput(GraphNodeViewModel source, string? sourcePortId, Point position)
    {
        source.Workspace.CancelConnection();
        _pendingSearchConnection = (source, sourcePortId);
        ShowNodeSearchCore(position, keepPendingConnection: true);
    }

    private const double NodeSearchWidth = 480;

    private void ShowNodeSearch(Point position) => ShowNodeSearchCore(position, null, false);

    private void ShowNodeSearchCore(Point position, string? initialText = null, bool keepPendingConnection = false)
    {
        if (DataContext is GraphWorkspaceViewModel { IsReadOnly: true }) return;
        if (!keepPendingConnection) _pendingSearchConnection = null;
        _nodeSearchPosition = position;
        _searchEntries = BuildNodeSearchEntries();
        if (!string.IsNullOrEmpty(initialText))
        {
            NodeSearchBox.Text = initialText;
            RefreshNodeSearch();
        }
        else if (string.IsNullOrEmpty(NodeSearchBox.Text))
            RefreshNodeSearch();
        else
            NodeSearchBox.Text = string.Empty;
        NodeSearchPopup.Closed -= OnNodeSearchPopupClosed;
        NodeSearchPopup.Closed += OnNodeSearchPopupClosed;
        NodeSearchPopup.Placement = _lastGraphPointer.HasValue ? PlacementMode.Pointer : PlacementMode.Center;
        // Wide enough for the names, and never wider than the window.
        if (TopLevel.GetTopLevel(this) is { ClientSize.Width: > 0 } window) NodeSearchFrame.Width = Math.Min(NodeSearchWidth, window.ClientSize.Width - 16);
        NodeSearchPopup.IsOpen = true;
        Dispatcher.UIThread.Post(() =>
        {
            NodeSearchBox.Focus();
            NodeSearchBox.CaretIndex = NodeSearchBox.Text?.Length ?? 0;
        });
    }

    private void OnNodeSearchPopupClosed(object? sender, EventArgs e)
    {
        if (_pendingSearchConnection is not null)
        {
            _pendingSearchConnection = null;
            (DataContext as GraphWorkspaceViewModel)?.CancelConnection();
        }
    }

    private NodeCatalogEntryViewModel[] BuildNodeSearchEntries()
    {
        var workspace = DataContext as GraphWorkspaceViewModel;
        var projectName = workspace?.NodeDefinitions?.ProjectName;
        var allowedKinds = workspace?.CreatableNodeKinds();
        var available = workspace?.AvailableNodeDefinitions ?? GraphNodeDefinition.Core;
        // #361: a conversion that a wire inserts by itself is offered only here, where a wire waits for a node.
        var definitions = (_pendingSearchConnection is null ? GraphConversionRegistry.Offered(available)
                : available.Where(definition => !GraphConversionRegistry.IsNeverListed(definition.Kind)))
            .Where(definition => allowedKinds is null || allowedKinds.Contains(definition.Kind));
        if (_pendingSearchConnection is { } pending && workspace is not null)
        {
            var conversions = new GraphConversionRegistry(workspace.AvailableNodeDefinitions);
            definitions = definitions.Where(definition => CanConnectToDefinition(workspace, pending.Source, pending.SourcePortId, definition, conversions));
        }
        var definitionEntries = definitions.Select(definition => new NodeCatalogEntryViewModel(definition, projectName) { NotDrawn = workspace?.NotDrawnKind(definition) });
        var groups = _pendingSearchConnection is null && (workspace is null || workspace.CanCreateNode(GraphNodeKind.GraphGroup, out _))
            ? workspace?.GroupAssets?.Assets
                .Select(asset => new NodeCatalogEntryViewModel(asset, workspace?.GroupAssets) { NotDrawn = workspace?.NotDrawnGroup(asset.Graph) })
            : null;
        // #612: a Code node is a preset and no definition of its own. A new one takes a number.
        var code = workspace is { CanCreateCode: true } && (_pendingSearchConnection is not { } wire || (wire.Source.Definition.GetOutputPortCategory(wire.SourcePortId) == GraphPortCategory.Parameter &&
                CodePins.Types.Contains(CodePins.TypeWord(wire.Source.Definition.GetOutputPortType(wire.SourcePortId) ?? wire.Source.PortType))))
            ? NodeCatalogViewModel.BuildEntries(workspace, null, null).Where(entry => entry.Preset?.Kind == NamedNodePreset.Code) : [];
        return [.. definitionEntries, .. code, .. (groups ?? [])];
    }

    private static bool CanConnectToDefinition(
        GraphWorkspaceViewModel workspace,
        GraphNodeViewModel source,
        string? sourcePortId,
        GraphNodeDefinition target,
        GraphConversionRegistry conversions)
    {
        if (target.Kind.Value is "Reroute" or "NamedRerouteDeclaration")
            return true;
        var hasUnnamedInput = target.InputPorts is null && target.Kind != GraphNodeKind.Comment &&
            !ConstantFormula.Is(target.Kind) && target.Kind != GraphNodeKind.Signal;
        var srcCategory = source.Definition.GetOutputPortCategory(sourcePortId);
        var srcType = source.Definition.GetOutputPortType(sourcePortId) ?? source.PortType;
        if (source.IsAnyReroute)
        {
            return target.InputPorts is { Count: > 0 } || hasUnnamedInput;
        }
        var given = workspace.OutputTypes(source, sourcePortId);
        var picture = PictureGroups.IsPicture(workspace.CurrentPlace);
        bool MayFit(string? port, string type) => WireTypes.MayFit(given, target.Kind, GraphPolymorphism.TryFamily(target.Kind, out _), port, type, picture);
        if (workspace.CanTakeType(target.Kind, srcCategory == GraphPortCategory.Signal ? "Signal" : srcType)) return true;
        if (SelectSchema.IsNode(target.Kind)) return srcCategory == GraphPortCategory.Parameter && SelectSchema.Carries(srcType);
        if (target.InputPorts is { Count: > 0 } inputs)
        {
            return inputs.Any(port =>
            {
                var dstCategory = target.GetInputPortCategory(port.Id);
                var dstType = target.GetInputPortType(port.Id) ?? target.PortType;
                return dstCategory == srcCategory &&
                    (MayFit(port.Id, dstType) ||
                     (srcCategory == GraphPortCategory.Parameter &&
                      conversions.Resolve(srcType, dstType).Status == GraphConversionStatus.Unique));
            });
        }
        if (hasUnnamedInput)
        {
            return target.PortCategory == srcCategory &&
                   (MayFit(null, target.PortType) ||
                    (srcCategory == GraphPortCategory.Parameter &&
                     conversions.Resolve(srcType, target.PortType).Status == GraphConversionStatus.Unique));
        }
        return false;
    }

    private void OnNodeSearchTextChanged(object? sender, TextChangedEventArgs e) => RefreshNodeSearch();

    private void RefreshNodeSearch()
    {
        if (NodeSearchResults is null || NodeSearchBox is null) return;
        var allEntries = _searchEntries ??= BuildNodeSearchEntries();
        var search = NodeSearchBox.Text?.Trim() ?? string.Empty;
        var entries = search.Length == 0
            ? allEntries
            : allEntries.Where(entry =>
                entry.Name.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                entry.OriginalName.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                entry.KindName.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                entry.QualifiedName.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                entry.Namespace.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                entry.Group.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                entry.SearchTerms.Contains(search, StringComparison.OrdinalIgnoreCase)).ToArray();
        entries = entries.OrderByDescending(entry => entry.IsFavorite)
            .ThenByDescending(entry => string.Equals(entry.Name, search, StringComparison.OrdinalIgnoreCase))
            .ThenByDescending(entry => entry.Name.StartsWith(search, StringComparison.OrdinalIgnoreCase)).ToArray();
        if (_pendingSearchConnection is null && DataContext is GraphWorkspaceViewModel graph && !entries.Any(entry => string.Equals(entry.Name, search, StringComparison.OrdinalIgnoreCase)))
            entries = [.. NodeCatalogViewModel.NamedButNotHere(graph, search, GraphConversionRegistry.Offered(graph.AvailableNodeDefinitions), graph.NodeDefinitions?.ProjectName), .. entries];
        NodeSearchResults.ItemsSource = entries;
        NodeSearchResults.SelectedIndex = entries.Length > 0 ? 0 : -1;
    }

    private void OnNodeSearchKeyDown(object? sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            NodeSearchPopup.IsOpen = false;
            Focus();
        }
        else if (e.Key == Key.Enter) AddSearchSelection();
        else if (e.Key is Key.Down or Key.Up && NodeSearchResults.ItemCount > 0)
        {
            var delta = e.Key == Key.Down ? 1 : -1;
            NodeSearchResults.SelectedIndex = Math.Clamp(NodeSearchResults.SelectedIndex + delta, 0, NodeSearchResults.ItemCount - 1);
            NodeSearchResults.ScrollIntoView(NodeSearchResults.SelectedIndex);
        }
        else return;
        e.Handled = true;
    }

    private void OnNodeSearchDoubleTapped(object? sender, TappedEventArgs e) => AddSearchSelection();

    private void AddSearchSelection()
    {
        if (DataContext is not GraphWorkspaceViewModel graph ||
            NodeSearchResults.SelectedItem is not NodeCatalogEntryViewModel entry) return;
        if (!entry.CanCreate) { graph.ReportStatus(entry.ToolTipText); return; }
        var pending = _pendingSearchConnection;
        _pendingSearchConnection = null;
        var created = entry.Preset?.Kind == NamedNodePreset.Code && pending is { } from
            ? AddCodeFor(graph, from.Source, from.SourcePortId) : AddCatalogEntryAt(graph, entry, _nodeSearchPosition);
        NodeSearchPopup.IsOpen = false;
        if (created is not null && pending is { } connection)
        {
            var targetPortId = created.Definition.InputPorts?
                .Select(port => port.Id)
                .FirstOrDefault(portId => graph.CanConnectNodes(connection.Source, created, out _, portId,
                    connection.SourcePortId, replaceExisting: true, allowAutoConversion: true));
            if (targetPortId is not null || created.Definition.InputPorts is null)
            {
                graph.RunAuthoringAction(() =>
                    graph.TryConnectNodes(connection.Source, created, out _, targetPortId,
                        connection.SourcePortId, replaceExisting: true, allowAutoConversion: true));
            }
            graph.CancelConnection();
        }
    }

    // The input of the new node has the type of the wire that waits.
    private GraphNodeViewModel? AddCodeFor(GraphWorkspaceViewModel graph, GraphNodeViewModel source, string? port)
    {
        GraphNodeViewModel? created = null;
        var type = CodePins.TypeWord(source.Definition.GetOutputPortType(port) ?? source.PortType);
        graph.RunAuthoringAction(() => created = graph.CreateCodeNode(CodePins.WithType(GraphWorkspaceViewModel.NewCode, CodePins.Of(GraphWorkspaceViewModel.NewCode)[0], type), _nodeSearchPosition.X, _nodeSearchPosition.Y));
        Focus();
        return created;
    }

    private void OnToggleBreakpointClick(object? sender, RoutedEventArgs e)
    {
        if (TopLevel.GetTopLevel(this)?.DataContext is MainViewModel main)
            main.ExecutionDebugger.BreakpointCommand.Execute(null);
    }

    private async Task CopySelectionAsync(bool cut)
    {
        if (DataContext is not GraphWorkspaceViewModel graph || graph.SelectionCount == 0)
        {
            return;
        }

        try
        {
            var clipboard = TopLevel.GetTopLevel(this)?.Clipboard
                ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Editor.ClipboardUnavailable"));
            var nodes = graph.SelectedNodes.ToArray();
            var revision = graph.History.CurrentNodeId;
            var text = GraphClipboard.Write(graph.CreateClipboardSnapshot());
            await clipboard.SetTextAsync(text);
            if (cut)
            {
                if (graph.History.CurrentNodeId != revision || nodes.Any(node => !graph.Nodes.Contains(node)))
                {
                    graph.SetConnectionStatus("Editor.CutCancelled");
                    return;
                }

                graph.DeleteNodes(nodes);
            }
            graph.SetConnectionStatus(cut ? "Editor.NodesCut" : "Editor.NodesCopied");
        }
        catch (Exception ex)
        {
            graph.SetConnectionStatus("Editor.ClipboardFailed", MessageLocalization.Error(ex.Message));
        }
    }

    private async Task PasteAsync()
    {
        if (DataContext is not GraphWorkspaceViewModel graph)
        {
            return;
        }

        try
        {
            var clipboard = TopLevel.GetTopLevel(this)?.Clipboard
                ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Editor.ClipboardUnavailable"));
            if (GraphClipboard.Read(await clipboard.TryGetTextAsync(), out var toCheck) is not { } snapshot)
            {
                graph.SetConnectionStatus("Editor.ClipboardNotNodes");
                return;
            }

            graph.PasteSnapshot(snapshot, _pastePosition.X, _pastePosition.Y);
            _pastePosition = new Point(_pastePosition.X + 24, _pastePosition.Y + 24);
            if (toCheck.Count > 0) graph.SetConnectionStatus("Editor.PastedToCheck", toCheck.Count, toCheck[0].Path, toCheck[0].Text);
        }
        catch (Exception ex)
        {
            graph.SetConnectionStatus("Editor.PasteFailed", MessageLocalization.Error(ex.Message));
        }
    }

}
