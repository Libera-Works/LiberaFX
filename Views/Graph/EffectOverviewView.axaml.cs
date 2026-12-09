using System.ComponentModel;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// The document root (ui: no graph tabs): cards for World Field, World Topology, the
// Attribute Graph and the Effect Graph with its Local Field. "Edit Graph" enters a card's graph; the
// breadcrumb's document crumb comes back here.
public partial class EffectOverviewView : UserControl
{
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;

    public EffectOverviewView()
    {
        InitializeComponent();
        AttachedToVisualTree += (_, _) => { _attached = true; Observe(); Refresh(); };
        DetachedFromVisualTree += (_, _) => { _attached = false; Observe(); };
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        Observe();
        Refresh();
    }

    private void Observe()
    {
        LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        if (_graph is not null) _graph.PropertyChanged -= OnGraphChanged;
        _graph = _attached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is null) return;
        _graph.PropertyChanged += OnGraphChanged;
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => Refresh();

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsRootOverview) or nameof(GraphWorkspaceViewModel.DocumentName) or
            nameof(GraphWorkspaceViewModel.IsReadOnly))
            Refresh();
    }

    private void Refresh()
    {
        if (_graph is null || !_graph.IsRootOverview) return;
        var text = LocalizationService.Shared;
        TitleText.Text = _graph.DocumentName;
        WorldFieldSummary.Text = text.Get("Layers.FieldCount", _graph.WorldFieldCount);
        WorldTopologySummary.Text = text.Get("Layers.TopologyCount", _graph.WorldTopologyCount);
        AttributeSummary.Text = text.Get("Layers.PointSetCount", _graph.PointSetCount);
        EffectSummary.Text = text.Get("Layers.EffectCount", _graph.EffectNodeCount);
        LocalFieldSummary.Text = text.Get("Layers.LocalFieldCount", _graph.LocalFieldProviderCount);
        // Opening World Field / World Topology for the first time adds the layer: an edit.
        EditWorldField.IsEnabled = !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Field);
        EditWorldTopology.IsEnabled = !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Topology);
        EditAttribute.IsEnabled = !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Attribute);
    }

    private void OnEditGraphClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control { Tag: string tag } || _graph is null) return;
        if (tag == "LocalField") { _graph.RunAuthoringAction(_graph.ShowLocalFieldOverview); return; }
        if (Enum.TryParse<GraphLayer>(tag, out var layer)) _graph.RunAuthoringAction(() => _graph.EnterLayer(layer));
    }

    // A card swallows the press so it does not count as empty space; a double click enters it.
    private void OnCardPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        e.Handled = true;
        if (e.ClickCount != 2 || _graph is null) return;
        if (ReferenceEquals(sender, LocalFieldCard)) { _graph.RunAuthoringAction(_graph.ShowLocalFieldOverview); return; }
        var layer = ReferenceEquals(sender, WorldFieldCard) ? GraphLayer.Field
            : ReferenceEquals(sender, WorldTopologyCard) ? GraphLayer.Topology
            : ReferenceEquals(sender, AttributeCard) ? GraphLayer.Attribute
            : ReferenceEquals(sender, EffectCard) ? GraphLayer.Effect : (GraphLayer?)null;
        if (layer is { } target) _graph.RunAuthoringAction(() => _graph.EnterLayer(target));
    }

    // Empty space: nothing selected, so the Inspector shows the effect's tags and settings.
    private void OnBackgroundPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        _graph?.SelectNode(null);
        _graph?.Document.ActivateEditingWorkspace();
    }
}
