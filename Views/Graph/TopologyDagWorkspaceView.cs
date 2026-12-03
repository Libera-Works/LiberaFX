using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

public sealed class TopologyDagWorkspaceView : UserControl
{
    private const double NodeWidth = 200;
    private const double NodeHeight = 76;
    private const double ColSpacing = 240;
    private const double RowSpacing = 126;

    private GraphWorkspaceViewModel? _ownerGraph;
    private Guid _systemNodeId;
    private readonly Canvas _canvas = new() { Width = 2000, Height = 1400, Background = new SolidColorBrush(Color.Parse("#14171C")) };
    private readonly TextBlock _status = new() { TextWrapping = TextWrapping.Wrap, Foreground = Brushes.LightGray };
    private readonly ComboBox _addKindCombo = new() { Width = 170 };

    private Guid? _selectedId;
    private (Guid ParentId, Guid ChildId)? _selectedEdge;
    private Guid? _wiringParentId;
    private Guid? _wiringChildId;
    private Avalonia.Controls.Shapes.Path? _pendingWire;
    private Guid? _draggingNodeId;
    private Border? _draggingCard;
    private Point _dragPointerStart;
    private Point _dragNodeStart;
    private Point _dragCurrentPos;
    private readonly Button _disconnectButton = new() { Content = "Disconnect", IsEnabled = false };
    private readonly Button _autoLayoutButton = new() { Content = "Auto Layout" };
    private readonly Dictionary<Guid, Point> _nodePositions = new();
    private readonly List<(Guid ParentId, Guid ChildId, Avalonia.Controls.Shapes.Path Wire, Avalonia.Controls.Shapes.Path HitWire)> _wireVisuals = [];

    public TopologyDagWorkspaceView()
    {
        foreach (var kind in Enum.GetValues<ParticleTopologyGraphNodeKind>())
            _addKindCombo.Items.Add(kind);
        _addKindCombo.SelectedIndex = 0;

        var addButton = new Button { Content = "+ Add" };
        addButton.Click += (_, _) => OnAddNode(_addKindCombo.SelectedItem is ParticleTopologyGraphNodeKind k ? k : ParticleTopologyGraphNodeKind.Chain);

        _disconnectButton.Click += (_, _) => OnDeleteSelected();
        _autoLayoutButton.Click += (_, _) => OnAutoLayout();

        var backButton = new Button
        {
            Content = "← Back",
            Padding = new Thickness(10, 4)
        };
        backButton.Click += (_, _) => IsVisible = false;

        var toolbar = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 8,
            Margin = new Thickness(10, 8),
            Children = { backButton, _addKindCombo, addButton, _disconnectButton, _autoLayoutButton }
        };

