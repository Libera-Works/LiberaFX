using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Views.Graph;

public partial class GraphEditorView
{
    private GraphWorkspaceViewModel? _specializedDocument;
    private Guid? _specializedNodeId;
    private FluidWorkspaceView? _fluidWorkspace;
    private ProceduralWorkspaceView? _proceduralWorkspace;
    private ProceduralWorkspaceView? _cardInspector;

    private void ObserveSpecializedWorkspaces(bool subscribe)
    {
        if (_specializedDocument is { } previous)
        {
            previous.GpuEditorRequested -= OpenFluidWorkspace;
            previous.ProceduralEditorRequested -= OpenProceduralWorkspace;
            previous.TopologyEditorRequested -= OpenTopologyWorkspace;
            previous.SpecializedNavigationRequested -= RestoreSpecializedNavigation;
            previous.CardStageSelectionRequested -= SelectCardStage;
            previous.PropertyChanged -= FollowCardGraph;
        }
        _specializedDocument = null;
        if (!subscribe)
        {
            _cardInspector?.CloseInspector();
            CloseSpecializedWorkspace();
            return;
        }
        if (DataContext is not GraphWorkspaceViewModel { IsInlineWorkspace: false } graph) return;
        _specializedDocument = graph.Document;
        _specializedDocument.GpuEditorRequested += OpenFluidWorkspace;
        _specializedDocument.ProceduralEditorRequested += OpenProceduralWorkspace;
        _specializedDocument.TopologyEditorRequested += OpenTopologyWorkspace;
        _specializedDocument.SpecializedNavigationRequested += RestoreSpecializedNavigation;
        _specializedDocument.CardStageSelectionRequested += SelectCardStage;
        _specializedDocument.PropertyChanged += FollowCardGraph;
        UpdateCardInspector();
    }

    private bool PrepareSpecializedWorkspace(object? sender, Guid nodeId)
    {
        if (sender is not GraphWorkspaceViewModel source || _specializedDocument is not { } document ||
            !ReferenceEquals(source.Document, document)) return false;
        CloseSpecializedWorkspace();
        // Maximize an inline editor into its document's graph area, just like CPU Particle.
        document.NavigateToNode(source.GraphPath, nodeId, frameSelection: false);
        if (!document.Nodes.Any(node => node.Id == nodeId)) return false;
        _specializedNodeId = nodeId;
        document.ActivateEditingWorkspace();
        return true;
    }

