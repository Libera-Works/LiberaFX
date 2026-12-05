using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.ViewModels.Graph;
using System.Text.Json;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using Avalonia.Controls.Templates;
using Avalonia.Threading;

namespace LiberaFx.Views.Graph;

public partial class GraphEditorView : UserControl
{
    private async void OnCopyClick(object? sender, RoutedEventArgs e) => await CopySelectionAsync(false);

    private async void OnCutClick(object? sender, RoutedEventArgs e) => await CopySelectionAsync(true);

    private async void OnPasteClick(object? sender, RoutedEventArgs e) => await PasteAsync();
    private void PopulateAddNodeMenu(GraphWorkspaceViewModel graph)
    {
        AddNodeMenu.Items.Clear();
        var entries = NodeCatalogViewModel.BuildEntries(graph, graph.GroupAssets, graph.NodeDefinitions);
        var categories = new Dictionary<(MenuItem? Parent, string Segment), MenuItem>();
        foreach (var group in NodeCatalogViewModel.GroupEntries(entries))
        {
            var creatableNodes = group.Nodes.Where(entry => entry.CanCreate).ToArray();
            if (creatableNodes.Length == 0) continue;
            var segments = group.Name.Split('/', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
            if (segments.Length == 0) segments = [group.Name];
            MenuItem? parent = null;
            foreach (var segment in segments)
            {
                if (!categories.TryGetValue((parent, segment), out var categoryItem))
                {
                    categoryItem = new MenuItem { Header = segment };
                    categories[(parent, segment)] = categoryItem;
                    if (parent is null) AddNodeMenu.Items.Add(categoryItem);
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
                var captured = entry;
                nodeItem.Click += (_, _) => AddCatalogEntryAt(graph, captured, _pastePosition);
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
            else if (entry.WorldFieldName is { } field) created = graph.CreateWorldFieldNode(field, position.X, position.Y);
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

    private void OnAddGraphGroupClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        try { graph.CreateNode(GraphNodeKind.GraphGroup, _pastePosition.X, _pastePosition.Y); }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException) { graph.ReportStatus(ex.Message); }
    }

    private void OnAddSpawnableGroupClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        try { graph.CreateNode(GraphNodeKind.SpawnableGroup, _pastePosition.X, _pastePosition.Y); }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException) { graph.ReportStatus(ex.Message); }
    }
    private void OnAddCpuParticleClick(object? sender, RoutedEventArgs e) => AddParticle("CpuParticle");
    private void OnAddGpuParticleClick(object? sender, RoutedEventArgs e) => AddParticle("GpuParticle");
    private void AddParticle(string kind)
    {
        if (DataContext is GraphWorkspaceViewModel graph)
            graph.RunAuthoringAction(() => graph.CreateNode(new(kind), _pastePosition.X, _pastePosition.Y));
    }

    private void OnLayerTabClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control { Tag: string tag } control || DataContext is not GraphWorkspaceViewModel graph) return;
        if (Enum.TryParse<Models.Graph.GraphLayer>(tag, out var layer)) graph.RunAuthoringAction(() => graph.EnterLayer(layer));
        // Keep the toggle showing the actual layer even when switching was refused.
        if (control is ToggleButton toggle) toggle.IsChecked = graph.CurrentLayer.ToString() == tag;
    }

    private void OnEffectTagsClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control control || DataContext is not GraphWorkspaceViewModel graph) return;
        ShowTagPicker(control, graph.EffectTags, tags => graph.RunAuthoringAction(() => graph.SetEffectTags(tags)));
    }

    private void OnNodeTagsClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control control || DataContext is not GraphWorkspaceViewModel graph) return;
        if (graph.SelectedNodes.Count != 1)
        {
            graph.ReportStatus("Select one node to edit its tags.");
            return;
        }
        var id = graph.SelectedNodes[0].Id;
        ShowTagPicker(control, graph.NodeTags(id), tags => graph.RunAuthoringAction(() => graph.SetNodeTags(id, tags)));
    }

    private static void ShowTagPicker(Control anchor, IReadOnlyList<string> tags, Action<IReadOnlyList<string>> apply)
    {
        var picker = new TagPickerView { DataContext = new TagPickerViewModel(LiberaFx.Services.Assets.TagCatalog.Current, tags, apply) };
        new Flyout { Content = picker, Placement = PlacementMode.BottomEdgeAlignedRight }.ShowAt(anchor);
    }

    private void OnLayerCardClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control { Tag: string tag } || DataContext is not GraphWorkspaceViewModel graph) return;
        graph.ShowStartCards = false;
        if (Enum.TryParse<Models.Graph.GraphLayer>(tag, out var layer)) graph.RunAuthoringAction(() => graph.EnterLayer(layer));
    }

    private void OnBreadcrumbClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: GraphBreadcrumb breadcrumb } || DataContext is not GraphWorkspaceViewModel graph)
        {
            return;
        }
        if (breadcrumb.IsKernel)
        {
            return;
        }
        if (breadcrumb.IsSpecialized)
        {
            if (ReferenceEquals(SpecializedWorkspace.Content, _topologyWorkspace) &&
                _specializedNodeId is { } specializedId &&
                breadcrumb.Depth == graph.CurrentGraphPath.Count + 1 &&
                graph.Nodes.FirstOrDefault(node => node.Id == specializedId)?.IsGpuParticle == true)
            {
                OpenGpuWorkspace(graph, specializedId);
                return;
            }
            _gpuWorkspace?.Workspace?.Back();
            return;
        }
        CloseSpecializedWorkspace();
        graph.NavigateToGraph(breadcrumb.Depth);
        graph.RecordGraphNavigation();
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
