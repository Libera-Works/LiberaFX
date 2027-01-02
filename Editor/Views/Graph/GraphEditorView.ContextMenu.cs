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
using LiberaFx.ViewModels.Graph;
using System.Text.Json;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using Avalonia.Controls.Templates;
using Avalonia.Threading;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Graph;

public partial class GraphEditorView : UserControl
{
    private async void OnCopyClick(object? sender, RoutedEventArgs e)
    {
        try { await CopySelectionAsync(false); }
        catch (Exception error) { ReportHandlerFailure(error); }
    }

    private async void OnCutClick(object? sender, RoutedEventArgs e)
    {
        try { await CopySelectionAsync(true); }
        catch (Exception error) { ReportHandlerFailure(error); }
    }

    private async void OnPasteClick(object? sender, RoutedEventArgs e)
    {
        try { await PasteAsync(); }
        catch (Exception error) { ReportHandlerFailure(error); }
    }
    private void OnConvertVariableClick(object? sender, RoutedEventArgs e)
    {
        try { if (ConvertVariableMenu.Tag is GraphNodeViewModel node && DataContext is GraphWorkspaceViewModel graph) graph.ConvertVariable(node); }
        catch (Exception error) { ReportHandlerFailure(error); }
    }

    // Only " / " nests a submenu: a bare slash is part of a name such as "Game I/O".
    internal static string[] MenuSegments(string groupName)
    {
        var segments = groupName.Split(" / ", StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        return segments.Length == 0 ? [groupName] : segments;
    }
    private void PopulateAddNodeMenu(GraphWorkspaceViewModel graph)
    {
        AddNodeMenu.Items.Clear();
        var entries = NodeCatalogViewModel.BuildEntries(graph, graph.GroupAssets, graph.NodeDefinitions);
        FillNodeMenu(AddNodeMenu, entries, entry => AddCatalogEntryAt(graph, entry, _pastePosition));
    }

    /// <summary>The nodes that can be added, in menus by the groups of the node list.</summary>
    internal static void FillNodeMenu(MenuItem menu, IReadOnlyList<NodeCatalogEntryViewModel> entries, Action<NodeCatalogEntryViewModel> add)
    {
        var categories = new Dictionary<(MenuItem? Parent, string Segment), MenuItem>();
        foreach (var group in NodeCatalogViewModel.GroupEntries(entries))
        {
            var creatableNodes = group.Nodes.Where(entry => entry.CanCreate).ToArray();
            if (creatableNodes.Length == 0) continue;
            var segments = MenuSegments(group.Name);
            MenuItem? parent = null;
            foreach (var segment in segments)
            {
                if (!categories.TryGetValue((parent, segment), out var categoryItem))
                {
                    categoryItem = new MenuItem { Header = segment };
                    categories[(parent, segment)] = categoryItem;
                    if (parent is null) menu.Items.Add(categoryItem);
                    else parent.Items.Add(categoryItem);
                }
                parent = categoryItem;
            }
            foreach (var entry in creatableNodes)
            {
                var nodeItem = new MenuItem
                {
                    Header = entry.Name
                };
                if (!string.IsNullOrEmpty(entry.ToolTipText))
                {
                    ToolTip.SetTip(nodeItem, entry.ToolTipText);
                }
                Controls.NotDrawnMark.Put(nodeItem, entry.NotDrawn);
                var captured = entry;
                nodeItem.Click += (_, _) => add(captured);
                parent!.Items.Add(nodeItem);
            }
        }
    }

    private GraphNodeViewModel? AddCatalogEntryAt(GraphWorkspaceViewModel graph, NodeCatalogEntryViewModel entry, Point position)
    {
        GraphNodeViewModel? created = null;
        try
        {
            if (entry.GroupAssetId is { } id) created = graph.CreateGroupAssetNode(id, position.X, position.Y);
            else if (entry.EffectPath is { } effect) created = graph.AddEffectNode(effect, position.X, position.Y);
            else if (entry.Preset is { } preset) created = graph.CreatePresetNode(preset, position.X, position.Y);
            else if (entry.KindName == LiberaFx.Converter.Cpu.TextPointSource.TextKind) PointSets.TextEditorWindow.Add(this, graph, position.X, position.Y); // #116
            else if (GraphNodeDefinition.TryFind(entry.KindName, out var definition, graph.AvailableNodeDefinitions))
                created = graph.CreateNode(definition!.Kind, position.X, position.Y, entry.IsPolymorphic);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                   InvalidOperationException or ArgumentException)
        {
            graph.ReportStatus(ex.Message);
        }
        Focus();
        return created;
    }

    private void OnAddRerouteClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        var connection = _contextMenuConnection ?? GraphSceneLayer.HitTestConnection(graph, _pastePosition, WireHitTolerance());
        _contextMenuConnection = null;
        if (graph.SelectedConnections.Count > 0 && (connection is null || graph.SelectedConnections.Contains(connection)))
        {
            graph.RunAuthoringAction(() => graph.InsertReroutesOnConnections(graph.SelectedConnections.ToArray()));
        }
        else if (connection is not null)
        {
            graph.RunAuthoringAction(() => graph.InsertRerouteOnConnection(connection, _pastePosition.X, _pastePosition.Y));
        }
        Focus();
    }
    private void OnAddCommentClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        graph.RunAuthoringAction(() =>
        {
            var node = graph.CreateCommentAroundSelection(_pastePosition.X, _pastePosition.Y);
            graph.SelectNode(node);
        });
    }

    // #358: the frames that are drawn become the parts of the graph.
    private void OnDivideGraphClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphWorkspaceViewModel graph) graph.RunAuthoringAction(() => graph.DivideIntoBlocks());
    }

    private void OnAddGraphGroupClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        try { graph.CreateNode(GraphNodeKind.GraphGroup, _pastePosition.X, _pastePosition.Y); }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException) { graph.ReportStatus(ex.Message); }
    }

    private void OnAddCodeClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphWorkspaceViewModel graph)
            graph.RunAuthoringAction(() => graph.SelectNode(graph.CreateCodeNode(_pastePosition.X, _pastePosition.Y)));
    }

    private void OnTurnIntoCodeClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphWorkspaceViewModel graph) graph.RunAuthoringAction(() => graph.TurnIntoCode());
    }

    private void OnTurnIntoCardsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphWorkspaceViewModel { SelectedNode: { } node } graph) graph.RunAuthoringAction(() => graph.TurnIntoCards(node));
    }

    private void OnAddSpawnableGroupClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        try { graph.CreateNode(GraphNodeKind.SpawnableGroup, _pastePosition.X, _pastePosition.Y); }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException) { graph.ReportStatus(ex.Message); }
    }
    private void OnAddCpuParticleClick(object? sender, RoutedEventArgs e) => AddParticle(onGpu: false);
    private void OnAddGpuParticleClick(object? sender, RoutedEventArgs e) => AddParticle(onGpu: true);
    private void OnAddDirectDrawClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphWorkspaceViewModel graph)
            graph.RunAuthoringAction(() => graph.CreateNode(new(DirectDrawSchema.KindName), _pastePosition.X, _pastePosition.Y));
    }
    private void AddParticle(bool onGpu)
    {
        if (DataContext is GraphWorkspaceViewModel graph)
            graph.RunAuthoringAction(() => graph.CreateParticle(onGpu, _pastePosition.X, _pastePosition.Y));
    }

    private void OnNodeTagsClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control control || DataContext is not GraphWorkspaceViewModel graph) return;
        if (graph.SelectedNodes.Count != 1)
        {
            graph.ReportStatus(LocalizationService.Shared.Get("Layers.TagsSelectOne"));
            return;
        }
        var id = graph.SelectedNodes[0].Id;
        ShowTagPicker(control, graph.NodeTags(id), tags => graph.RunAuthoringAction(() => graph.SetNodeTags(id, tags)));
    }

    internal static void ShowTagPicker(Control anchor, IReadOnlyList<string> tags, Action<IReadOnlyList<string>> apply)
    {
        var picker = new TagPickerView { DataContext = new TagPickerViewModel(LiberaFx.Services.Assets.TagCatalog.Current, tags, apply) };
        new Flyout { Content = picker, Placement = PlacementMode.BottomEdgeAlignedRight }.ShowAt(anchor);
    }

    private void OnBreadcrumbClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: GraphBreadcrumb breadcrumb } || DataContext is not GraphWorkspaceViewModel graph)
        {
            return;
        }
        if (breadcrumb.IsSpecialized) return; // it is open
        CloseSpecializedWorkspace();
        if (breadcrumb.IsOverview) graph.ShowRootOverview();
        else if (breadcrumb.IsLocalField)
        {
            if (graph.LocalFieldScopeTree().Children.Count == 0) graph.EnterLocalFieldGraph([]);
            else graph.ShowLocalFieldOverview();
        }
        else if (breadcrumb.IsDrawOrder) graph.ShowDrawOrderOverview();
        else if (breadcrumb.IsLayer && breadcrumb.Depth == 0) graph.EnterLayer(Models.Graph.GraphLayer.Effect);
        else
        {
            graph.NavigateToGraph(breadcrumb.Depth);
            graph.RecordGraphNavigation();
        }
        graph.Document.ActivateEditingWorkspace();
    }

    private void OnNavigateBackClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphWorkspaceViewModel graph)
        {
            graph.NavigateBack();
        }
    }

    private void OnNavigateForwardClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is GraphWorkspaceViewModel graph)
        {
            graph.NavigateForward();
        }
    }

}
