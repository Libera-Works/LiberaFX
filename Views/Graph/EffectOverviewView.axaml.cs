using System.ComponentModel;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// The document root (ui: no graph tabs): cards for World Field, World Topology, the
// Attribute Graph, the Effect Graph with its Local Field, and the Draw Order along the bottom. "Edit Graph" enters a card's graph; the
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
        Services.PointSets.PointSetCardStats.Changed -= OnStatsChanged;
        _graph = _attached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is null) return;
        _graph.PropertyChanged += OnGraphChanged;
        Services.PointSets.PointSetCardStats.Changed += OnStatsChanged;
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
    }

    private bool _needsLanguageRefresh;

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (!IsVisible)
        {
            _needsLanguageRefresh = true;
            return;
        }
        Refresh();
    }

    protected override void OnPropertyChanged(Avalonia.AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IsVisibleProperty && IsVisible && _needsLanguageRefresh)
        {
            _needsLanguageRefresh = false;
            Refresh();
        }
    }
    private void OnStatsChanged() => Avalonia.Threading.Dispatcher.UIThread.Post(Refresh);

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
        // #106: each Point Set and its point count, so the card says what is inside without opening it.
        AttributeList.Text = string.Join(Environment.NewLine, _graph.PointSetSources().Take(8).Select(item => text.Get("Layers.PointSetItem", item.Name,
            item.Source is null ? "—"
            : Services.PointSets.PointSetCardStats.Get(item.Source) is { } stats ? text.Get("Layers.PointSetItemPoints", stats.Points)
            : IsGameSource(item.Source) ? text.Get("Layers.PointSetItemGame") : "…")));
        AttributeList.IsVisible = AttributeList.Text.Length > 0;
        var pointSetSources = _graph.PointSetTopologySources();
        AttributeToTopologyArrow.IsVisible = AttributeToTopologyText.IsVisible = pointSetSources.Count > 0;
        AttributeToTopologyText.Text = pointSetSources.Count > 0
            ? text.Get("Layers.AttributeToTopologyItems", string.Join(", ", pointSetSources.Take(6))) : "";
        var owners = _graph.TopologyGraphOwners();
        TopologyOwnerList.Text = owners.Count > 0 ? text.Get("Layers.TopologyOwners", string.Join(", ", owners.Take(8))) : "";
        TopologyOwnerList.IsVisible = owners.Count > 0;
        EffectSummary.Text = text.Get("Layers.EffectCount", _graph.EffectNodeCount);
        LocalFieldSummary.Text = text.Get("Layers.LocalFieldCount", _graph.LocalFieldProviderCount);
        DrawOrderSummary.Text = _graph.DrawOrderSummary();
        QualityLodSummary.Text = _graph.QualityLodSummary();
        // Opening World Field / World Topology for the first time adds the layer: an edit.
        EditWorldField.IsEnabled = !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Field);
        EditWorldTopology.IsEnabled = !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Topology);
        EditAttribute.IsEnabled = !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Attribute);
    }

    private static bool IsGameSource(Models.Graph.GraphNodeSnapshot source) => source.Kind.Value is
        Services.Compilation.PointSetTable.EngineMeshKind or Services.Compilation.PointSetTable.SkeletalMeshKind or
        Services.Compilation.PointSetTable.EngineSplineKind or Services.Compilation.PointSetTable.ExternalPointsKind or
        Services.Compilation.PointSetTable.ParticlesKind or Services.Compilation.PointSetTable.EventsKind or Services.Compilation.PointSetTable.TopologyKind;

    private void OpenLocalField()
    {
        if (_graph is null) return;
        _graph.RunAuthoringAction(() =>
        {
            if (_graph.LocalFieldScopeTree().Children.Count == 0)
                _graph.EnterLocalFieldGraph([]);
            else
                _graph.ShowLocalFieldOverview();
        });
    }

    private void OnEditGraphClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control { Tag: string tag } || _graph is null) return;
        if (tag == "LocalField") { OpenLocalField(); return; }
        if (tag == "DrawOrder") { _graph.RunAuthoringAction(_graph.ShowDrawOrderOverview); return; }
        if (tag == "QualityLod") { _graph.RunAuthoringAction(_graph.ShowQualityLodOverview); return; }
        if (Enum.TryParse<GraphLayer>(tag, out var layer)) _graph.RunAuthoringAction(() => _graph.EnterLayer(layer));
    }

    // A card swallows the press so it does not count as empty space; a double click enters it.
    private void OnCardPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        e.Handled = true;
        if (e.ClickCount != 2 || _graph is null) return;
        if (ReferenceEquals(sender, LocalFieldCard)) { OpenLocalField(); return; }
        if (ReferenceEquals(sender, DrawOrderCard)) { _graph.RunAuthoringAction(_graph.ShowDrawOrderOverview); return; }
        if (ReferenceEquals(sender, QualityLodCard)) { _graph.RunAuthoringAction(_graph.ShowQualityLodOverview); return; }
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
