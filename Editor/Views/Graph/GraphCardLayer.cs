using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>
/// The cards of the graph that is open (#364). Taking a card out of the window and putting it in again costs nearly as much
/// as making it, so a level that one leaves is hidden, not taken apart, and coming back only shows it again. Hidden levels
/// go when the graph no longer keeps their nodes (an undo makes new ones), and the oldest go when they have too many cards.
/// A large graph has cards only where one is: those in the window and around it, one after another, while the editor stays
/// usable. The others are drawn without controls (<see cref="SmallCards"/>), and so are all of them below a zoom at which a
/// card is some 50 pixels wide.
/// </summary>
public sealed class GraphCardLayer : Panel
{
    private const int LargeGraph = 40;
    /// <summary>How many cards the hidden levels of a view may have together.</summary>
    internal int MostHiddenCards { get; set; } = 1000;
    private const double AtOnce = 40, PerStep = 8; // milliseconds
    /// <summary>Below this zoom a large graph opens with small cards. Once it is open, the zoom has to go a little over it, so that the look does not change to and fro.</summary>
    internal const double SmallBelow = .25, SmallFrom = .24, WholeFrom = .26;
    private const double Around = .25; // of the window on each side

    public static readonly StyledProperty<ObservableCollection<GraphNodeViewModel>?> NodesProperty =
        AvaloniaProperty.Register<GraphCardLayer, ObservableCollection<GraphNodeViewModel>?>(nameof(Nodes));

    // Each node has a place of its own from the start, and its card goes into that. A child that is added to a panel makes the
    // window go through everything in the panel again, so cards that were added one after another cost more and more.
    private sealed class Level(ObservableCollection<GraphNodeViewModel> source) : Canvas
    {
        public readonly ObservableCollection<GraphNodeViewModel> Source = source;
        public readonly Dictionary<GraphNodeViewModel, Decorator> Places = [];
        public readonly HashSet<GraphNodeViewModel> Waiting = []; // no card yet: it is drawn small
        public readonly HashSet<GraphNodeViewModel> New = []; // their cards are made with the next layout
        public bool IsLarge;
        public bool IsFar; // its cards are all drawn small
        public int Emptied; // places, when the level goes
        public GraphNodeView? Card(GraphNodeViewModel node) => Places.TryGetValue(node, out var place) ? place.Child as GraphNodeView : null;
    }

    private readonly List<Level> _hidden = []; // the one that was left last is the last
    private readonly List<Level> _leaving = [];
    private Level? _level;
    private Vector _origin;
    private bool _attached, _removing, _filling, _settled, _queued;
    private int _turn; // a job of an earlier turn does nothing
    private GraphEditorView? _editor;
    private IPointer? _pressed;
    private readonly SmallCards _small = new();
    private readonly HashSet<GraphNodeViewModel> _unreckoned = [];

    public GraphCardLayer()
    {
        Children.Add(_small);
        AddHandler(PointerPressedEvent, (_, e) => _pressed = e.Pointer, RoutingStrategies.Tunnel, true);
        AddHandler(PointerReleasedEvent, (_, _) => Dispatcher.UIThread.Post(Follow), RoutingStrategies.Bubble, true);
    }

    static GraphCardLayer() => NodesProperty.Changed.AddClassHandler<GraphCardLayer>((layer, _) => layer.ShowLevel());

    public ObservableCollection<GraphNodeViewModel>? Nodes { get => GetValue(NodesProperty); set => SetValue(NodesProperty, value); }

    /// <summary>Where the zero point of the graph is on the canvas.</summary>
    internal Vector Origin
    {
        get => _origin;
        set
        {
            if (_origin == value) return;
            _origin = value;
            if (_level is null) return;
            foreach (var (node, place) in _level.Places) Place(node, place);
            DrawSmall();
        }
    }

