using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

public sealed class TopologyDagEditorWindow : Window
{
    private readonly GraphWorkspaceViewModel _ownerGraph;
    private readonly Guid _systemNodeId;
    private readonly Canvas _canvas = new() { Width = 1400, Height = 900, Background = new SolidColorBrush(Color.Parse("#14171C")) };
    private readonly TextBlock _status = new() { TextWrapping = TextWrapping.Wrap, Foreground = Brushes.LightGray };
    private readonly ComboBox _addKindCombo = new() { Width = 170 };
    private readonly TextBox _renameBox = new() { Width = 160, PlaceholderText = "Node name" };
    private readonly Button _connectButton = new() { Content = "Connect Parent -> Child" };
    private readonly Button _disconnectButton = new() { Content = "Disconnect" };
    private readonly Button _deleteButton = new() { Content = "Delete Node" };

    private Guid? _selectedId;
    private Guid? _pendingParentId;
    private Guid? _draggingId;
    private Point _dragStartPointer;
    private Point _dragStartNode;

    public TopologyDagEditorWindow(GraphWorkspaceViewModel ownerGraph, Guid systemNodeId)
    {
        _ownerGraph = ownerGraph;
        _systemNodeId = systemNodeId;
        Title = "Topology DAG Editor (SOP)";
        Width = 960;
        Height = 640;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;

        foreach (var kind in Enum.GetValues<ParticleTopologyGraphNodeKind>())
            _addKindCombo.Items.Add(kind);
        _addKindCombo.SelectedIndex = 0;

        var addButton = new Button { Content = "+ Add Node" };
        addButton.Click += (_, _) => OnAddNode();
        _connectButton.Click += (_, _) => OnConnectClick();
        _disconnectButton.Click += (_, _) => OnDisconnectClick();
        _deleteButton.Click += (_, _) => OnDeleteClick();

        var renameButton = new Button { Content = "Rename" };
        renameButton.Click += (_, _) => OnRenameClick();

        var toolbar = new WrapPanel
        {
            Orientation = Orientation.Horizontal,
            Margin = new Thickness(10, 8),
        };
        foreach (Control item in new Control[]
                 {
                     _addKindCombo, addButton,
                     new Border { Width = 12 },
                     _connectButton, _disconnectButton,
                     new Border { Width = 12 },
                     _renameBox, renameButton, _deleteButton
                 })
        {
            item.Margin = new Thickness(0, 0, 8, 4);
            toolbar.Children.Add(item);
        }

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

        _ownerGraph.History.StateChanged += OnHistoryChanged;
        Closed += (_, _) => _ownerGraph.History.StateChanged -= OnHistoryChanged;
        RefreshCanvas();
    }

    private void OnHistoryChanged(object? sender, EventArgs e) => RefreshCanvas();

    private GraphNodeViewModel? SystemNode => _ownerGraph.Nodes.FirstOrDefault(n => n.Id == _systemNodeId);

