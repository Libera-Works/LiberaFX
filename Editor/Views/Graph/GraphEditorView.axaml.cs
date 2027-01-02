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
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Procedural;
using System.Text.Json;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using Avalonia.Controls.Templates;
using Avalonia.Threading;

namespace LiberaFx.Views.Graph;

public partial class GraphEditorView : UserControl
{
    private bool _isPanning;
    private bool _panMoved;
    private bool _panCanMove;
    private MouseButton _panButton;
    private Point _panStart;
    private Vector _panOffset;
    private GraphConnectionViewModel? _contextMenuConnection;
    private double _zoom = 1;
    private bool _updatingZoomSlider;
    private const double OriginStep = 2400;
    private Vector _graphOrigin = new(OriginStep, OriginStep);
    internal double OriginX => _graphOrigin.X;
    internal double OriginY => _graphOrigin.Y;
    private readonly ScaleTransform _graphScale = new(1, 1);
    private bool _viewportInitialized;
    /// <summary>The part of the graph that is in the window.</summary>
    internal Rect ViewArea => new(GraphScrollViewer.Offset.X / _zoom - _graphOrigin.X, GraphScrollViewer.Offset.Y / _zoom - _graphOrigin.Y,
        GraphScrollViewer.Viewport.Width / _zoom, GraphScrollViewer.Viewport.Height / _zoom);
    private bool _isSelecting;
    private Point _selectionStart;
    private GraphNodeViewModel[] _selectionBefore = [];
    private GraphConnectionViewModel[] _wireSelectionBefore = [];
    private Point _pastePosition = new(80, 80);
    private Point? _lastGraphPointer;
    private Point _nodeSearchPosition;
    private GraphWorkspaceViewModel? _observedGraph;
    private readonly HashSet<GraphNodeViewModel> _observedNodes = [];
    private readonly CardGraphPictures _pictures = new();
    private readonly CardReferencePictures _references;
    internal CardReferencePictures ReferencePictures => _references;
    public GraphEditorView()
    {
        InitializeComponent();
        NodeSearchResults.ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<NodeCatalogEntryViewModel>((entry, _) => entry is null ? null
            : new Controls.SearchRow(new Controls.NotDrawnMark { Jumps = false, State = entry.NotDrawn }, entry.Name, "", entry.Group));
        Controls.SearchRow.Describe<NodeCatalogEntryViewModel>(NodeSearchResults, entry => Controls.SearchRow.Join(entry.Name, entry.Group, entry.NotDrawn is { IsNotDrawn: true } mark ? mark.Text : null));
        // A view of its own may lie over the canvas, for a layer or a particle.
        _references = new(() => GraphScrollViewer.IsEffectivelyVisible ? SceneLayer.VisibleArea.Translate(-_graphOrigin) : null);
        GraphCanvas.RenderTransform = _graphScale;
        CommentCards.Origin = NodeCards.Origin = _graphOrigin;
        SceneLayer.GraphOrigin = _graphOrigin;
        ConnectionLayer.GraphOrigin = _graphOrigin;
        DraggedConnectionLayer.GraphOrigin = _graphOrigin;
        GraphScrollViewer.AddHandler(InputElement.PointerWheelChangedEvent, OnViewportPointerWheelChanged,
            RoutingStrategies.Tunnel);
        GraphScrollViewer.AddHandler(InputElement.PointerReleasedEvent, OnViewportPointerReleased,
            RoutingStrategies.Tunnel);
        GraphScrollViewer.AddHandler(Control.RequestBringIntoViewEvent, (_, e) => e.Handled = true,
            RoutingStrategies.Tunnel);
        GraphCanvas.AddHandler(Control.ContextRequestedEvent, (_, e) =>
        {
            if (e.Source is not Visual visual || !visual.GetSelfAndVisualAncestors().OfType<TextBox>().Any())
            {
                e.Handled = true;
            }
        }, RoutingStrategies.Tunnel);
        AddHandler(InputElement.PointerPressedEvent, (_, e) =>
        {
            if (OwnsInput(e.Source) && DataContext is GraphWorkspaceViewModel graph)
            {
                graph.ActivateEditingWorkspace();
                var point = e.GetCurrentPoint(GraphCanvas);
                var hitNode = HitCard(e.Source);
                if (!graph.IsReadOnly && point.Properties.IsRightButtonPressed && hitNode?.IsBlankCommentArea(e) == true)
                {
                    Focus();
                    _pastePosition = ToGraphPoint(e.GetPosition(GraphCanvas));
                    _contextMenuConnection = GraphSceneLayer.HitTestConnection(graph, _pastePosition, WireHitTolerance());
                    NewGraphGroupMenu.IsVisible = graph.CanCreateNode(GraphNodeKind.GraphGroup, out string? _);
                    NewSpawnableGroupMenu.IsVisible = true;
                    AddRerouteMenu.IsVisible = _contextMenuConnection is not null || graph.SelectedConnections.Count > 0;
                    DivideGraphMenu.IsVisible = graph.CanDivideByFrames;
                    BeginViewportPan(e, MouseButton.Right,
                        ShortcutService.Shared.GraphPanButton is "Right" or "Right + Middle");
                }
                else if (point.Properties.IsLeftButtonPressed && hitNode?.ShouldFocusGraphOnBlankComment(e) == true)
                {
                    Focus();
                    _lastGraphPointer = ToGraphPoint(point.Position);
                    e.Handled = true;
                }
            }
        }, RoutingStrategies.Tunnel);
        // A wheel reaching an inline scroll limit must not scroll/zoom the outer editor.
        AddHandler(InputElement.PointerWheelChangedEvent, (_, e) =>
        {
            if (DataContext is GraphWorkspaceViewModel { IsInlineWorkspace: true } && OwnsInput(e.Source))
                e.Handled = true;
        }, RoutingStrategies.Bubble, true);
        AttachedToVisualTree += (_, _) => Dispatcher.UIThread.Post(InitializeViewport);
        AttachedToVisualTree += (_, _) => LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        DetachedFromVisualTree += (_, _) => LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        AttachedToVisualTree += (_, _) => ObserveDefinitionChanges(true);
        DetachedFromVisualTree += (_, _) => ObserveDefinitionChanges(false);
    }

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (_specializedNodeId is not null) RefreshSpecializedBreadcrumbs(sender, e);
        _searchEntries = null;
        if (NodeSearchPopup.IsOpen) RefreshNodeSearch();
    }

    private void OnNodeDefinitionsChanged(object? sender, EventArgs e)
    {
        _searchEntries = null;
        if (NodeSearchPopup.IsOpen) RefreshNodeSearch();
    }

    private void ObserveDefinitionChanges(bool subscribe)
    {
        ObserveSpecializedWorkspaces(subscribe);
        _pictures.Attach(subscribe ? DataContext as GraphWorkspaceViewModel : null);
        _references.Attach(subscribe ? DataContext as GraphWorkspaceViewModel : null);
        if (_observedGraph is not null)
        {
            _observedGraph.FrameSelectionRequested -= OnFrameSelectionRequested;
            _observedGraph.HierarchyChanging -= OnHierarchyChanging;
            _observedGraph.HierarchyChanged -= OnHierarchyChanged;
            if (subscribe)
            {
                _observedGraph.FrameSelectionRequested += OnFrameSelectionRequested;
                _observedGraph.HierarchyChanging += OnHierarchyChanging;
                _observedGraph.HierarchyChanged += OnHierarchyChanged;
            }
        }
        if (_observedGraph?.NodeDefinitions is not { } definitions) return;
        definitions.Changed -= OnNodeDefinitionsChanged;
        if (subscribe) definitions.Changed += OnNodeDefinitionsChanged;
    }

    private void OnFrameSelectionRequested(object? sender, EventArgs e) =>
        Dispatcher.UIThread.Post(() =>
        {
            if (!ReferenceEquals(DataContext, sender) || TopLevel.GetTopLevel(this) is null) return;
            InitializeViewport();
            FrameSelection();
        }, DispatcherPriority.Loaded);

    internal Point ToGraphPoint(Point canvasPoint) =>
        new(canvasPoint.X - _graphOrigin.X, canvasPoint.Y - _graphOrigin.Y);

    internal Point? GraphPointToOverlay(Point point, GraphInteractionOverlay overlay) =>
        GraphCanvas.TranslatePoint(new Point(point.X + _graphOrigin.X, point.Y + _graphOrigin.Y), overlay);

    internal void ShowInteractionWires(GraphWorkspaceViewModel graph,
        IEnumerable<GraphConnectionViewModel> connections, bool pending = false)
    {
        var list = connections as GraphConnectionViewModel[] ?? connections.ToArray();
        var useRootOverlay = graph.IsInlineWorkspace;
        ConnectionLayer.SetHiddenConnections(list, pending);
        DraggedConnectionLayer.SetOnlyConnections(useRootOverlay ? null : list, pending && !useRootOverlay);
        var root = this.GetSelfAndVisualAncestors().OfType<GraphEditorView>().Last();
        if (useRootOverlay)
            root.InteractionOverlay.Show(this, graph, list, pending);
        else
            root.InteractionOverlay.Clear(this);
    }

    internal void ClearInteractionWires()
    {
        ConnectionLayer.SetHiddenConnections(null, false);
        DraggedConnectionLayer.SetOnlyConnections(null);
        var root = this.GetSelfAndVisualAncestors().OfType<GraphEditorView>().LastOrDefault();
        root?.InteractionOverlay.Clear(this);
    }

    private double WireHitTolerance()
    {
        var root = TopLevel.GetTopLevel(this);
        if (root is not null && GraphCanvas.TranslatePoint(new Point(0, 0), root) is { } origin &&
            GraphCanvas.TranslatePoint(new Point(1, 0), root) is { } unit)
        {
            return 10.0 / Math.Max(0.001, ((Vector)(unit - origin)).Length);
        }
        return 10.0 / Math.Max(0.001, _zoom);
    }

    internal double DebugZoom => _zoom;
    private bool OwnsInput(object? source)
    {
        if (source is not Visual visual) return true;
        foreach (var ancestor in visual.GetSelfAndVisualAncestors())
        {
            if (ancestor is ProceduralWorkspaceView or FluidWorkspaceView) return false;
            if (ancestor is GraphEditorView editor) return ReferenceEquals(editor, this);
        }
        return true;
    }

    private void OnHierarchyChanging(object? sender, string key)
    {
        if (sender is GraphWorkspaceViewModel graph)
            SaveCameraState(graph, key);
    }

    private void OnHierarchyChanged(object? sender, string key)
    {
        if (sender is not GraphWorkspaceViewModel graph) return;
        Dispatcher.UIThread.Post(() =>
        {
            if (!ReferenceEquals(DataContext, graph) || TopLevel.GetTopLevel(this) is null) return;
            RestoreCameraState(graph, key);
        }, DispatcherPriority.Loaded);
    }

    private void SaveCameraState(GraphWorkspaceViewModel graph, string key)
    {
        if (!_viewportInitialized || GraphScrollViewer is null || GraphScrollViewer.Viewport.Width <= 0) return;
        graph.CameraStates[key] = new GraphWorkspaceViewModel.GraphCameraState(
            _zoom,
            GraphScrollViewer.Offset.X - _graphOrigin.X * _zoom,
            GraphScrollViewer.Offset.Y - _graphOrigin.Y * _zoom);
    }

    private void RestoreCameraState(GraphWorkspaceViewModel graph, string key)
    {
        InitializeViewport();
        UpdateCanvasExtent();
        if (graph.CameraStates.TryGetValue(key, out var state))
        {
            _zoom = Math.Clamp(state.Zoom, 0.05, 4);
            _graphScale.ScaleX = _zoom;
            _graphScale.ScaleY = _zoom;
            UpdateZoomExtent();
            var offset = new Vector(_graphOrigin.X * _zoom + state.RelativeOffsetX,
                                    _graphOrigin.Y * _zoom + state.RelativeOffsetY);
            EnsureViewportExtent(offset);
            GraphScrollViewer.UpdateLayout();
            GraphScrollViewer.Offset = offset;
            UpdateSceneViewport();
        }
        else
        {
            _zoom = 1;
            _graphScale.ScaleX = _zoom;
            _graphScale.ScaleY = _zoom;
            UpdateZoomExtent();
            var offset = _graphOrigin * _zoom;
            EnsureViewportExtent(offset);
            GraphScrollViewer.UpdateLayout();
            GraphScrollViewer.Offset = offset;
            UpdateSceneViewport();
            FrameNodes(graph.Nodes, maximumZoom: 1); // a level that opens for the first time shows all it has
        }
        GraphCanvas.InvalidateVisual();
        ConnectionLayer.InvalidateVisual();
        DraggedConnectionLayer.InvalidateVisual();
        _updatingZoomSlider = true;
        ZoomSlider.Value = Math.Log2(_zoom);
        _updatingZoomSlider = false;
        ZoomText.Text = $"{_zoom:P0}";
    }

    private void InitializeViewport()
    {
        if (_viewportInitialized) return;
        _viewportInitialized = true;
        UpdateCanvasExtent();
        GraphScrollViewer.UpdateLayout();
        if (_observedGraph is { } graph && graph.CameraStates.TryGetValue(graph.CurrentHierarchyKey, out var state))
        {
            RestoreCameraState(graph, graph.CurrentHierarchyKey);
            return;
        }
        GraphScrollViewer.Offset = _graphOrigin * _zoom;
        UpdateSceneViewport();
        if (_observedGraph is not null) FrameNodes(_observedGraph.Nodes, maximumZoom: 1);
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        if (_observedGraph is not null)
        {
            SaveCameraState(_observedGraph, _observedGraph.CurrentHierarchyKey);
            _observedGraph.Nodes.CollectionChanged -= OnNodesChanged;
        }
        ObserveDefinitionChanges(false);
        foreach (var node in _observedNodes) node.PropertyChanged -= OnNodePositionChanged;
        _observedNodes.Clear();
        _observedGraph = DataContext as GraphWorkspaceViewModel;
        if (_observedGraph is not null) _observedGraph.Nodes.CollectionChanged += OnNodesChanged;
        ObserveDefinitionChanges(TopLevel.GetTopLevel(this) is not null);
        SynchronizeNodes();
        if (_observedGraph is not null && _viewportInitialized && TopLevel.GetTopLevel(this) is not null)
        {
            var graph = _observedGraph;
            Dispatcher.UIThread.Post(() =>
            {
                if (!ReferenceEquals(DataContext, graph) || TopLevel.GetTopLevel(this) is null) return;
                RestoreCameraState(graph, graph.CurrentHierarchyKey);
            }, DispatcherPriority.Loaded);
        }
        base.OnDataContextChanged(e);
    }

    private void OnNodesChanged(object? sender, NotifyCollectionChangedEventArgs e) => SynchronizeNodes();

    private void SynchronizeNodes()
    {
        if (_specializedNodeId is { } id && _observedGraph?.Nodes.Any(node => node.Id == id) != true)
            CloseSpecializedWorkspace();
        var current = _observedGraph?.Nodes.ToHashSet() ?? [];
        foreach (var node in _observedNodes.Except(current).ToArray())
        {
            node.PropertyChanged -= OnNodePositionChanged;
            _observedNodes.Remove(node);
        }
        foreach (var node in current.Except(_observedNodes))
        {
            node.PropertyChanged += OnNodePositionChanged;
            _observedNodes.Add(node);
        }
        UpdateCanvasExtent();
    }

    private void OnNodePositionChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphNodeViewModel.DisplayX) or nameof(GraphNodeViewModel.DisplayY) or
            nameof(GraphNodeViewModel.CommentHeight) or nameof(GraphNodeViewModel.IsExpressionNode))
            UpdateCanvasExtent();
        else if (e.PropertyName is nameof(GraphNodeViewModel.RenderedWidth))
            QueueCanvasExtent(); // all cards of a level say it when its connections come
    }

    /// <summary>The cards of the open level are coming, or have all come.</summary>
    internal void ShowFilling(bool isFilling) => ConnectionLayer.IsFilling = isFilling;

    internal int MadeCards => NodeCards.MadeCards;

    private bool _extentQueued;
    /// <summary>For the cards that take their size: once for all of them.</summary>
    internal void QueueCanvasExtent()
    {
        if (_extentQueued) return;
        _extentQueued = true;
        Dispatcher.UIThread.Post(() =>
        {
            _extentQueued = false;
            UpdateCanvasExtent();
        });
    }

    internal void UpdateCanvasExtent()
    {
        if (GraphCanvas is null) return;
        var visibleNodes = _observedNodes.Where(n => !n.IsExpressionNode).ToArray();
        var minX = visibleNodes.Select(n => n.DisplayX).DefaultIfEmpty(0).Min();
        var minY = visibleNodes.Select(n => n.DisplayY).DefaultIfEmpty(0).Min();
        var shiftX = Math.Max(0, Math.Ceiling((-minX - _graphOrigin.X + 200) / OriginStep) * OriginStep);
        var shiftY = Math.Max(0, Math.Ceiling((-minY - _graphOrigin.Y + 200) / OriginStep) * OriginStep);
        if (shiftX > 0 || shiftY > 0) ShiftOrigin(shiftX, shiftY);
        // This runs for every card that moves or changes its size, and the width of a card is slow to reckon: only a card that
        // can reach over the edge is asked (#364).
        var width = Math.Max(GraphCanvas.Width, _graphOrigin.X + 1600);
        foreach (var node in visibleNodes)
        {
            var left = _graphOrigin.X + node.DisplayX + 200;
            if (node.IsComment || node.IsInlineExpanded || left + GraphNodeViewModel.MaxCardWidth > width) width = Math.Max(width, left + node.RenderedWidth);
        }
        GraphCanvas.Width = width;
        GraphCanvas.Height = Math.Max(GraphCanvas.Height,
            _graphOrigin.Y + Math.Max(1000, visibleNodes.Select(n => n.DisplayY + n.RenderedHeight + 200).DefaultIfEmpty(1000).Max()));
        UpdateZoomExtent();
    }

    private void UpdateZoomExtent()
    {
        ZoomHost.Width = GraphCanvas.Width * _zoom;
        ZoomHost.Height = GraphCanvas.Height * _zoom;
    }

    private void ShiftOrigin(double x, double y)
    {
        if (x == 0 && y == 0) return;
        _graphOrigin += new Vector(x, y);
        GraphCanvas.Width += x;
        GraphCanvas.Height += y;
        UpdateZoomExtent();
        CommentCards.Origin = NodeCards.Origin = _graphOrigin;
        SceneLayer.GraphOrigin = _graphOrigin;
        ConnectionLayer.GraphOrigin = _graphOrigin;
        DraggedConnectionLayer.GraphOrigin = _graphOrigin;
        if (_viewportInitialized)
        {
            var delta = new Vector(x * _zoom, y * _zoom);
            _panOffset += delta;
            GraphScrollViewer.UpdateLayout();
            GraphScrollViewer.Offset += delta;
        }
    }

}
