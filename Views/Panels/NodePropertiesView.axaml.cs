using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Input;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Timeline;
using LiberaFx.Views.Windows;

namespace LiberaFx.Views.Panels;

public partial class NodePropertiesView : UserControl
{
    private double _preferredLabelWidth = 124;
    private NodePropertiesPaneViewModel? _observedPane;
    private GraphWorkspaceViewModel? _materialGraph;
    private Guid? _materialRenderer;
    private bool _inspectorAttached;

    public NodePropertiesView()
    {
        InitializeComponent();
        AttachedToVisualTree += (_, _) =>
        {
            _inspectorAttached = true;
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            RefreshLocalizedText();
            ObserveInspector();
        };
        DetachedFromVisualTree += (_, _) =>
        {
            _inspectorAttached = false;
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
            if (_observedPane is not null)
            {
                _observedPane.PropertyChanged -= OnInspectorChanged;
                _observedPane.Graph.Document.PropertyChanged -= OnDocumentChanged;
            }
            _observedPane = null;
        };
        DataContextChanged += (_, _) => { RefreshLocalizedText(); ObserveInspector(); };
    }

    private void OnEditEffectTagsClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control control || DataContext is not NodePropertiesPaneViewModel pane) return;
        var graph = pane.Graph.Document;
        LiberaFx.Views.Graph.GraphEditorView.ShowTagPicker(control, graph.EffectTags,
            tags => graph.RunAuthoringAction(() => graph.SetEffectTags(tags)));
    }

    private void ObserveInspector()
    {
        if (_observedPane is not null)
        {
            _observedPane.PropertyChanged -= OnInspectorChanged;
            _observedPane.Graph.Document.PropertyChanged -= OnDocumentChanged;
        }
        _observedPane = _inspectorAttached ? DataContext as NodePropertiesPaneViewModel : null;
        if (_observedPane is not null)
        {
            _observedPane.PropertyChanged += OnInspectorChanged;
            _observedPane.Graph.Document.PropertyChanged += OnDocumentChanged;
        }
        RefreshMaterialInspector();
    }

    private void OnDocumentChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
    }

    private void OnInspectorChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(NodePropertiesPaneViewModel.InspectorNode) or nameof(NodePropertiesPaneViewModel.Graph))
        {
            if (_observedPane is not null)
            {
                _observedPane.Graph.Document.PropertyChanged -= OnDocumentChanged;
                _observedPane.Graph.Document.PropertyChanged += OnDocumentChanged;
            }
            RefreshMaterialInspector();
        }
    }

    private void RefreshMaterialInspector()
    {
        var pane = DataContext as NodePropertiesPaneViewModel;
        var node = pane?.InspectorNode;
        var topologyVisible = LiberaFx.Models.Graph.ParticleAuthoringCapabilities.TrailChainAvailable &&
            node is not null && pane is not null && pane.Graph.Nodes.Contains(node) &&
            LiberaFx.Models.Graph.ParticleTopology.IsContainer(node.Definition.Kind);
        ParticleTopologyHost.Content = topologyVisible
            ? new LiberaFx.Views.Graph.ParticleTopologyEditorView(pane!.Graph, node!.Id) : null;
        ParticleTopologyHost.IsVisible = topologyVisible;
        var renderer = node is not null && LiberaFx.Models.Graph.CpuParticleSchema.IsRenderer(node.Definition.Kind) ? node.Id : (Guid?)null;
        if (ReferenceEquals(_materialGraph, pane?.Graph) && _materialRenderer == renderer) return;
        _materialGraph = pane?.Graph; _materialRenderer = renderer;
        ParticleMaterialLinksHost.Content = renderer is { } id && pane is not null
            ? new LiberaFx.Views.Graph.ParticleMaterialBindingsView(pane.Graph, id) : null;
        ParticleMaterialLinksHost.IsVisible = renderer is not null;
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => RefreshLocalizedText();

    private void OnTogglePinClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is NodePropertiesPaneViewModel pane) pane.TogglePin();
    }

    private void OnParameterDividerDrag(object? sender, VectorEventArgs e)
    {
        var max = Math.Max(48, ParameterHeader.Bounds.Width - 168);
        _preferredLabelWidth = Math.Clamp(ParameterHeader.ColumnDefinitions[0].Width.Value + e.Vector.X, 48, max);
        UpdateParameterColumns(ParameterHeader.Bounds.Width);
    }

    private void OnParameterHeaderSizeChanged(object? sender, SizeChangedEventArgs e) =>
        UpdateParameterColumns(e.NewSize.Width);

    private void UpdateParameterColumns(double width)
    {
        var maximum = Math.Max(48, width - 168);
        var labelWidth = new GridLength(Math.Clamp(_preferredLabelWidth, 48, maximum));
        ParameterHeader.ColumnDefinitions[0].Width = labelWidth;
        ParameterList.SetValue(ParameterEditorHost.LabelColumnWidthProperty, labelWidth);
    }

    private void RefreshLocalizedText()
    {
        if (DataContext is NodePropertiesPaneViewModel pane) pane.RefreshLocalizedText();
    }

    private void OnDisconnectClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is NodePropertiesPaneViewModel pane &&
            sender is Button { Tag: GraphConnectionViewModel connection })
        {
            pane.Graph.DisconnectConnection(connection);
        }
    }

    // #215 Point Set libraries.
    private void OnSavePointSetLibraryClick(object? sender, RoutedEventArgs e) =>
        (DataContext as NodePropertiesPaneViewModel)?.SavePointSetLibrary();

    private void OnUsePointSetLibraryClick(object? sender, RoutedEventArgs e) =>
        (DataContext as NodePropertiesPaneViewModel)?.UsePointSetLibrary();

    private void OnMakePointSetLibraryLocalClick(object? sender, RoutedEventArgs e) =>
        (DataContext as NodePropertiesPaneViewModel)?.MakePointSetLibraryLocal();

    private async void OnEditGroupCurvesClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel pane ||
            TopLevel.GetTopLevel(this) is not Window owner) return;
        try
        {
            using var editor = pane.CreateGroupCurveEditor();
            var window = new Window
            {
                Title = LocalizationService.Shared.Get("Panels.EditGroupCurves"),
                Width = 1100, Height = 650, MinWidth = 650, MinHeight = 350,
                Content = new CurveEditorView { DataContext = editor }
            };
            await window.ShowDialog(owner);
        }
        catch (Exception ex) { HandlerFailure.Report(this, ex, "Inspector"); }
    }

    private async void OnConfigureGroupItemsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel pane ||
            pane.Graph.SelectedNode is not { IsGraphGroup: true } group ||
            TopLevel.GetTopLevel(this) is not Window owner) return;
        try { await new GroupExposedEditorWindow(pane.Graph, group.Id).ShowDialog(owner); }
        catch (Exception ex) { HandlerFailure.Report(this, ex, "Inspector"); }
    }
}