    /// <summary>Opens a fluid from a screen that is not its graph (the Local Field screen).</summary>
    internal void OpenFluid(IReadOnlyList<Guid> parentPath, Guid nodeId)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        var document = graph.Document;
        document.EnterScopeGraph(parentPath);
        OpenFluidWorkspace(document, nodeId);
    }

    private void OpenFluidWorkspace(object? sender, Guid nodeId)
    {
        if (!PrepareSpecializedWorkspace(sender, nodeId)) return;
        _fluidWorkspace ??= new FluidWorkspaceView();
        _fluidWorkspace.UseDocumentNavigation();
        _fluidWorkspace.PropertyChanged -= OnSpecializedVisibilityChanged;
        _fluidWorkspace.PropertyChanged += OnSpecializedVisibilityChanged;
        SpecializedWorkspace.Content = _fluidWorkspace;
        SpecializedWorkspace.IsVisible = true;
        _fluidWorkspace.Open(_specializedDocument!, nodeId);
        _fluidWorkspace.Workspace!.Refreshed += RefreshSpecializedBreadcrumbs;
        RefreshSpecializedBreadcrumbs(this, EventArgs.Empty);
    }

    private void OpenProceduralWorkspace(object? sender, Guid nodeId)
    {
        if (!PrepareSpecializedWorkspace(sender, nodeId)) return;
        _proceduralWorkspace ??= new ProceduralWorkspaceView { UseDocumentNavigation = true };
        _proceduralWorkspace.PropertyChanged -= OnSpecializedVisibilityChanged;
        _proceduralWorkspace.PropertyChanged += OnSpecializedVisibilityChanged;
        SpecializedWorkspace.Content = _proceduralWorkspace;
        SpecializedWorkspace.IsVisible = true;
        // Open closes an earlier session before making the workspace visible.
        _proceduralWorkspace.Open(_specializedDocument!, nodeId);
        RefreshSpecializedBreadcrumbs(this, EventArgs.Empty);
    }

    private void FollowCardGraph(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.IsCardGraph)) UpdateCardInspector();
    }

    private void UpdateCardInspector()
    {
        if (_specializedDocument is not { IsCardGraph: true } document ||
            TopLevel.GetTopLevel(this)?.DataContext is not ViewModels.Main.MainViewModel main)
        {
            _cardInspector?.CloseInspector();
            return;
        }
        var path = document.GraphPath;
        _cardInspector ??= new ProceduralWorkspaceView();
        _cardInspector.OpenInspector(document.WorkspaceAtPath(path.Take(path.Count - 1).ToArray()), path[^1], main.ActiveGraphProvider);
    }

    private void SelectCardStage(object? sender, Guid stage) => _proceduralWorkspace?.SelectStage(stage);
    private void OnShowStackClick(object? sender, RoutedEventArgs e) => SwitchCardDisplay(false);
    private void OnShowNodesClick(object? sender, RoutedEventArgs e) => SwitchCardDisplay(true);

    private void SwitchCardDisplay(bool nodes)
    {
        if (DataContext is not GraphWorkspaceViewModel graph) return;
        graph.RunAuthoringAction(() => graph.SwitchCardDisplay(nodes));
        // The buttons show the display, also when the click did not change it.
        ShowStackButton.SetCurrentValue(Avalonia.Controls.Primitives.ToggleButton.IsCheckedProperty, graph.IsCardStackOpen);
        ShowNodesButton.SetCurrentValue(Avalonia.Controls.Primitives.ToggleButton.IsCheckedProperty, graph.IsCardGraph);
    }

    internal void OpenEmissionWorkspace(GraphWorkspaceViewModel source, Guid nodeId)
    {
        if (_specializedDocument is not { } document || !ReferenceEquals(source.Document, document)) return;
        var path = source.GraphPath.ToArray();
        CloseSpecializedWorkspace();
        document.NavigateToNode(path, nodeId, frameSelection: false);
        if (document.Nodes.FirstOrDefault(n => n.Id == nodeId) is not { } owner || !document.EnterGraph(owner)) return;
        var stage = document.Nodes.SingleOrDefault(n => LiberaFx.Models.Graph.ParticleEmission.IsStage(n.Definition.Kind));
        if (stage is not null) document.EnterGraph(stage);
        document.ActivateEditingWorkspace();
    }

    // A particle's first Topology, or a card of its Connect: an ordinary graph level inside the particle.
    private void OpenTopologyWorkspace(object? sender, Guid nodeId) => OpenConnectCard(sender, nodeId, null);

    internal void OpenConnectCard(object? sender, Guid nodeId, Guid? card)
    {
        if (sender is not GraphWorkspaceViewModel source || _specializedDocument is not { } document ||
            !ReferenceEquals(source.Document, document)) return;
        var path = source.GraphPath.ToArray();
        CloseSpecializedWorkspace();
        document.RunAuthoringAction(() => _ = card is { } id ? document.EnterConnectCard(path, nodeId, id) : document.EnterParticleTopology(path, nodeId));
        document.ActivateEditingWorkspace();
    }

    private void OnSpecializedVisibilityChanged(object? sender, AvaloniaPropertyChangedEventArgs e)
    {
        if (e.Property == IsVisibleProperty && sender is Control { IsVisible: false } &&
            SpecializedWorkspace.IsVisible && ReferenceEquals(SpecializedWorkspace.Content, sender))
        {
            CloseSpecializedWorkspace();
            _specializedDocument?.RecordGraphNavigation();
        }
    }

    private void RestoreSpecializedNavigation(object? sender, Guid? specialized)
    {
        if (sender is not GraphWorkspaceViewModel graph || specialized is not { } id)
        {
            CloseSpecializedWorkspace();
            return;
        }
        var node = graph.Nodes.FirstOrDefault(item => item.Id == id);
        if (node is null)
        {
            CloseSpecializedWorkspace();
            return;
        }
        if (node.IsGpuParticle)
        {
            OpenFluidWorkspace(graph, id);
        }
        else if (node.IsProcedural)
        {
            OpenProceduralWorkspace(graph, id);
        }
    }

    private void CloseSpecializedWorkspace()
    {
        if (SpecializedWorkspace is null) return;
        _specializedNodeId = null;
        SpecializedWorkspace.IsVisible = false;
        SpecializedWorkspace.Content = null;
        if (_fluidWorkspace?.Workspace is { } gpu) gpu.Refreshed -= RefreshSpecializedBreadcrumbs;
        _fluidWorkspace?.CloseWorkspace();
        _proceduralWorkspace?.CloseWorkspace();
    }

    private void RefreshSpecializedBreadcrumbs(object? sender, EventArgs e)
    {
        if (_specializedNodeId is not { } id || _specializedDocument is null)
        {
            CloseSpecializedWorkspace();
            return;
        }
        if (_specializedDocument.Nodes.FirstOrDefault(node => node.Id == id) is null)
        {
            CloseSpecializedWorkspace();
            return;
        }
        _specializedDocument.RecordSpecializedNavigation(id);
    }
}
