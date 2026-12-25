using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>
/// The cards of the graph that is open (#364). Taking a card out of the window and putting it in again costs nearly as much
/// as making it, so a level that one leaves is hidden, not taken apart, and coming back only shows it again. Hidden levels
/// go when the graph no longer keeps their nodes (an undo makes new ones), and the oldest go when they have too many cards.
/// In a large graph the cards in the window come first and the others one after another, while the editor stays usable: a
/// card is its outline and its name until its turn comes.
/// </summary>
public sealed class GraphCardLayer : Panel
{
    private const int LargeGraph = 40;
    /// <summary>How many cards the hidden levels of a view may have together.</summary>
    internal int MostHiddenCards { get; set; } = 1000;
    private const double AtOnce = 40, PerStep = 12; // milliseconds

    public static readonly StyledProperty<ObservableCollection<GraphNodeViewModel>?> NodesProperty =
        AvaloniaProperty.Register<GraphCardLayer, ObservableCollection<GraphNodeViewModel>?>(nameof(Nodes));

    // Each node has a place of its own from the start, and its card goes into that. A child that is added to a panel makes the
    // window go through everything in the panel again, so cards that were added one after another cost more and more.
    private sealed class Level(ObservableCollection<GraphNodeViewModel> source) : Canvas
    {
        public readonly ObservableCollection<GraphNodeViewModel> Source = source;
        public readonly Dictionary<GraphNodeViewModel, Decorator> Places = [];
        public readonly HashSet<GraphNodeViewModel> Waiting = []; // no card yet, or only its outline
        public readonly HashSet<GraphNodeViewModel> New = []; // their cards are made with the next layout
        public int Emptied; // places, when the level goes
        public GraphNodeView? Card(GraphNodeViewModel node) => Places.TryGetValue(node, out var place) ? place.Child as GraphNodeView : null;
    }