    private void RefreshCanvas()
    {
        _canvas.Children.Clear();
        var system = SystemNode;
        if (system is null)
        {
            _status.Text = "Target particle system is no longer in the graph.";
            return;
        }
        var graph = ParticleTopologyGraph.ReadEffective(system.Parameters);
        if (graph is null || graph.Nodes.Count == 0)
        {
            _status.Text = "No topology nodes yet. Add a root node (Chain / Trail / Spatial) to begin.";
            UpdateActionButtons(null);
            return;
        }

        var byId = graph.Nodes.ToDictionary(n => n.TopologyId);
        // Draw parent -> child wires
        foreach (var node in graph.Nodes)
        {
            foreach (var parentId in node.ParentTopologyIds)
            {
                if (!byId.TryGetValue(parentId, out var parent)) continue;
                var start = new Point(parent.X + 180, parent.Y + 38);
                var end = new Point(node.X, node.Y + 38);
                var dx = Math.Max(40, Math.Abs(end.X - start.X) * 0.5);
                var geom = new PathGeometry();
                var fig = new PathFigure { StartPoint = start, IsClosed = false };
                fig.Segments!.Add(new BezierSegment
                {
                    Point1 = new Point(start.X + dx, start.Y),
                    Point2 = new Point(end.X - dx, end.Y),
                    Point3 = end
                });
                geom.Figures!.Add(fig);
                var wire = new Avalonia.Controls.Shapes.Path
                {
                    Data = geom,
                    Stroke = new SolidColorBrush(Color.Parse("#5FA8FF")),
                    StrokeThickness = 2
                };
                _canvas.Children.Add(wire);
            }
        }

        // Draw node cards
        foreach (var node in graph.Nodes)
        {
            var isSelected = _selectedId == node.TopologyId;
            var isPendingParent = _pendingParentId == node.TopologyId;
            var borderBrush = isPendingParent
                ? new SolidColorBrush(Color.Parse("#F5A623"))
                : isSelected
                    ? new SolidColorBrush(Color.Parse("#5FA8FF"))
                    : new SolidColorBrush(Color.Parse("#3A414D"));

            var card = new Border
            {
                Width = 180,
                MinHeight = 76,
                CornerRadius = new CornerRadius(6),
                BorderThickness = new Thickness(isSelected || isPendingParent ? 2 : 1),
                BorderBrush = borderBrush,
                Background = new SolidColorBrush(Color.Parse("#1F242D")),
                Padding = new Thickness(10, 8),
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

            Canvas.SetLeft(card, node.X);
            Canvas.SetTop(card, node.Y);

            card.PointerPressed += (_, e) =>
            {
                if (_pendingParentId is { } parentId && parentId != node.TopologyId)
                {
                    _pendingParentId = null;
                    TryAction(() => _ownerGraph.ConnectTopologyGraphNodes(system, parentId, node.TopologyId));
                    e.Handled = true;
                    return;
                }
                _selectedId = node.TopologyId;
                _draggingId = node.TopologyId;
                _dragStartPointer = e.GetPosition(_canvas);
                _dragStartNode = new Point(node.X, node.Y);
                _renameBox.Text = node.Name ?? node.Kind.ToString();
                RefreshCanvas();
                e.Handled = true;
            };
            card.PointerMoved += (_, e) =>
            {
                if (_draggingId != node.TopologyId) return;
                var delta = e.GetPosition(_canvas) - _dragStartPointer;
                Canvas.SetLeft(card, Math.Max(0, _dragStartNode.X + delta.X));
                Canvas.SetTop(card, Math.Max(0, _dragStartNode.Y + delta.Y));
            };
            card.PointerReleased += (_, e) =>
            {
                if (_draggingId != node.TopologyId) return;
                _draggingId = null;
                var delta = e.GetPosition(_canvas) - _dragStartPointer;
                if (Math.Abs(delta.X) > 2 || Math.Abs(delta.Y) > 2)
                {
                    var nx = Math.Max(0, _dragStartNode.X + delta.X);
                    var ny = Math.Max(0, _dragStartNode.Y + delta.Y);
                    var updated = graph.Nodes.Select(n => n.TopologyId == node.TopologyId
                        ? n with { X = nx, Y = ny } : n).ToArray();
                    TryAction(() => _ownerGraph.SetParticleTopologyGraph(system, graph with { Nodes = updated }));
                }
            };
            _canvas.Children.Add(card);
        }

        var selected = _selectedId is { } sid && byId.TryGetValue(sid, out var sel) ? sel : null;
        UpdateActionButtons(selected);
        _status.Text = _pendingParentId is { } pid
            ? $"Select target child node to connect from '{(byId.TryGetValue(pid, out var p) ? p.Name ?? p.Kind.ToString() : pid.ToString())}'."
            : $"Nodes: {graph.Nodes.Count} (DAG valid)";
    }

    private void UpdateActionButtons(ParticleTopologyGraphNode? selected)
    {
        _connectButton.IsEnabled = selected is not null;
        _disconnectButton.IsEnabled = selected is { ParentTopologyIds.Count: > 0 };
        _deleteButton.IsEnabled = selected is not null;
    }

    private void OnAddNode()
    {
        if (SystemNode is not { } system || _addKindCombo.SelectedItem is not ParticleTopologyGraphNodeKind kind) return;
        IReadOnlyList<Guid>? parents = null;
        if (kind is ParticleTopologyGraphNodeKind.Filter or ParticleTopologyGraphNodeKind.Merge or
            ParticleTopologyGraphNodeKind.ShortestPath or ParticleTopologyGraphNodeKind.NeighborPropagation &&
            _selectedId is { } selId)
        {
            parents = [selId];
        }
        TryAction(() =>
        {
            var created = _ownerGraph.AddTopologyGraphNode(system, kind, parentTopologyIds: parents);
            _selectedId = created.TopologyId;
        });
    }

    private void OnConnectClick()
    {
        if (_selectedId is not { } sel) return;
        _pendingParentId = sel;
        RefreshCanvas();
    }

    private void OnDisconnectClick()
    {
        if (SystemNode is not { } system || _selectedId is not { } sel) return;
        var graph = ParticleTopologyGraph.ReadEffective(system.Parameters);
        var node = graph?.Nodes.FirstOrDefault(n => n.TopologyId == sel);
        if (node is null || node.ParentTopologyIds.Count == 0) return;
        var lastParent = node.ParentTopologyIds[^1];
        TryAction(() => _ownerGraph.DisconnectTopologyGraphNodes(system, lastParent, sel));
    }

    private void OnRenameClick()
    {
        if (SystemNode is not { } system || _selectedId is not { } sel) return;
        TryAction(() => _ownerGraph.RenameTopologyGraphNode(system, sel, _renameBox.Text));
    }

    private void OnDeleteClick()
    {
        if (SystemNode is not { } system || _selectedId is not { } sel) return;
        _selectedId = null;
        _pendingParentId = null;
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
