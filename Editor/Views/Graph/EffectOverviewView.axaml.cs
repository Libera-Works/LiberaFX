using System.ComponentModel;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// The document root (ui: no graph tabs), #202: the Attribute card on top; World, Effect and Local in the middle, World and
// Local each a Field / Topology / Constraint triangle; the Draw card (Draw Stack, Quality and LOD) at the bottom. What the
// cards show comes from RootFlow; "Edit Graph" and each triangle tile's Edit button (#245) enter a graph; the breadcrumb's
// document crumb comes back.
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
        if (_graph is not null)
        {
            _graph.PropertyChanged -= OnGraphChanged;
            _graph.History.StateChanged -= OnHistoryChanged;
        }
        Services.PointSets.PointSetCardStats.Changed -= OnStatsChanged;
        _graph = _attached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is null) return;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.History.StateChanged += OnHistoryChanged;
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
    // An edit from elsewhere (an agent, Undo) while the page is open: once for all steps of it.
    private bool _historyRefreshQueued;
    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        if (_historyRefreshQueued || _graph is not { IsRootOverview: true }) return;
        _historyRefreshQueued = true;
        Avalonia.Threading.Dispatcher.UIThread.Post(() =>
        {
            _historyRefreshQueued = false;
            Refresh();
        });
    }

    private void OnCommentLostFocus(object? sender, RoutedEventArgs e) => CommitComment();

    private void OnCommentKeyDown(object? sender, KeyEventArgs e)
    {
        if (e.Key is not (Key.Enter or Key.Escape)) return;
        if (e.Key == Key.Escape) EffectComment.Text = _graph?.EffectComment;
        CommitComment();
        EffectPicture.Focus();
        e.Handled = true;
    }

    private void CommitComment()
    {
        if (_graph is not { CanEditEffectComment: true } graph || (EffectComment.Text ?? "").Trim() == graph.EffectComment) return;
        graph.RunAuthoringAction(() => graph.SetEffectComment(EffectComment.Text ?? ""));
        EffectComment.Text = graph.EffectComment;
    }

    private void OnStatsChanged() => Avalonia.Threading.Dispatcher.UIThread.Post(Refresh);

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsRootOverview) or nameof(GraphWorkspaceViewModel.DocumentName) or
            nameof(GraphWorkspaceViewModel.IsReadOnly) or nameof(GraphWorkspaceViewModel.AutoDestroyWhenIdle) or nameof(GraphWorkspaceViewModel.RendererJudge))
            Refresh();
    }

    /// <summary>The flow the cards show now (tests read it).</summary>
    public RootFlow? Flow { get; private set; }

    private readonly Dictionary<string, Action> _openNotDrawn = [];
    private void OnNotDrawnOpen(object? sender, RoutedEventArgs e) => _openNotDrawn[((Control)sender!).Name!]();

    private void Refresh()
    {
        if (_graph is null || !_graph.IsRootOverview) return;
        var text = LocalizationService.Shared;
        var flow = Flow = _graph.BuildRootFlow();
        var notDrawn = _graph.NotDrawnTiles();
        void Mark(string tile, Border card, Controls.NotDrawnMark mark)
        {
            (mark.State, _openNotDrawn[mark.Name!]) = notDrawn[tile];
            card.Classes.Set("not-drawn", mark.State is not null);
        }
        Mark("Attribute", AttributeCard, AttributeNotDrawn);
        Mark("Effect", EffectCard, EffectNotDrawn);
        TitleText.Text = _graph.DocumentName;
        AttributeSummary.Text = text.Get("Layers.PointSetCount", _graph.PointSetCount);
        // #106 / #202: each Point Set, its badge and its point count, so the card says what is inside without opening it.
        PointSetBadges.Children.Clear();
        foreach (var set in flow.PointSets.Take(12)) PointSetBadges.Children.Add(Badge(set));
        PointSetBadges.IsVisible = PointSetBadges.Children.Count > 0;
        // #245: every arrow shows; the ones the effect uses are strong.
        AttributeToWorldArrow.Classes.Set("used", flow.AttributeToWorld);
        AttributeToEffectArrow.Classes.Set("used", flow.AttributeToEffect);
        EffectToAttributeArrow.Classes.Set("used", flow.EffectToAttribute);
        AttributeToLocalArrow.Classes.Set("used", flow.AttributeToLocal);
        EffectToDrawArrow.Classes.Set("used", _graph.HasDrawEntries);
        // Opening World Field / World Topology / the Attribute Graph for the first time adds the layer: an edit.
        var attribute = !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Attribute);
        WorldTriangle.Content = Triangle("World", flow.World, notDrawn,
            new TileEdit("Field", "EditWorldField", "Layers.FieldDescription", !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Field)),
            new TileEdit("Topology", "EditWorldTopology", "Layers.TopologyDescription", !_graph.IsReadOnly || _graph.HasLayer(GraphLayer.Topology)),
            new TileEdit("WorldConstraint", "EditWorldConstraint", "Root.WorldConstraintHelp", attribute));
        LocalTriangle.Content = Triangle("Local", flow.Local, notDrawn,
            new TileEdit("LocalField", "EditLocalField", "Layers.LocalFieldDescription", true),
            new TileEdit("LocalTopology", "EditLocalTopology", "Layers.LocalTopologyDescription", true),
            new TileEdit("LocalConstraint", "EditLocalConstraint", "Root.LocalConstraintHelp", attribute));
        ToolTip.SetTip(WorldTitle, text.Get("Root.WorldDescription") + "\n" + text.Get("Root.Order"));
        ToolTip.SetTip(LocalTitle, text.Get("Root.LocalDescription") + "\n" + text.Get("Root.Order"));
        WorldEffectLines.Content = EffectLines("World", reads: flow.EffectReadsWorld, writes: flow.EffectWritesWorld, effectOnRight: true);
        LocalEffectLines.Content = EffectLines("Local", reads: flow.EffectReadsLocal, writes: flow.EffectWritesLocal, effectOnRight: false);
        EffectCounts.Children.Clear();
        EffectMiniature.Graph = _graph.CreateSnapshot();
        EffectEmpty.IsVisible = EffectMiniature.IsEmpty;
        EffectCounts.Children.Add(CountMark("CpuParticle", flow.Effect.CpuParticles, Models.Appearance.EditorIcon.Cpu, GraphMiniature.CpuProperty, "EffectOverview.OnCpu"));
        EffectCounts.Children.Add(CountMark("GpuParticle", flow.Effect.GpuParticles, Models.Appearance.EditorIcon.Gpu, GraphMiniature.GpuProperty));
        EffectCounts.Children.Add(CountMark(DirectDrawSchema.KindName, flow.Effect.DirectDraws, Models.Appearance.EditorIcon.DirectDraw, GraphMiniature.DrawProperty));
        if (!EffectComment.IsKeyboardFocusWithin) EffectComment.Text = _graph.EffectComment;
        EffectComment.IsReadOnly = !_graph.CanEditEffectComment;
        EffectWaitsBadge.IsVisible = _graph.StaysUntilStopped; // #257: seen without opening the inspector
        DrawOrderSummary.Text = _graph.DrawOrderSummary();
        QualityLodSummary.Text = _graph.QualityLodSummary();
        EditAttribute.IsEnabled = attribute;
    }

    // The Local screen lists the scopes (root and Spawnable Groups) with their Local Field and Local Topology graphs; with
    // no Spawnable Group the button opens the root's graph straight away.
    private void OpenLocal(bool topology)
    {
        if (_graph is null) return;
        _graph.RunAuthoringAction(() =>
        {
            if (_graph.LocalFieldScopeTree().Children.Count == 0)
            {
                if (topology) _graph.EnterLocalTopologyGraph([]);
                else _graph.EnterLocalFieldGraph([]);
            }
            else
                _graph.ShowLocalFieldOverview();
        });
    }

    // #193: a Constraint is edited where its points are: the Attribute Graph, with its card selected. Several ask which one.
    private void OpenConstraint(Control button, bool world)
    {
        if (_graph is not { } graph) return;
        var cards = (Flow?.Constraints ?? []).Where(item => item.World == world).ToArray();
        void Open(RootConstraint? card) => graph.RunAuthoringAction(() =>
        {
            if (!graph.EnterLayer(GraphLayer.Attribute) || card is null) return;
            graph.SelectNode(graph.Nodes.FirstOrDefault(node => node.Id == card.NodeId));
        });
        if (cards.Length < 2)
        {
            Open(cards.FirstOrDefault());
            return;
        }
        var menu = new MenuFlyout();
        foreach (var card in cards)
        {
            // A TextBlock header: a set's name may hold "_", which a plain text header reads as an access key.
            var item = new MenuItem { Header = new TextBlock { Text = card.PointSet }, Tag = card };
            item.Click += (_, _) => Open(card);
            menu.Items.Add(item);
        }
        FlyoutBase.SetAttachedFlyout(button, menu);
        FlyoutBase.ShowAttachedFlyout(button);
    }

    private void OnEditGraphClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control { Tag: string tag } || _graph is null) return;
        if (tag == "LocalField") { OpenLocal(topology: false); return; }
        if (tag == "LocalTopology") { OpenLocal(topology: true); return; }
        if (tag is "WorldConstraint" or "LocalConstraint") { OpenConstraint((Control)sender, world: tag == "WorldConstraint"); return; }
        if (tag == "DrawOrder") { _graph.RunAuthoringAction(_graph.ShowDrawOrderOverview); return; }
        if (tag == "QualityLod") { _graph.RunAuthoringAction(_graph.ShowQualityLodOverview); return; }
        if (Enum.TryParse<GraphLayer>(tag, out var layer)) _graph.RunAuthoringAction(() => _graph.EnterLayer(layer));
    }

    // A card swallows the press so it does not count as empty space; a double click enters it.
    private void OnCardPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        e.Handled = true;
        if (e.ClickCount != 2 || _graph is null) return;
        if (ReferenceEquals(sender, LocalCard)) { OpenLocal(topology: false); return; }
        if (ReferenceEquals(sender, DrawOrderCard) || ReferenceEquals(sender, DrawStackCard)) { _graph.RunAuthoringAction(_graph.ShowDrawOrderOverview); return; }
        if (ReferenceEquals(sender, QualityLodCard)) { _graph.RunAuthoringAction(_graph.ShowQualityLodOverview); return; }
        var layer = ReferenceEquals(sender, WorldCard) ? GraphLayer.Field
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