    private readonly List<Level> _hidden = []; // the one that was left last is the last
    private readonly List<Level> _leaving = [];
    private Level? _level;
    private Vector _origin;
    private bool _attached, _removing;
    private int _turn; // a job of an earlier turn does nothing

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
        }
    }

    /// <summary>The cards that this layer has made since it exists: a level that is shown again makes none.</summary>
    internal int MadeCards { get; private set; }
    internal int HiddenCards => _hidden.Sum(level => level.Places.Count);
    /// <summary>Whether every node has its whole card.</summary>
    internal bool IsComplete => _level is null || _level.Waiting.Count + _level.New.Count == 0;

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _attached = true;
        if (_level is null) return;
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
            _level.IsVisible = true;
        }
        if (before is not null)
        {
            before.IsVisible = false;
            _hidden.Add(before);
        }
        foreach (var level in _hidden.Where(level => !Keeps(level)).ToArray()) Leave(level);
        while (HiddenCards > MostHiddenCards) Leave(_hidden[0]);
        if (!_removing) RemoveSome(); // a small level is gone at once
        if (_level is not { Waiting.Count: > 0 }) TellWires(); // the level before may have been left while it was filled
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
            else if (to.Card(node) is null or { IsOutline: true }) to.Waiting.Add(node);
        }
    }

    private void Watch(Level level, bool watch)
    {
        if (watch) level.Source.CollectionChanged += OnNodesChanged;
        else level.Source.CollectionChanged -= OnNodesChanged;
        foreach (var node in level.Places.Keys) Watch(node, watch);
    }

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
        if (e.PropertyName is nameof(GraphNodeViewModel.DisplayX) or nameof(GraphNodeViewModel.DisplayY) or null or "" &&
            sender is GraphNodeViewModel node && _level?.Places.TryGetValue(node, out var place) == true) Place(node, place);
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
        foreach (var node in level.Places.Keys.Where(node => !nodes.Contains(node)).ToArray())
        {
            if (_attached) Watch(node, false);
            level.Children.Remove(level.Places[node]);
            level.Places.Remove(node);
        }
        // Only a level that opens is filled bit by bit. A node that is added to it has its card at once.
        var opens = level.Places.Count == 0 && level.Source.Count(node => !node.IsComment) >= LargeGraph;
        var added = new List<Control>();
        foreach (var node in level.Source)
        {
            if (!level.Places.TryGetValue(node, out var place))
            {
                level.Places.Add(node, place = new Decorator());
                added.Add(place);
                if (_attached) Watch(node, true);
                if (opens) level.Waiting.Add(node);
                else level.New.Add(node);
            }
            Place(node, place);
        }
        level.Children.AddRange(added);
        if (level.New.Count > 0) InvalidateMeasure();
        // Cards that overlap lie in the order of the nodes.
        for (var index = 0; index < level.Source.Count; index++)
        {
            var place = level.Places[level.Source[index]];
            if (!ReferenceEquals(level.Children[index], place)) level.Children.Move(level.Children.IndexOf(place), index);
        }
        if (level.Waiting.Count == 0) return;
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

    private GraphNodeView Make(Level level, GraphNodeViewModel node, bool outline = false)
    {
        var card = new GraphNodeView();
        MadeCards++;
        if (outline && !node.IsReroute) card.ShowOutline(node); // before it has its data, which would make its parts
        else level.Waiting.Remove(node);
        card.DataContext = node;
        level.Places[node].Child = card;
        return card;
    }

    private void TellWires() => this.FindAncestorOfType<GraphEditorView>()?.ShowFilling(_level is { Waiting.Count: > 0 });

    private bool Goes(int turn) => turn == _turn && _attached && _level is { Waiting.Count: > 0 };

    private List<GraphNodeViewModel> NearestFirst(Level level, out Rect window)
    {
        window = this.FindAncestorOfType<GraphEditorView>()?.ViewArea ?? default;
        var middle = window.Center;
        return [.. level.Waiting.OrderBy(node => Math.Pow(node.DisplayX + GraphNodeViewModel.NodeWidth / 2 - middle.X, 2) +
            Math.Pow(node.DisplayY - middle.Y, 2))];
    }

    // Before the first picture of the level: what is in the window.
    private void FillWindow(int turn)
    {
        if (!Goes(turn)) return;
        var level = _level!;
        TellWires();
        var start = Stopwatch.GetTimestamp();
        foreach (var node in NearestFirst(level, out var window))
        {
            if (window.Intersects(Area(level, node)) && level.Card(node) is null)
                Make(level, node, outline: Stopwatch.GetElapsedTime(start).TotalMilliseconds > AtOnce);
        }
        Dispatcher.UIThread.Post(() => Fill(turn), DispatcherPriority.Background);
    }

    // What is in the window first. The others get no outline before their turn: nobody sees it, and it costs a layout and a picture.
    private void Fill(int turn)
    {
        if (!Goes(turn)) return;
        var level = _level!;
        var start = Stopwatch.GetTimestamp();
        bool HasTime() => Stopwatch.GetElapsedTime(start).TotalMilliseconds < PerStep;
        var nodes = NearestFirst(level, out var window);
        var seen = nodes.Where(node => window.Intersects(Area(level, node))).ToArray();
        foreach (var node in seen) // the view was moved meanwhile
        {
            if (!HasTime()) break;
            if (level.Card(node) is null) Make(level, node, outline: true);
        }
        foreach (var node in seen.Concat(nodes.Except(seen)))
        {
            if (!HasTime()) break;
            Finish(level, node);
        }
        if (Goes(turn)) Dispatcher.UIThread.Post(() => Fill(turn), DispatcherPriority.Background);
        else Dispatcher.UIThread.Post(TellWires, DispatcherPriority.Background); // after the last pins have told their places
    }

    // Where the card is, or where it will be.
    private static Rect Area(Level level, GraphNodeViewModel node) => level.Card(node) is { Bounds: { Width: > 0, Height: > 0 } card }
        ? new(node.DisplayX, node.DisplayY, card.Width, card.Height)
        : new(node.DisplayX, node.DisplayY, GraphNodeViewModel.MaxCardWidth, Math.Max(node.RenderedHeight, 400));

    private void Finish(Level level, GraphNodeViewModel node)
    {
        var card = level.Card(node);
        if (card is null) card = Make(level, node);
        else card.ShowCard();
        level.Waiting.Remove(node);
        card.UpdateLayout();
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