    /// <summary>The cards that this layer has made since it exists: a level that is shown again makes none.</summary>
    internal int MadeCards { get; private set; }
    internal int HiddenCards => _hidden.Sum(level => level.Places.Count - level.Waiting.Count);
    /// <summary>Whether every node that should have its whole card now has it.</summary>
    internal bool IsComplete => _level is null || _level.New.Count == 0 && (!_level.IsLarge || _settled && !_filling);
    /// <summary>The cards that are drawn without controls.</summary>
    internal SmallCards Small => _small;

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _attached = true;
        _editor = this.FindAncestorOfType<GraphEditorView>();
        if (_level is null) return;
        _settled = false;
        Watch(_level, true);
        Synchronize(_level);
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        if (_level is not null) Watch(_level, false);
        _attached = false;
        base.OnDetachedFromVisualTree(e);
    }

    private void ShowLevel()
    {
        var before = _level;
        if (before is not null && _attached) Watch(before, false);
        _level = null;
        _settled = false;
        _unreckoned.Clear();
        if (Nodes is { } nodes)
        {
            _level = _hidden.Find(level => ReferenceEquals(level.Source, nodes));
            if (_level is not null) _hidden.Remove(_level);
            else
            {
                _level = new Level(nodes);
                // The same level with its nodes in another order: the cards stay.
                if (before is not null && !Keeps(before)) Move(before, _level);
                Children.Add(_level);
            }
            if (_attached) Watch(_level, true);
            Synchronize(_level);
            _level.IsVisible = !_level.IsFar;
        }
        if (before is not null)
        {
            before.IsVisible = false;
            _hidden.Add(before);
        }
        foreach (var level in _hidden.Where(level => !Keeps(level)).ToArray()) Leave(level);
        while (HiddenCards > MostHiddenCards) Leave(_hidden[0]);
        if (!_removing) RemoveSome(); // a small level is gone at once
        DrawSmall();
        if (_level is not { Waiting.Count: > 0 }) _editor?.ShowFilling(false); // the level before may have been left while it was filled
    }

    private bool Keeps(Level level) => DataContext is GraphWorkspaceViewModel graph && graph.KeepsCards(level.Source);

    private static void Move(Level from, Level to)
    {
        foreach (var node in to.Source)
        {
            if (!from.Places.Remove(node, out var place)) continue;
            from.Children.Remove(place);
            to.Children.Add(place);
            to.Places.Add(node, place);
            if (from.New.Contains(node)) to.New.Add(node);
            else if (to.Card(node) is null) to.Waiting.Add(node);
        }
    }

    private void Watch(Level level, bool watch)
    {
        if (watch) level.Source.CollectionChanged += OnNodesChanged;
        else level.Source.CollectionChanged -= OnNodesChanged;
        foreach (var node in level.Places.Keys) Watch(node, watch);
        if (_wires is not null) _wires.CollectionChanged -= OnWiresChanged;
        _wires = watch ? (DataContext as GraphWorkspaceViewModel)?.Connections : null;
        if (_wires is not null) _wires.CollectionChanged += OnWiresChanged;
    }
    private INotifyCollectionChanged? _wires;

    private void Watch(GraphNodeViewModel node, bool watch)
    {
        if (watch) node.PropertyChanged += OnNodeChanged;
        else node.PropertyChanged -= OnNodeChanged;
    }

    private void OnNodesChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_level is not null) Synchronize(_level);
    }

    private void OnNodeChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_level is not { } level || sender is not GraphNodeViewModel node || !level.Places.TryGetValue(node, out var place)) return;
        if (e.PropertyName is nameof(GraphNodeViewModel.DisplayX) or nameof(GraphNodeViewModel.DisplayY) or null or "") Place(node, place);
        if (!level.IsFar && !level.Waiting.Contains(node)) return;
        _small.InvalidateVisual();
        if (GraphNodeViewModel.MovesPins(e.PropertyName)) ReckonSoon(node);
    }

    // A wire that comes or goes takes the field of its input away, or brings it back.
    private void OnWiresChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_level is not { IsLarge: true }) return;
        foreach (var wire in (e.OldItems ?? Array.Empty<object>()).Cast<object>().Concat((e.NewItems ?? Array.Empty<object>()).Cast<object>()).OfType<GraphConnectionViewModel>())
        {
            ReckonSoon(wire.Source);
            ReckonSoon(wire.Target);
        }
        if (e.Action == NotifyCollectionChangedAction.Reset) foreach (var node in _level.Source) ReckonSoon(node);
    }

    private void ReckonSoon(GraphNodeViewModel node)
    {
        if (_level is not { } level || !level.Places.ContainsKey(node) || !level.IsFar && !level.Waiting.Contains(node)) return;
        if (!_unreckoned.Add(node) || _queued) return;
        _queued = true;
        Dispatcher.UIThread.Post(Reckon, DispatcherPriority.Loaded); // all cards of a level say it when its connections come
    }

    private void Place(GraphNodeViewModel node, Decorator place)
    {
        Canvas.SetLeft(place, node.DisplayX + _origin.X);
        Canvas.SetTop(place, node.DisplayY + _origin.Y);
    }

    // The cards of the level as its nodes are now.
    private void Synchronize(Level level)
    {
        var nodes = level.Source.ToHashSet();
        level.Waiting.IntersectWith(nodes);
        _unreckoned.IntersectWith(nodes);
        level.IsLarge = level.Source.Count(node => !node.IsComment) >= LargeGraph;
        if (!level.IsLarge)
        {
            level.New.UnionWith(level.Waiting);
            level.Waiting.Clear();
            level.IsFar = false;
            level.IsVisible = true;
        }
        foreach (var node in level.Places.Keys.Where(node => !nodes.Contains(node)).ToArray())
        {
            if (_attached) Watch(node, false);
            level.Children.Remove(level.Places[node]);
            level.Places.Remove(node);
        }
        // Only a level that opens is filled bit by bit. A node that is added to it has its card at once.
        var opens = level.Places.Count == 0 && level.IsLarge;
        var added = new List<Control>();
        foreach (var node in level.Source)
        {
            if (!level.Places.TryGetValue(node, out var place))
            {
                level.Places.Add(node, place = new Decorator());
                added.Add(place);
                if (_attached) Watch(node, true);
                if (!opens && !level.IsFar)
                {
                    level.New.Add(node);
                    continue;
                }
                level.Waiting.Add(node);
                _unreckoned.Add(node);
            }
        }
        foreach (var node in level.Source) Place(node, level.Places[node]);
        level.Children.AddRange(added);
        if (level.New.Count > 0) InvalidateMeasure();
        // Cards that overlap lie in the order of the nodes.
        for (var index = 0; index < level.Source.Count; index++)
        {
            var place = level.Places[level.Source[index]];
            if (!ReferenceEquals(level.Children[index], place)) level.Children.Move(level.Children.IndexOf(place), index);
        }
        DrawSmall();
        if (!level.IsLarge) return;
        if (_settled)
        {
            Reckon();
            Continue();
            return;
        }
        var turn = ++_turn;
        // Twice: the view moves to its place in this level in a job of its own, which comes in between.
        Dispatcher.UIThread.Post(() => Dispatcher.UIThread.Post(() => FillWindow(turn), DispatcherPriority.Loaded), DispatcherPriority.Loaded);
    }

    // Not at once: the nodes of a level come before its connections, and a card without them shows a field for every pin.
    protected override Size MeasureOverride(Size availableSize)
    {
        if (_level is { New.Count: > 0 } level)
        {
            foreach (var node in level.Source.Where(level.New.Contains)) Make(level, node);
            level.New.Clear();
        }
        return base.MeasureOverride(availableSize);
    }

    private GraphNodeView Make(Level level, GraphNodeViewModel node)
    {
        var card = new GraphNodeView();
        MadeCards++;
        level.Waiting.Remove(node);
        _unreckoned.Remove(node);
        card.DataContext = node;
        level.Places[node].Child = card;
        return card;
    }

    private void DrawSmall() => _small.Show(_level is not { IsLarge: true } level ? [] : level.IsFar ? [.. level.Source] : [.. level.Source.Where(level.Waiting.Contains)],
        _origin, _editor?.DebugZoom ?? 1, _editor?.ViewArea ?? default);

    private void Reckon()
    {
        _queued = false;
        if (_unreckoned.Count == 0 || _editor?.DataContext is not GraphWorkspaceViewModel graph) return;
        graph.Reckon(_unreckoned);
        _unreckoned.Clear();
        _small.InvalidateVisual();
    }

    /// <summary>The view was moved or zoomed.</summary>
    internal void Follow()
    {
        if (!_settled || !_attached || _level is not { IsLarge: true } level) return;
        ChooseLook(level, opens: false);
        Continue();
    }

    private void ChooseLook(Level level, bool opens)
    {
        var zoom = _editor?.DebugZoom ?? 1;
        var far = opens ? zoom < SmallBelow : level.IsFar ? zoom < WholeFrom - 1e-6 : zoom < SmallFrom + 1e-6;
        // A card that is being moved, or a wire that is pulled out of it, holds the mouse: it goes when it is let loose.
        if (far && !level.IsFar && _pressed?.Captured is Visual held && level.IsVisualAncestorOf(held)) return;
        if (far != level.IsFar)
        {
            if (far && level.IsKeyboardFocusWithin) _editor?.Focus(); // what was typed is taken over, and the keys still reach the graph
            level.IsFar = far;
            level.IsVisible = !far;
        }
        else if (_small.Covers(_editor?.ViewArea ?? default, zoom)) return;
        DrawSmall();
    }

    // What is in the window, and then what is around it, from the middle outwards.
    private static List<GraphNodeViewModel> Wanted(Level level, Rect window)
    {
        if (level.IsFar) return [];
        var around = window.Inflate(new Thickness(window.Width * Around, window.Height * Around));
        var middle = window.Center;
        return [.. level.Waiting.Select(node => (Node: node, Area: node.CardArea)).Where(item => around.Intersects(item.Area))
            .OrderBy(item => window.Intersects(item.Area) ? 0 : 1)
            .ThenBy(item => Math.Pow(item.Area.Center.X - middle.X, 2) + Math.Pow(item.Area.Y - middle.Y, 2)).Select(item => item.Node)];
    }

    // Before the first picture of the level.
    private void FillWindow(int turn)
    {
        if (turn != _turn || !_attached || _level is not { IsLarge: true } level) return;
        _settled = true;
        Reckon();
        ChooseLook(level, opens: true);
        var window = _editor?.ViewArea ?? default;
        var start = Stopwatch.GetTimestamp();
        foreach (var node in Wanted(level, window))
        {
            if (!window.Intersects(node.CardArea) || Stopwatch.GetElapsedTime(start).TotalMilliseconds > AtOnce) break;
            Make(level, node);
        }
        DrawSmall();
        Continue();
    }

    private void Continue()
    {
        if (_filling || _level is not { IsLarge: true } level) return;
        if (Wanted(level, _editor?.ViewArea ?? default).Count == 0)
        {
            _editor?.ShowFilling(false);
            return;
        }
        _filling = true;
        _editor?.ShowFilling(true);
        Dispatcher.UIThread.Post(Fill, DispatcherPriority.Background);
    }

    private void Fill()
    {
        _filling = false;
        if (!_settled || !_attached || _level is not { IsLarge: true } level) return;
        var start = Stopwatch.GetTimestamp();
        foreach (var node in Wanted(level, _editor?.ViewArea ?? default))
        {
            if (Stopwatch.GetElapsedTime(start).TotalMilliseconds >= PerStep) break;
            Make(level, node).UpdateLayout();
        }
        DrawSmall();
        Continue();
    }

    // A large level that is not kept goes bit by bit as well.
    private void Leave(Level level)
    {
        _hidden.Remove(level);
        _leaving.Add(level);
    }

    private void RemoveSome()
    {
        var start = Stopwatch.GetTimestamp();
        while (_leaving.Count > 0 && Stopwatch.GetElapsedTime(start).TotalMilliseconds < PerStep)
        {
            var level = _leaving[0];
            if (level.Emptied < level.Children.Count) ((Decorator)level.Children[level.Emptied++]).Child = null;
            else
            {
                Children.Remove(level);
                _leaving.RemoveAt(0);
            }
        }
        _removing = _leaving.Count > 0;
        if (_removing) Dispatcher.UIThread.Post(RemoveSome, DispatcherPriority.Background);
    }
}
