using System.Collections.Specialized;
using System.ComponentModel;
using System.Text.Json;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Path = Avalonia.Controls.Shapes.Path;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

// World Field, World Topology, the Attribute Graph (#106) and a particle's Topology and Constraint graphs shown as
// nodes that flow from top to bottom: sources at the top, what they feed below. It is a view of the
// current graph level; every edit goes through the workspace (undo, Inspector). Node positions are
// not used: the flow is laid out from the wires, so older graphs need no conversion.
public sealed partial class LayerFlowView : UserControl
{
    private const double CardWidth = 220;
    // Attribute cards are taller: they show counts, the Output's thumbnail and its tags.
    private double CardHeight => _graph?.IsAttributeLayer == true ? 124 : 92;
    private const double ColumnSpacing = 260;
    private const double RowSpacing = 140;
    // The free space between the rows of the Attribute Graph, whose cards have different heights.
    private const double AttributeRowGap = 48;
    private const double DropMargin = 16;
    private const double Margin0 = 40;

    private readonly Canvas _canvas = new() { Background = Brushes.Transparent };
    private readonly ScrollViewer _scroller;
    private readonly TextBlock _title = new() { FontSize = 18, FontWeight = FontWeight.SemiBold, VerticalAlignment = VerticalAlignment.Center };
    private readonly TextBlock _hint = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(16, 0, 16, 8) };
    private readonly Dictionary<Guid, Point> _positions = [];
    private double _contentWidth;
    private double _contentHeight;
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;
    private GraphNodeViewModel? _wireSource;
    private Path? _pendingWire;
    private bool _refreshQueued;
    private bool _wireFromInput;
    private Point? _marqueeStart;
    private bool _marqueeAdditive;
    private Rectangle? _marquee;

    public LayerFlowView()
    {
        // Delete is on the context menu and the Delete / Backspace keys.
        var toolbar = new DockPanel { Margin = new Thickness(16, 10, 16, 6) };
        toolbar.Children.Add(_title);
        _title.Classes.Add("flow-title");
        _hint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        _scroller = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Background = Brushes.Transparent,
            Content = _canvas
        };
        _scroller.SizeChanged += (_, _) => UpdateCanvasSize();
        var root = new DockPanel();
        DockPanel.SetDock(toolbar, Avalonia.Controls.Dock.Top);
        DockPanel.SetDock(_hint, Avalonia.Controls.Dock.Top);
        root.Children.Add(toolbar);
        root.Children.Add(_hint);
        root.Children.Add(_scroller);
        Content = root;
        this.Bind(BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectWindowBackgroundBrush"));
        Focusable = true;
        ActualThemeVariantChanged += (_, _) => QueueRefresh();
        this.GetResourceObservable("EditorInputGrownHeight").Subscribe(new Avalonia.Reactive.AnonymousObserver<object?>(_ => QueueRefresh())); // the cards of shapes are as high as their inputs need

        // A press on empty canvas starts a box selection (Ctrl adds to the selection).
        _canvas.PointerPressed += (_, e) =>
        {
            if (!e.GetCurrentPoint(_canvas).Properties.IsLeftButtonPressed || _graph is null) return;
            _marqueeAdditive = e.KeyModifiers.HasFlag(KeyModifiers.Control);
            if (!_marqueeAdditive) _graph.SelectNode(null);
            _marqueeStart = e.GetPosition(_canvas);
            e.Pointer.Capture(_canvas);
            Focus();
        };
        _canvas.PointerMoved += OnCanvasPointerMoved;
        _canvas.PointerReleased += OnCanvasPointerReleased;
        _canvas.ContextRequested += (_, e) =>
        {
            if (e.TryGetPosition(_canvas, out var point)) ShowContextMenu(point);
            e.Handled = true;
        };
        KeyDown += (_, e) =>
        {
            if (e.Key is Key.Delete or Key.Back && _graph is { } graph)
            {
                graph.RunAuthoringAction(graph.DeleteSelection);
                e.Handled = true;
            }
            else if (e.Key == Key.C && e.KeyModifiers.HasFlag(KeyModifiers.Control))
            {
                _ = CopyAsync();
                e.Handled = true;
            }
            else if (e.Key == Key.V && e.KeyModifiers.HasFlag(KeyModifiers.Control))
            {
                _ = PasteAsync(null);
                e.Handled = true;
            }
            else if (e.Key == Key.Escape && _wireSource is not null)
            {
                CancelWire();
                e.Handled = true;
            }
        };
        AttachedToVisualTree += (_, _) => { _attached = true; Observe(); Refresh(); _savedFiles.Start(); };
        DetachedFromVisualTree += (_, _) => { _attached = false; Observe(); _savedFiles.Stop(); };
        TakePointFiles();
    }

    internal static IBrush ThemeBrush(string key) =>
        Application.Current?.TryGetResource(key, Application.Current.ActualThemeVariant, out var value) == true && value is IBrush brush
            ? brush : Brushes.Gray;

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        Observe();
        Refresh();
    }

    private void Observe()
    {
        if (_graph is not null)
        {
            _graph.Nodes.CollectionChanged -= OnCollectionChanged;
            _graph.Connections.CollectionChanged -= OnCollectionChanged;
            _graph.PropertyChanged -= OnGraphChanged;
            _graph.History.StateChanged -= OnHistoryChanged;
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
            Services.PointSets.PointSetCardStats.Changed -= OnStatsChanged;
        }
        _graph = _attached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is null) return;
        _graph.Nodes.CollectionChanged += OnCollectionChanged;
        _graph.Connections.CollectionChanged += OnCollectionChanged;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.History.StateChanged += OnHistoryChanged;
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        Services.PointSets.PointSetCardStats.Changed += OnStatsChanged;
    }

    // Point counts arrive on a worker thread.
    private void OnStatsChanged() => Avalonia.Threading.Dispatcher.UIThread.Post(QueueRefresh);

    private void OnCollectionChanged(object? sender, NotifyCollectionChangedEventArgs e) => QueueRefresh();
    private void OnHistoryChanged(object? sender, EventArgs e) => QueueRefresh();
    private bool _needsLanguageRefresh;

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (!IsVisible)
        {
            _needsLanguageRefresh = true;
            return;
        }
        QueueRefresh();
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IsVisibleProperty && IsVisible && _needsLanguageRefresh)
        {
            _needsLanguageRefresh = false;
            QueueRefresh();
        }
    }

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsLayerFlow) or nameof(GraphWorkspaceViewModel.RendererJudge) or nameof(GraphWorkspaceViewModel.FadedNodes) or nameof(GraphWorkspaceViewModel.SelectedNode) or
            nameof(GraphWorkspaceViewModel.SelectionCount) or nameof(GraphWorkspaceViewModel.IsReadOnly) or
            nameof(Models.Graph.SharedPointNames))
            QueueRefresh();
    }

    private void QueueRefresh()
    {
        if (_refreshQueued) return;
        _refreshQueued = true;
        Avalonia.Threading.Dispatcher.UIThread.Post(() => { _refreshQueued = false; Refresh(); }, Avalonia.Threading.DispatcherPriority.Background);
    }

    // Rank = longest path from a node without inputs; order within a rank follows the canvas position.
    internal static Dictionary<Guid, Point> Layout(IReadOnlyList<GraphNodeViewModel> nodes, IReadOnlyList<GraphConnectionViewModel> connections,
        Func<GraphNodeViewModel, double>? height = null)
    {
        var parents = nodes.ToDictionary(node => node.Id, _ => new List<Guid>());
        foreach (var edge in connections)
            if (parents.TryGetValue(edge.Target.Id, out var list) && parents.ContainsKey(edge.Source.Id)) list.Add(edge.Source.Id);
        var rank = new Dictionary<Guid, int>();
        int Rank(Guid id, int depth)
        {
            if (rank.TryGetValue(id, out var known)) return known;
            if (depth > nodes.Count) return 0; // a cycle: stop
            var value = parents[id].Count == 0 ? 0 : parents[id].Max(parent => Rank(parent, depth + 1)) + 1;
            rank[id] = value;
            return value;
        }
        foreach (var node in nodes) Rank(node.Id, 0);
        var result = new Dictionary<Guid, Point>();
        var top = Margin0;
        foreach (var row in nodes.GroupBy(node => rank[node.Id]).OrderBy(group => group.Key))
        {
            var column = 0;
            foreach (var node in row.OrderBy(node => node.X).ThenBy(node => node.Y))
                result[node.Id] = new Point(Margin0 + column++ * ColumnSpacing, top);
            top += height is null ? RowSpacing : row.Max(height) + AttributeRowGap;
        }
        return result;
    }

    private void Refresh()
    {
        _rebuilding = true;
        try { Rebuild(); }
        finally { _rebuilding = false; }
    }

    private void Rebuild()
    {
        if (_graph is not { IsLayerFlow: true } graph) { _canvas.Children.Clear(); return; }
        var text = LocalizationService.Shared;
        _title.Text = graph.IsParticleTopologyGraph ? text.Get("Layers.ParticleTopology")
            : graph.IsLocalTopologyGraph ? text.Get("LocalTopology.GraphTitle", graph.CurrentLocalTopologyScope?.Name ?? "")
            : graph.IsConstraintLayer ? text.Get("Layers.ParticleConstraint")
            : graph.IsLocalFieldLayer ? text.Get("LocalField.GraphTitle", graph.CurrentLocalFieldScope?.Name ?? "")
            : graph.IsFieldLayer ? text.Get("Layers.Field") : graph.IsAttributeLayer ? text.Get("Layers.Attribute") : text.Get("Layers.Topology");
        var hint = graph.IsParticleTopologyGraph ? text.Get("Layers.FlowHint.ParticleTopology")
            : graph.IsLocalTopologyGraph ? text.Get("Layers.FlowHint.LocalTopology")
            : graph.IsConstraintLayer ? text.Get("Layers.FlowHint.ParticleConstraint")
            : graph.IsLocalFieldLayer ? text.Get("Layers.FlowHint.LocalField")
            : graph.IsFieldLayer ? text.Get("Layers.FlowHint.Field") : graph.IsAttributeLayer ? text.Get("Layers.FlowHint.Attribute")
            : text.Get("Layers.FlowHint.Topology");
        // An empty graph says what to do; one with cards has it as the tip of its title (#628).
        _hint.Text = hint;
        _hint.IsVisible = graph.Nodes.Count == 0;
        _title.Explained(hint);

        var focused = FocusedField();
        _canvas.Children.Clear();
        _positions.Clear();
        var snapshot = graph.IsAttributeLayer ? graph.CreateCurrentSnapshot() : null;
        foreach (var (id, point) in Layout(graph.Nodes, graph.Connections, graph.IsAttributeLayer ? HeightOf : null))
            _positions[id] = point;
        var width = _positions.Count == 0 ? 0 : _positions.Values.Max(point => point.X) + CardWidth + Margin0;
        var height = _positions.Count == 0 ? 0 : graph.Nodes.Max(node => _positions[node.Id].Y + HeightOf(node)) + Margin0;
        _contentWidth = width;
        _contentHeight = height;
        UpdateCanvasSize();

        foreach (var edge in graph.Connections)
        {
            if (!_positions.TryGetValue(edge.Source.Id, out var from) || !_positions.TryGetValue(edge.Target.Id, out var to)) continue;
            var start = new Point(from.X + CardWidth / 2, from.Y + HeightOf(edge.Source));
            var end = new Point(to.X + CardWidth / 2, to.Y);
            var selected = graph.SelectedConnections.Contains(edge);
            var wire = WirePath(start, end, selected ? ThemeBrush("EffectSelectionBorderBrush") : ThemeBrush("EffectMutedForegroundBrush"), selected ? 3 : 2);
            if (snapshot is not null) MarkWire(wire, AbilityAt(snapshot, edge.Source.Id));
            var hit = WirePath(start, end, Brushes.Transparent, 20);
            var captured = edge;
            hit.PointerPressed += (_, e) =>
            {
                graph.SetSelection([], [captured]);
                Focus();
                e.Handled = true;
            };
            _canvas.Children.Add(wire);
            _canvas.Children.Add(hit);
        }
        foreach (var node in graph.Nodes)
            if (_positions.TryGetValue(node.Id, out var point)) _canvas.Children.Add(Card(graph, node, point, snapshot));
        if (graph.Nodes.Count == 0)
        {
            var empty = new TextBlock { Text = text.Get("Layers.FlowEmpty"), Foreground = ThemeBrush("EffectMutedForegroundBrush") };
            Canvas.SetLeft(empty, Margin0);
            Canvas.SetTop(empty, Margin0);
            _canvas.Children.Add(empty);
        }
        FocusField(focused);
    }

    private void OpenFluid(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        if (graph.CurrentLocalFieldScope is { Container: { } container } scope)
            this.FindAncestorOfType<GraphEditorView>()?.OpenGpuFlow([.. scope.GraphPath, container.Id], node.Id);
    }

    private void UpdateCanvasSize()
    {
        _canvas.Width = Math.Max(_contentWidth, Math.Max(600, _scroller.Bounds.Width));
        _canvas.Height = Math.Max(_contentHeight, Math.Max(400, _scroller.Bounds.Height));
    }

    private static Path WirePath(Point start, Point end, IBrush brush, double thickness)
    {
        var bend = Math.Max(30, (end.Y - start.Y) / 2);
        var geometry = new StreamGeometry();
        using (var context = geometry.Open())
        {
            context.BeginFigure(start, false);
            context.CubicBezierTo(new Point(start.X, start.Y + bend), new Point(end.X, end.Y - bend), end);
        }
        return new Path { Data = geometry, Stroke = brush, StrokeThickness = thickness };
    }

    private Control Card(GraphWorkspaceViewModel graph, GraphNodeViewModel node, Point point, GraphSnapshot? snapshot)
    {
        var selected = graph.SelectedNodes.Contains(node);
        var body = new StackPanel { Spacing = 4 };
        var heading = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 6 };
        var title = new DockPanel();
        var notDrawn = new Controls.NotDrawnMark { State = node.NotDrawn };
        notDrawn.Open += (_, _) => node.OpenNextNotDrawn();
        DockPanel.SetDock(notDrawn, Avalonia.Controls.Dock.Left);
        title.Children.Add(notDrawn);
        title.Children.Add(new TextBlock { Text = node.DisplayName, FontWeight = FontWeight.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
        heading.Children.Add(title);
        if (snapshot is not null && !IsShape(node) && AbilityAt(snapshot, node.Id) is { } mark)
        {
            var chip = AbilityChip(mark);
            Grid.SetColumn(chip, 1);
            heading.Children.Add(chip);
        }
        body.Children.Add(heading);
        // A Custom Topology or Point Attributes card owns a value graph: its card opens it.
        if (node.Definition.RenderGraph is not null)
        {
            var edit = new Button { Content = LocalizationService.Shared.Get("Cpu.RenderGraph.Open"), Padding = new Thickness(8, 2) };
            edit.Click += (_, e) => { graph.EnterGraph(node); e.Handled = true; };
            body.Children.Add(edit);
            if (snapshot is not null) AddAttributeDetails(graph, node, snapshot, body);
        }
        // #183: a fluid in a Local Field graph opens its Fluid Flow.
        else if (GpuParticleEditorService.IsFluid(node.Definition.Kind))
        {
            var open = new Button { Content = LocalizationService.Shared.Get("Cpu.RenderGraph.Open"), Padding = new Thickness(8, 2) };
            open.Click += (_, e) => { OpenFluid(graph, node); e.Handled = true; };
            body.Children.Add(open);
            body.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get(GpuParticleEditorService.IsFluid3D(node.Definition.Kind)
                ? "LocalField.Fluid3D" : "LocalField.Fluid2D"), Foreground = ThemeBrush("EffectMutedForegroundBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
        }
        else if (snapshot is not null) AddAttributeDetails(graph, node, snapshot, body);
        else if (Summary(graph, node) is { Length: > 0 } summary)
            body.Children.Add(new TextBlock { Text = summary, TextWrapping = TextWrapping.Wrap, MaxHeight = 40,
                Foreground = ThemeBrush("EffectMutedForegroundBrush") });
        // #391: the scheme's text colours can be too weak on the grey.
        if (node.IsNotDrawn || node.IsFaded)
            foreach (var line in body.Children.OfType<TextBlock>())
                line.Foreground = node.IsNotDrawn ? Services.Settings.ThemeSettingsService.NotDrawnText : Services.Settings.ThemeSettingsService.FadedText;
        var card = new Border
        {
            Width = CardWidth,
            MinHeight = HeightOf(node),
            Padding = new Thickness(12, 10),
            CornerRadius = new CornerRadius(6),
            BorderThickness = new Thickness(selected ? 2 : 1),
            BorderBrush = selected ? ThemeBrush("EffectSelectionBorderBrush") : ThemeBrush("EffectBorderBrush"),
            Background = ThemeBrush(node.IsNotDrawn ? "EffectNodeNotDrawnBrush" : "EffectSurfaceBrush"),
            Child = graph.IsAttributeLayer ? body : WithPointSet(graph, node, body),
            Tag = node
        };
        LiberaFx.Views.Controls.NotDrawnSurface.SetIsGrey(card, node.IsNotDrawn);
        LiberaFx.Views.Controls.NotDrawnSurface.SetIsFaded(card, node.IsFaded);
        AutomationProperties.SetName(card, node.DisplayName);
        card.PointerPressed += (_, e) =>
        {
            var properties = e.GetCurrentPoint(card).Properties;
            // A right click on an unselected card selects it, so Delete / Copy in the menu act on it.
            if (properties.IsRightButtonPressed && !graph.SelectedNodes.Contains(node)) { graph.SelectNode(node); return; }
            if (!properties.IsLeftButtonPressed) return;
            if (e.KeyModifiers.HasFlag(KeyModifiers.Control)) graph.ToggleSelection(node);
            else graph.SelectNode(node);
            Focus();
            e.Handled = true;
            // A double click on a Point Set Output or a shape opens its viewer (#106), on a fluid its Fluid Flow (#183).
            if (e.ClickCount == 2 && (node.Definition.Kind.Value == LiberaFx.Converter.Cpu.PointSetTable.OutputKind || graph.IsAttributeLayer && IsShape(node)))
                PointSets.PointSetViewerLauncher.Open(this, node);
            else if (e.ClickCount == 2 && GpuParticleEditorService.IsFluid(node.Definition.Kind))
                OpenFluid(graph, node);
        };
        var host = new Canvas { Width = CardWidth, Height = HeightOf(node) + 12 };
        host.Children.Add(card);
        Canvas.SetTop(card, 0);
        if (node.Definition.InputPorts is { Count: > 0 })
            host.Children.Add(Handle(CardWidth / 2 - 6, -6, input: true, node, graph));
        if (HasOutput(node))
        {
            var output = Handle(CardWidth / 2 - 6, HeightOf(node) - 6, input: false, node, graph);
            if (snapshot is not null && AbilityAt(snapshot, node.Id) is { } ability)
                ToolTip.SetTip(output, $"{AbilityText(ability)}: {LocalizationService.Shared.Get($"Layers.Ability.{Mark(ability)}.Tip")}\n{LocalizationService.Shared.Get("Layers.FlowOutput")}");
            host.Children.Add(output);
        }
        Canvas.SetLeft(host, point.X);
        Canvas.SetTop(host, point.Y);
        return host;
    }

    // Topology nodes and Constraint Shapes send on their main output; Topology Output, the Constraint Solver and Field
    // collectors end a chain.
    private static bool HasOutput(GraphNodeViewModel node) =>
        node.Definition.OutputPorts is { Count: > 0 } ||
        node.Definition.PortType is "Topology" or "Constraint" && node.Definition.Kind != TopologyLayer.OutputKind;

    private Control Handle(double x, double y, bool input, GraphNodeViewModel node, GraphWorkspaceViewModel graph)
    {
        var dot = new Ellipse { Width = 12, Height = 12, Fill = ThemeBrush(input ? "EffectBorderBrush" : "EffectSelectionBorderBrush"),
            Cursor = new Cursor(StandardCursorType.Hand) };
        ToolTip.SetTip(dot, LocalizationService.Shared.Get(input ? "Layers.FlowInput" : "Layers.FlowOutput"));
        Canvas.SetLeft(dot, x);
        Canvas.SetTop(dot, y);
        // Either end starts a wire: from an output it drops on a card below, from an input it drops on a card that
        // has an output (dragging "backwards" connects too, instead of starting a box selection).
        dot.PointerPressed += (_, e) =>
        {
            if (graph.IsReadOnly) return;
            _wireSource = node;
            _wireFromInput = input;
            e.Pointer.Capture(_canvas);
            e.Handled = true;
        };
        return dot;
    }

    private void OnCanvasPointerMoved(object? sender, PointerEventArgs e)
    {
        if (_marqueeStart is { } origin)
        {
            var rect = new Rect(origin, e.GetPosition(_canvas)).Normalize();
            if (_marquee is null)
            {
                if (rect.Width < 4 && rect.Height < 4) return;
                _marquee = new Rectangle
                {
                    Stroke = ThemeBrush("EffectSelectionBorderBrush"), StrokeThickness = 1,
                    Fill = ThemeBrush("DockApplicationAccentBrushLow"), IsHitTestVisible = false
                };
                _canvas.Children.Add(_marquee);
            }
            // A refresh (the selection changed on press) clears the canvas; put the box back.
            if (_marquee.Parent is null) _canvas.Children.Add(_marquee);
            Canvas.SetLeft(_marquee, rect.X);
            Canvas.SetTop(_marquee, rect.Y);
            _marquee.Width = rect.Width;
            _marquee.Height = rect.Height;
            return;
        }
        if (_wireSource is null || !_positions.TryGetValue(_wireSource.Id, out var from)) return;
        if (_pendingWire is not null) _canvas.Children.Remove(_pendingWire);
        _pendingWire = _wireFromInput
            ? WirePath(e.GetPosition(_canvas), new Point(from.X + CardWidth / 2, from.Y), ThemeBrush("EffectSelectionBorderBrush"), 2)
            : WirePath(new Point(from.X + CardWidth / 2, from.Y + HeightOf(_wireSource)), e.GetPosition(_canvas),
                ThemeBrush("EffectSelectionBorderBrush"), 2);
        _pendingWire.IsHitTestVisible = false;
        _canvas.Children.Add(_pendingWire);
    }

    private void OnCanvasPointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (_marqueeStart is { } origin)
        {
            var rect = new Rect(origin, e.GetPosition(_canvas)).Normalize();
            var dragged = _marquee is not null;
            _marqueeStart = null;
            if (_marquee is not null) _canvas.Children.Remove(_marquee);
            _marquee = null;
            e.Pointer.Capture(null);
            if (!dragged || _graph is not { } box) return;
            var nodes = box.Nodes.Where(node => _positions.TryGetValue(node.Id, out var at) &&
                new Rect(at, new Size(CardWidth, HeightOf(node))).Intersects(rect)).ToList();
            var edges = box.Connections.Where(edge => WireHits(edge, rect)).ToList();
            if (_marqueeAdditive)
            {
                nodes = [.. box.SelectedNodes.Union(nodes)];
                edges = [.. box.SelectedConnections.Union(edges)];
            }
            box.SetSelection(nodes, edges);
            return;
        }
        if (_wireSource is not { } source || _graph is not { } graph) return;
        var point = e.GetPosition(_canvas);
        // The card plus a margin, so a drop on the input dot (which sits above the card's top edge) connects.
        var fromInput = _wireFromInput;
        var other = graph.Nodes.FirstOrDefault(node => node != source && (!fromInput || HasOutput(node)) &&
            _positions.TryGetValue(node.Id, out var at) && new Rect(at, new Size(CardWidth, HeightOf(node))).Inflate(DropMargin).Contains(point));
        e.Pointer.Capture(null);
        CancelWire();
        if (other is null) return;
        var (from, to) = fromInput ? (other, source) : (source, other);
        graph.RunAuthoringAction(() =>
        {
            if (!TryConnectFlow(graph, from, to, out var error, replaceExisting: true))
                graph.ReportStatus(error ?? LocalizationService.Shared.Get("Layers.FlowCannotConnect"));
        });
    }

    private static bool TryConnectFlow(GraphWorkspaceViewModel graph, GraphNodeViewModel from, GraphNodeViewModel to, out string? error, bool replaceExisting)
    {
        var sourcePortId = from.Definition.OutputPorts?.FirstOrDefault()?.Id;
        var sourceType = from.Definition.GetOutputPortType(sourcePortId);
        string? targetPortId = null;
        if (to.Definition.InputPorts is { Count: > 0 } inPorts)
        {
            var compatible = inPorts.Where(p => string.Equals(p.PortType, sourceType, StringComparison.Ordinal)).ToArray();
            var candidates = compatible.Length > 0 ? compatible : inPorts.ToArray();
            targetPortId = candidates.FirstOrDefault(p => !graph.Connections.Any(c => c.Target == to && c.TargetPortId == p.Id))?.Id
                ?? candidates[0].Id;
        }
        return graph.TryConnectNodes(from, to, out error, targetPortId: targetPortId, sourcePortId: sourcePortId, replaceExisting: replaceExisting);
    }

    // A wire is boxed when any point along its curve is inside the box.
    private bool WireHits(GraphConnectionViewModel edge, Rect box)
    {
        if (!_positions.TryGetValue(edge.Source.Id, out var from) || !_positions.TryGetValue(edge.Target.Id, out var to)) return false;
        var start = new Point(from.X + CardWidth / 2, from.Y + HeightOf(edge.Source));
        var end = new Point(to.X + CardWidth / 2, to.Y);
        var bend = Math.Max(30, (end.Y - start.Y) / 2);
        Point c1 = new(start.X, start.Y + bend), c2 = new(end.X, end.Y - bend);
        for (var i = 0; i <= 24; i++)
        {
            var t = i / 24.0;
            var u = 1 - t;
            var point = new Point(
                u * u * u * start.X + 3 * u * u * t * c1.X + 3 * u * t * t * c2.X + t * t * t * end.X,
                u * u * u * start.Y + 3 * u * u * t * c1.Y + 3 * u * t * t * c2.Y + t * t * t * end.Y);
            if (box.Contains(point)) return true;
        }
        return false;
    }

    private void CancelWire()
    {
        _wireSource = null;
        _wireFromInput = false;
        if (_pendingWire is not null) _canvas.Children.Remove(_pendingWire);
        _pendingWire = null;
    }

    // The node's name-like setting (Field name, Source name, Topology name) and its tags.
    // #363: a Field derived from a Point Set shows it beside its texts; the card keeps its height.
    private static Control WithPointSet(GraphWorkspaceViewModel graph, GraphNodeViewModel node, StackPanel body)
    {
        if (Services.CardPictures.ReferencedResources.PointSetNames(node.ValuesOnly) is not [var name, ..]) return body;
        var picture = new Viewbox
        {
            Height = 44, Margin = new Thickness(6, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center,
            Child = new PointSetPicture(() => graph.ReferencedPointSet(name), named: false)
        };
        Grid.SetColumn(picture, 1);
        return new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), Children = { body, picture } };
    }

    private static string Summary(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        if (graph.IsParticleTopologyGraph && node.Definition.Kind == TopologyLayer.SourceKind)
            return LocalizationService.Shared.Get("Layers.FlowThisParticle");
        var parts = new List<string>();
        // A Constraint card (#193): the links the solver holds, or the kind of a shape.
        if (graph.IsConstraintLayer)
        {
            string Text(string id) => node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is
                { ValueKind: JsonValueKind.String } value ? value.GetString()?.Trim() ?? "" : "";
            if (node.Definition.InputPorts is not null && node.Definition.PortType == "Constraint")
                return LocalizationService.Shared.Get("Constraint.Shape." + Text("shape") switch { "sphere" => "Sphere", "box" => "Box", _ => "Plane" });
            return string.Join(", ", new[] { "stretchTopology", "bendTopology" }.Select(Text).Where(name => name.Length > 0).Select(name => "◆ " + name));
        }
        foreach (var id in new[] { "fieldName", "name", "source" })
            if (node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value &&
                value.GetString() is { Length: > 0 } text)
            {
                parts.Add((id == "name" && node.Definition.Kind == TopologyLayer.OutputKind ? "◆ " : id == "fieldName" ? "◇ " : "") + text);
                break;
            }
        var tags = graph.NodeTags(node.Id);
        if (tags.Count > 0) parts.Add(string.Join(", ", tags));
        return string.Join(" · ", parts);
    }

    // Right click: Add Node > (the nodes of this layer), a separator, then Delete / Copy / Paste.
    private void ShowContextMenu(Point at)
    {
        if (_graph is not { } graph) return;
        var text = LocalizationService.Shared;
        var layer = graph.CurrentLayer;
        var editable = !graph.IsReadOnly;
        var add = new MenuItem { Header = text.Get("Layers.Context.AddNode"), IsEnabled = editable };
        if (layer == GraphLayer.Attribute)
        {
            add.Items.Add(PointFileMenu(graph, at));
            add.Items.Add(ShapeMenu(graph, at));
            var bones = new MenuItem { Header = text.Get("PointSet.Preset.Bones") };
            bones.Click += (_, _) => graph.RunAuthoringAction(() =>
                graph.CreateBonePoints(graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.X) + 240, at.Y));
            add.Items.Add(bones);
            add.Items.Add(new Separator());
        }
        foreach (var definition in graph.AvailableNodeDefinitions.Where(item =>
                     GraphLayers.Allows(item, layer) &&
                     item.Kind != GraphNodeKind.GraphGroup &&
                     item.Kind != GraphNodeKind.Comment &&
                     item.Kind.Value is not ("Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage") &&
                     !GroupBoundarySchema.IsInput(item.Kind) &&
                     !GroupBoundarySchema.IsOutput(item.Kind)))
        {
            var label = string.IsNullOrEmpty(definition.DisplayNameKey) ? definition.Name : text.Get(definition.DisplayNameKey);
            var item = new MenuItem { Header = label };
            Controls.NotDrawnMark.Put(item, graph.NotDrawnKind(definition));
            var captured = definition;
            item.Click += (_, _) => graph.RunAuthoringAction(() =>
            {
                // Read the selection first: creating a node selects it. The new node becomes the
                // selected node's child (one row below); new nodes go to the right of everything,
                // so they land at the end of their row.
                var parent = graph.SelectedNode;
                var x = graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.X) + 240;
                if (GraphWorkspaceViewModel.IsText(captured.Kind)) { PointSets.TextEditorWindow.Add(this, graph, x, at.Y); return; } // #116
                var node = graph.CreateNode(captured.Kind, x, at.Y);
                if (parent is not null && parent != node && HasOutput(parent) && node.Definition.InputPorts is { Count: > 0 })
                    TryConnectFlow(graph, parent, node, out _, replaceExisting: false);
                graph.SelectNode(node);
            });
            add.Items.Add(item);
        }
        add.IsEnabled = editable && add.Items.Count > 0;
        var hasSelection = graph.SelectedNodes.Count > 0 || graph.SelectedConnections.Count > 0;
        var delete = new MenuItem { Header = text.Get("Layers.Context.Delete"), IsEnabled = editable && hasSelection, InputGesture = new KeyGesture(Key.Delete) };
        delete.Click += (_, _) => graph.RunAuthoringAction(graph.DeleteSelection);
        var copy = new MenuItem { Header = text.Get("Layers.Context.Copy"), IsEnabled = graph.SelectedNodes.Count > 0,
            InputGesture = new KeyGesture(Key.C, KeyModifiers.Control) };
        copy.Click += async (_, _) => await CopyAsync();
        var paste = new MenuItem { Header = text.Get("Layers.Context.Paste"), IsEnabled = editable,
            InputGesture = new KeyGesture(Key.V, KeyModifiers.Control) };
        paste.Click += async (_, _) => await PasteAsync(at);
        var menu = new MenuFlyout();
        menu.Items.Add(add);
        menu.Items.Add(new Separator());
        // Tags of a Field or a Point Set Output (#106: also on the Output card).
        // #202: a Local Collect Libera Particles matches this effect's own tagged Point Sets and particles by tag.
        if (graph.SelectedNodes.Count == 1 && (graph.IsFieldLayer || graph.IsAttributeLayer ||
                graph.IsLocalFieldLayer && graph.SelectedNodes[0].BaseDefinition.Kind.Value == "WorldFieldCollectParticles"))
        {
            var selected = graph.SelectedNodes[0];
            var tags = new MenuItem { Header = text.Get("Layers.Card.Tags"), IsEnabled = editable };
            tags.Click += (_, _) => ShowTags(graph, selected, _canvas);
            menu.Items.Add(tags);
        }
        if (graph.SelectedNodes.Count == 1)
            foreach (var item in SprayMenu.Items(graph, graph.SelectedNodes[0].Id)) menu.Items.Add(item); // #399
        if (graph.SelectedNodes.Count == 1)
            foreach (var item in Windows.WritePicturesWindow.MenuItems(this, graph, graph.SelectedNodes[0].Id)) menu.Items.Add(item);
        menu.Items.Add(delete);
        menu.Items.Add(copy);
        menu.Items.Add(paste);
        menu.ShowAt(_canvas, true);
    }

    private async Task CopyAsync()
    {
        if (_graph is not { } graph || graph.SelectedNodes.Count == 0) return;
        try
        {
            var clipboard = TopLevel.GetTopLevel(this)?.Clipboard
                ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Editor.ClipboardUnavailable"));
            await clipboard.SetTextAsync(GraphClipboard.Write(graph.CreateClipboardSnapshot()));
            graph.SetConnectionStatus("Editor.NodesCopied");
        }
        catch (Exception ex)
        {
            graph.SetConnectionStatus("Editor.ClipboardFailed", MessageLocalization.Error(ex.Message));
        }
    }

    // Pastes nodes copied from a Field or Topology graph; nodes this layer does not allow are refused.
    private async Task PasteAsync(Point? at)
    {
        if (_graph is not { IsReadOnly: false } graph) return;
        try
        {
            var clipboard = TopLevel.GetTopLevel(this)?.Clipboard
                ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Editor.ClipboardUnavailable"));
            if (GraphClipboard.Read(await clipboard.TryGetTextAsync(), out var toCheck) is not { } snapshot)
            {
                graph.SetConnectionStatus("Editor.ClipboardNotNodes");
                return;
            }
            var layer = graph.CurrentLayer;
            if (snapshot.Nodes.Any(node => GraphNodeDefinition.Find(node.Kind) is not { } definition || !GraphLayers.Allows(definition, layer)))
            {
                graph.SetConnectionStatus("Layers.Context.PasteWrongLayer");
                return;
            }
            var x = graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.X) + 240;
            graph.RunAuthoringAction(() => graph.PasteSnapshot(snapshot, x, at?.Y ?? 0));
            if (toCheck.Count > 0) graph.SetConnectionStatus("Editor.PastedToCheck", toCheck.Count, toCheck[0].Path, toCheck[0].Text);
        }
        catch (Exception ex)
        {
            graph.SetConnectionStatus("Editor.PasteFailed", MessageLocalization.Error(ex.Message));
        }
    }
}