        var scroller = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = _canvas
        };

        var root = new DockPanel();
        DockPanel.SetDock(toolbar, Avalonia.Controls.Dock.Top);
        DockPanel.SetDock(_status, Avalonia.Controls.Dock.Bottom);
        _status.Margin = new Thickness(10, 6);
        root.Children.Add(toolbar);
        root.Children.Add(_status);
        root.Children.Add(scroller);
        Content = root;

        _canvas.ContextMenu = BuildCanvasContextMenu();
        _canvas.PointerMoved += OnCanvasPointerMoved;
        _canvas.PointerReleased += OnCanvasPointerReleased;
        _canvas.PointerPressed += (_, e) =>
        {
            if (e.GetCurrentPoint(_canvas).Properties.IsLeftButtonPressed)
            {
                _selectedId = null;
                _selectedEdge = null;
                SyncSelectionToInspector();
                RefreshCanvas();
            }
        };
        KeyDown += (_, e) =>
        {
            if (e.Key is Key.Delete or Key.Back)
            {
                OnDeleteSelected();
                e.Handled = true;
            }
            else if (e.Key == Key.Escape && (_wiringParentId is not null || _wiringChildId is not null))
            {
                _wiringParentId = null;
                _wiringChildId = null;
                RefreshCanvas();
                e.Handled = true;
            }
        };
        Focusable = true;
    }

    private ContextMenu BuildCanvasContextMenu()
    {
        var menu = new ContextMenu();
        foreach (var kind in Enum.GetValues<ParticleTopologyGraphNodeKind>())
        {
            var item = new MenuItem { Header = $"Add {kind}" };
            var captured = kind;
            item.Click += (_, _) => OnAddNode(captured);
            menu.Items.Add(item);
        }
        return menu;
    }

    public void Open(GraphWorkspaceViewModel document, Guid systemNodeId)
    {
        CloseWorkspace();
        _ownerGraph = document;
        _systemNodeId = systemNodeId;
        _ownerGraph.History.StateChanged += OnHistoryChanged;
        _selectedId = null;
        _selectedEdge = null;
        _wiringParentId = null;
        SyncSelectionToInspector();
        RefreshCanvas();
    }

    public void CloseWorkspace()
    {
        if (_ownerGraph is not null)
        {
            _ownerGraph.History.StateChanged -= OnHistoryChanged;
            if (_ownerGraph.Document.SelectedTopologyNode?.SystemId == _systemNodeId)
                _ownerGraph.Document.SelectedTopologyNode = null;
        }
        _ownerGraph = null;
        _systemNodeId = Guid.Empty;
        _selectedId = null;
        _selectedEdge = null;
        _wiringParentId = null;
        _canvas.Children.Clear();
        _nodePositions.Clear();
    }

    private void OnHistoryChanged(object? sender, EventArgs e) => RefreshCanvas();

    private GraphNodeViewModel? SystemNode => _ownerGraph?.Nodes.FirstOrDefault(n => n.Id == _systemNodeId);

    private void SyncSelectionToInspector()
    {
        if (_ownerGraph is null) return;
        _ownerGraph.Document.SelectedTopologyNode = _selectedId is { } tid && _systemNodeId != Guid.Empty
            ? (_systemNodeId, tid)
            : null;
    }

    private Dictionary<Guid, Point> ComputeAutoLayout(ParticleTopologyGraph graph)
    {
        var scheduled = ParticleTopologyGraph.Schedule(graph);
        var depthById = new Dictionary<Guid, int>(scheduled.Count);
        var rowNodes = new Dictionary<int, List<ParticleTopologyGraphNode>>();
        foreach (var node in scheduled)
        {
            var depth = node.ParentTopologyIds.Count == 0
                ? 0
                : node.ParentTopologyIds.Max(pid => depthById[pid]) + 1;
            depthById[node.TopologyId] = depth;
            if (!rowNodes.TryGetValue(depth, out var list))
            {
                list = [];
                rowNodes[depth] = list;
            }
            list.Add(node);
        }

        var maxCols = rowNodes.Values.Count > 0 ? rowNodes.Values.Max(list => list.Count) : 1;
        var minCenterX = 60.0 + (maxCols - 1) * ColSpacing * 0.5;
        var viewportCenterX = _canvas.Bounds.Width > NodeWidth ? (_canvas.Bounds.Width - NodeWidth) * 0.5 : 320.0;
        var centerX = Math.Max(minCenterX, viewportCenterX);

        var positions = new Dictionary<Guid, Point>(graph.Nodes.Count);
        foreach (var (depth, list) in rowNodes)
        {
            for (var col = 0; col < list.Count; col++)
            {
                var x = centerX + (col - (list.Count - 1) * 0.5) * ColSpacing;
                positions[list[col].TopologyId] = new Point(x, 44 + depth * RowSpacing);
            }
        }
        return positions;
    }

    private void RefreshCanvas()
    {
        _canvas.Children.Clear();
        _nodePositions.Clear();
        _wireVisuals.Clear();
        _pendingWire = null;
        var system = SystemNode;
        if (system is null)
        {
            _status.Text = "Target particle system is no longer in the graph.";
            return;
        }
        var graph = ParticleTopologyGraph.ReadEffective(system.Parameters);
        if (graph is null || graph.Nodes.Count == 0)
        {
            _status.Text = "Right-click or use '+ Add' to create topology nodes. Drag bottom ● to top ○ to wire parents; Alt+Click or right-click a wire to disconnect.";
            return;
        }

        var useAutoLayout = graph.Nodes.All(n => Math.Abs(n.X) < 1 && Math.Abs(n.Y) < 1);
        var positions = useAutoLayout
            ? ComputeAutoLayout(graph)
            : graph.Nodes.ToDictionary(n => n.TopologyId, n => new Point(n.X, n.Y));
        foreach (var kvp in positions) _nodePositions[kvp.Key] = kvp.Value;

        // Draw parent -> child wires (top-to-bottom Houdini SOP style)
        foreach (var node in graph.Nodes)
        {
            var endPos = positions[node.TopologyId];
            var end = new Point(endPos.X + NodeWidth * 0.5, endPos.Y);
            foreach (var parentId in node.ParentTopologyIds)
            {
                if (!positions.TryGetValue(parentId, out var parentPos)) continue;
                var start = new Point(parentPos.X + NodeWidth * 0.5, parentPos.Y + NodeHeight);
                var isEdgeSelected = _selectedEdge == (parentId, node.TopologyId);
                var wire = CreateBezierWire(start, end,
                    isEdgeSelected ? Color.Parse("#F5A623") : Color.Parse("#5FA8FF"),
                    isEdgeSelected ? 4.0 : 2.5);
                wire.IsHitTestVisible = false;
                _canvas.Children.Add(wire);

                var hitWire = new Avalonia.Controls.Shapes.Path
                {
                    Stroke = Brushes.Transparent,
                    StrokeThickness = 16,
                    Data = wire.Data,
                    Cursor = new Cursor(StandardCursorType.Hand)
                };
                var disconnectItem = new MenuItem { Header = "Disconnect" };
                disconnectItem.Click += (_, _) =>
                {
                    if (_selectedEdge == (parentId, node.TopologyId)) _selectedEdge = null;
                    TryAction(() => _ownerGraph!.DisconnectTopologyGraphNodes(system, parentId, node.TopologyId));
                };
                hitWire.ContextMenu = new ContextMenu { Items = { disconnectItem } };
                hitWire.PointerPressed += (_, e) =>
                {
                    Focus();
                    if (e.KeyModifiers.HasFlag(KeyModifiers.Alt))
                    {
                        _selectedEdge = null;
                        TryAction(() => _ownerGraph!.DisconnectTopologyGraphNodes(system, parentId, node.TopologyId));
                        e.Handled = true;
                        return;
                    }
                    _selectedEdge = (parentId, node.TopologyId);
                    _selectedId = null;
                    SyncSelectionToInspector();
                    RefreshCanvas();
                    e.Handled = true;
                };
                _canvas.Children.Add(hitWire);
                _wireVisuals.Add((parentId, node.TopologyId, wire, hitWire));
            }
        }

        // Draw auto-laid-out node cards with top input pin and bottom output pin
        foreach (var node in graph.Nodes)
        {
            var pos = positions[node.TopologyId];
            var isSelected = _selectedId == node.TopologyId;
            var card = new Border
            {
                Width = NodeWidth,
                Height = NodeHeight,
                CornerRadius = new CornerRadius(6),
                BorderThickness = new Thickness(isSelected ? 2 : 1),
                BorderBrush = isSelected
                    ? new SolidColorBrush(Color.Parse("#5FA8FF"))
                    : new SolidColorBrush(Color.Parse("#3A414D")),
                Background = new SolidColorBrush(Color.Parse("#1F242D")),
                Padding = new Thickness(12, 10),
                Child = new StackPanel
                {
                    Spacing = 2,
                    Children =
                    {
                        new TextBlock
                        {
                            Text = string.IsNullOrWhiteSpace(node.Name) ? node.Kind.ToString() : node.Name,
                            FontWeight = FontWeight.SemiBold,
                            Foreground = Brushes.White
                        },
                        new TextBlock
                        {
                            Text = $"{node.Kind}  •  parents: {node.ParentTopologyIds.Count}",
                            FontSize = 11,
                            Foreground = new SolidColorBrush(Color.Parse("#9AA5B4"))
                        },
                        new TextBlock
                        {
                            Text = node.TopologyId.ToString("D")[..8],
                            FontSize = 10,
                            Foreground = new SolidColorBrush(Color.Parse("#6F7A88"))
                        }
                    }
                }
            };

            var deleteItem = new MenuItem { Header = "Delete Node" };
            deleteItem.Click += (_, _) =>
            {
                if (_selectedId == node.TopologyId) _selectedId = null;
                SyncSelectionToInspector();
                TryAction(() => _ownerGraph!.RemoveTopologyGraphNode(system, node.TopologyId));
            };
            card.ContextMenu = new ContextMenu { Items = { deleteItem } };

            Canvas.SetLeft(card, pos.X);
            Canvas.SetTop(card, pos.Y);
            card.PointerPressed += (_, e) =>
            {
                Focus();
                _selectedId = node.TopologyId;
                _selectedEdge = null;
                SyncSelectionToInspector();
                if (e.GetCurrentPoint(_canvas).Properties.IsLeftButtonPressed)
                {
                    _draggingNodeId = node.TopologyId;
                    _draggingCard = card;
                    _dragPointerStart = e.GetPosition(_canvas);
                    _dragNodeStart = pos;
                    _dragCurrentPos = pos;
                    e.Pointer.Capture(_canvas);
                }
                else
                {
                    RefreshCanvas();
                }
                e.Handled = true;
            };
            _canvas.Children.Add(card);

            if (CanAcceptParent(node.Kind))
            {
                var inPin = new Ellipse
                {
                    Width = 14,
                    Height = 14,
                    Fill = new SolidColorBrush(Color.Parse("#2B3340")),
                    Stroke = new SolidColorBrush(Color.Parse("#7CB7FF")),
                    StrokeThickness = 2,
                    Cursor = new Cursor(StandardCursorType.Hand)
                };
                Canvas.SetLeft(inPin, pos.X + NodeWidth * 0.5 - 7);
                Canvas.SetTop(inPin, pos.Y - 7);
                inPin.PointerPressed += (_, e) =>
                {
                    Focus();
                    _wiringChildId = node.TopologyId;
                    _wiringParentId = null;
                    var end = new Point(pos.X + NodeWidth * 0.5, pos.Y);
                    _pendingWire = CreateBezierWire(e.GetPosition(_canvas), end, Color.Parse("#F5A623"), 2.5);
                    _pendingWire.IsHitTestVisible = false;
                    _canvas.Children.Add(_pendingWire);
                    e.Pointer.Capture(_canvas);
                    e.Handled = true;
                };
                _canvas.Children.Add(inPin);
            }

            var outPin = new Ellipse
            {
                Width = 14,
                Height = 14,
                Fill = new SolidColorBrush(Color.Parse("#5FA8FF")),
                Stroke = Brushes.White,
                StrokeThickness = 1.5,
                Cursor = new Cursor(StandardCursorType.Hand)
            };
            Canvas.SetLeft(outPin, pos.X + NodeWidth * 0.5 - 7);
            Canvas.SetTop(outPin, pos.Y + NodeHeight - 7);
            outPin.PointerPressed += (_, e) =>
            {
                _wiringParentId = node.TopologyId;
                var start = new Point(pos.X + NodeWidth * 0.5, pos.Y + NodeHeight);
                _pendingWire = CreateBezierWire(start, e.GetPosition(_canvas), Color.Parse("#F5A623"), 2.5);
                _pendingWire.IsHitTestVisible = false;
                _canvas.Children.Add(_pendingWire);
                e.Pointer.Capture(_canvas);
                e.Handled = true;
            };
            _canvas.Children.Add(outPin);
        }

        _disconnectButton.IsEnabled = _selectedEdge is not null;
        _autoLayoutButton.IsEnabled = graph.Nodes.Count > 0;
        _status.Text = _selectedEdge is { } edge
            ? $"Wire {edge.ParentId.ToString("D")[..8]} -> {edge.ChildId.ToString("D")[..8]} selected (Delete / Disconnect / Alt+Click / Right-Click)."
            : $"Topology DAG ({graph.Nodes.Count} nodes) • Drag pins (● ↔ ○) to add parents • Click wire to select/disconnect • Drag cards or click Auto Layout.";
    }

    private void OnCanvasPointerMoved(object? sender, PointerEventArgs e)
    {
        if (_draggingNodeId is { } dragId)
        {
            var delta = e.GetPosition(_canvas) - _dragPointerStart;
            _dragCurrentPos = new Point(
                Math.Max(16, _dragNodeStart.X + delta.X),
                Math.Max(16, _dragNodeStart.Y + delta.Y));
            _nodePositions[dragId] = _dragCurrentPos;
            if (_draggingCard is not null)
            {
                Canvas.SetLeft(_draggingCard, _dragCurrentPos.X);
                Canvas.SetTop(_draggingCard, _dragCurrentPos.Y);
            }
            foreach (var (pId, cId, wire, hitWire) in _wireVisuals)
            {
                if ((pId == dragId || cId == dragId) &&
                    _nodePositions.TryGetValue(pId, out var pPos) &&
                    _nodePositions.TryGetValue(cId, out var cPos))
                {
                    var s = new Point(pPos.X + NodeWidth * 0.5, pPos.Y + NodeHeight);
                    var t = new Point(cPos.X + NodeWidth * 0.5, cPos.Y);
                    UpdateBezierWire(wire, s, t);
                    hitWire.Data = wire.Data;
                }
            }
            return;
        }
        if (_wiringParentId is { } parentId && _pendingWire is not null &&
            _nodePositions.TryGetValue(parentId, out var pos))
        {
            var start = new Point(pos.X + NodeWidth * 0.5, pos.Y + NodeHeight);
            UpdateBezierWire(_pendingWire, start, e.GetPosition(_canvas));
        }
        else if (_wiringChildId is { } childId && _pendingWire is not null &&
            _nodePositions.TryGetValue(childId, out var childPos))
        {
            var end = new Point(childPos.X + NodeWidth * 0.5, childPos.Y);
            UpdateBezierWire(_pendingWire, e.GetPosition(_canvas), end);
        }
    }

    private void OnCanvasPointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (_draggingNodeId is { } dragId)
        {
            _draggingNodeId = null;
            _draggingCard = null;
            e.Pointer.Capture(null);
            if ((Math.Abs(_dragCurrentPos.X - _dragNodeStart.X) > 2 || Math.Abs(_dragCurrentPos.Y - _dragNodeStart.Y) > 2) &&
                SystemNode is { } dragSystem && _ownerGraph is not null)
            {
                TryAction(() => _ownerGraph.MoveTopologyGraphNode(dragSystem, dragId, _dragCurrentPos.X, _dragCurrentPos.Y));
            }
            else
            {
                RefreshCanvas();
            }
            return;
        }
        if (_wiringParentId is { } parentId)
        {
            _wiringParentId = null;
            e.Pointer.Capture(null);
            var pos = e.GetPosition(_canvas);
            var targetId = FindTargetNodeAt(pos, parentId);
            if (targetId != Guid.Empty && SystemNode is { } system && _ownerGraph is not null)
                TryAction(() => _ownerGraph.ConnectTopologyGraphNodes(system, parentId, targetId));
            else
                RefreshCanvas();
            return;
        }
        if (_wiringChildId is { } childId)
        {
            _wiringChildId = null;
            e.Pointer.Capture(null);
            var pos = e.GetPosition(_canvas);
            var sourceParentId = FindTargetNodeAt(pos, childId);
            if (sourceParentId != Guid.Empty && SystemNode is { } system && _ownerGraph is not null)
                TryAction(() => _ownerGraph.ConnectTopologyGraphNodes(system, sourceParentId, childId));
            else
                RefreshCanvas();
        }
    }

    private Guid FindTargetNodeAt(Point pos, Guid excludeId) => _nodePositions
        .FirstOrDefault(kvp => kvp.Key != excludeId &&
            pos.X >= kvp.Value.X - 14 && pos.X <= kvp.Value.X + NodeWidth + 14 &&
            pos.Y >= kvp.Value.Y - 16 && pos.Y <= kvp.Value.Y + NodeHeight + 16)
        .Key;

    private void OnAutoLayout()
    {
        if (_ownerGraph is null || SystemNode is not { } system) return;
        var graph = ParticleTopologyGraph.ReadEffective(system.Parameters);
        if (graph is null || graph.Nodes.Count == 0) return;
        var layout = ComputeAutoLayout(graph).ToDictionary(kvp => kvp.Key, kvp => (kvp.Value.X, kvp.Value.Y));
        TryAction(() => _ownerGraph.LayoutTopologyGraphNodes(system, layout));
    }

    private static bool CanAcceptParent(ParticleTopologyGraphNodeKind kind) => true;

    private static Avalonia.Controls.Shapes.Path CreateBezierWire(Point start, Point end, Color color, double thickness)
    {
        var wire = new Avalonia.Controls.Shapes.Path
        {
            Stroke = new SolidColorBrush(color),
            StrokeThickness = thickness
        };
        UpdateBezierWire(wire, start, end);
        return wire;
    }

    private static void UpdateBezierWire(Avalonia.Controls.Shapes.Path wire, Point start, Point end)
    {
        var dy = Math.Max(40, Math.Abs(end.Y - start.Y) * 0.5);
        var geom = new PathGeometry();
        var fig = new PathFigure { StartPoint = start, IsClosed = false };
        fig.Segments!.Add(new BezierSegment
        {
            Point1 = new Point(start.X, start.Y + dy),
            Point2 = new Point(end.X, end.Y - dy),
            Point3 = end
        });
        geom.Figures!.Add(fig);
        wire.Data = geom;
    }

    private void OnAddNode(ParticleTopologyGraphNodeKind kind)
    {
        if (_ownerGraph is null || SystemNode is not { } system) return;
        IReadOnlyList<Guid>? parents = null;
        if (CanAcceptParent(kind) && _selectedId is { } selId)
            parents = [selId];
        TryAction(() =>
        {
            var created = _ownerGraph.AddTopologyGraphNode(system, kind, parentTopologyIds: parents);
            _selectedId = created.TopologyId;
            _selectedEdge = null;
            SyncSelectionToInspector();
        });
    }

    private void OnDeleteSelected()
    {
        if (_ownerGraph is null || SystemNode is not { } system) return;
        if (_selectedEdge is { } edge)
        {
            _selectedEdge = null;
            TryAction(() => _ownerGraph.DisconnectTopologyGraphNodes(system, edge.ParentId, edge.ChildId));
            return;
        }
        if (_selectedId is not { } sel) return;
        _selectedId = null;
        SyncSelectionToInspector();
        TryAction(() => _ownerGraph.RemoveTopologyGraphNode(system, sel));
    }

    private void TryAction(Action action)
    {
        try
        {
            action();
            RefreshCanvas();
        }
        catch (Exception ex)
        {
            _status.Text = ex.Message;
        }
    }
}
