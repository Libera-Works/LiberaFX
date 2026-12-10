using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// The Draw Stack (docs/design/sort-order.md §1, #130): one list for the document. Each scope (the effect root, each
// Spawnable Group) has its Framebuffer section, split into Sort Groups (name and Global Order editable), and one plain
// section per Render Texture slot. Entries are renderer cards; dragging one changes its order (and its Sort Group under
// the Framebuffer) inside its scope and Target. Clicking one opens its node.
public sealed class DrawStackView : UserControl
{
    private const double DragThreshold = 4;
    private readonly StackPanel _list = new() { Spacing = 6, Margin = new Thickness(16, 0, 16, 24), MaxWidth = 760, HorizontalAlignment = HorizontalAlignment.Left };
    private readonly TextBlock _title = new() { FontSize = 18, FontWeight = FontWeight.SemiBold, Margin = new Thickness(16, 10, 16, 4) };
    private readonly TextBlock _hint = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(16, 0, 16, 8) };
    private readonly Border _indicator = new() { Height = 2, Margin = new Thickness(0, -1), IsHitTestVisible = false };
    private readonly List<Section> _sections = [];
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;
    private bool _refreshQueued;
    private Drag? _drag;

    private sealed record Section(Guid? Scope, string? Slot, int? Group, StackPanel Panel);
    private sealed class Drag(DrawOrderEntry entry, Guid? scope, Border card, Point start)
    {
        public DrawOrderEntry Entry { get; } = entry;
        public Guid? Scope { get; } = scope;
        public Border Card { get; } = card;
        public Point Start { get; } = start;
        public bool Moving { get; set; }
        public (Section Section, int Index)? Target { get; set; }
    }

    public DrawStackView()
    {
        _hint.Foreground = ThemeBrush("EffectMutedForegroundBrush");
        _indicator.Background = ThemeBrush("EffectForegroundBrush");
        var root = new DockPanel();
        DockPanel.SetDock(_title, Avalonia.Controls.Dock.Top);
        DockPanel.SetDock(_hint, Avalonia.Controls.Dock.Top);
        root.Children.Add(_title);
        root.Children.Add(_hint);
        root.Children.Add(new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = _list
        });
        Content = root;
        Background = ThemeBrush("EffectWindowBackgroundBrush");
        AttachedToVisualTree += (_, _) => { _attached = true; Observe(); Refresh(); };
        DetachedFromVisualTree += (_, _) => { _attached = false; Observe(); };
    }

    private static IBrush ThemeBrush(string key) =>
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
            _graph.PropertyChanged -= OnGraphChanged;
            _graph.History.StateChanged -= OnHistoryChanged;
            LocalizationService.Shared.LanguageChanged -= OnHistoryChanged;
        }
        _graph = _attached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is null) return;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.History.StateChanged += OnHistoryChanged;
        LocalizationService.Shared.LanguageChanged += OnHistoryChanged;
    }

    private void OnHistoryChanged(object? sender, EventArgs e) => QueueRefresh();

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsDrawOrderOverview) or nameof(GraphWorkspaceViewModel.IsReadOnly))
            QueueRefresh();
    }

    private void QueueRefresh()
    {
        if (_refreshQueued) return;
        _refreshQueued = true;
        Avalonia.Threading.Dispatcher.UIThread.Post(() => { _refreshQueued = false; Refresh(); }, Avalonia.Threading.DispatcherPriority.Background);
    }

    internal void Refresh()
    {
        _list.Children.Clear();
        _sections.Clear();
        _drag = null;
        if (_graph is not { IsDrawOrderOverview: true } graph) return;
        var text = LocalizationService.Shared;
        _title.Text = text.Get("DrawOrder.Title");
        _hint.Text = text.Get("DrawOrder.Hint");
        foreach (var scope in graph.DrawOrderScopes()) AddScope(graph, scope);
    }

    private void AddScope(GraphWorkspaceViewModel graph, DrawOrderScope scope)
    {
        var text = LocalizationService.Shared;
        var editable = !graph.IsReadOnly;
        var header = new StackPanel { Spacing = 2, Margin = new Thickness(0, _list.Children.Count == 0 ? 4 : 18, 0, 2) };
        header.Children.Add(new TextBlock { Text = scope.Name, FontSize = 16, FontWeight = FontWeight.SemiBold });
        header.Children.Add(Muted(text.Get(scope.GroupId is null ? "DrawOrder.RootScope" : "DrawOrder.SpawnableScope")));
        _list.Children.Add(header);
        if (scope.Entries.Count == 0 && scope.GroupId is not null)
        {
            _list.Children.Add(Muted(text.Get("DrawOrder.NoRenderers")));
            return;
        }
        _list.Children.Add(Heading(text.Get("DrawOrder.Framebuffer")));
        for (var index = 0; index < scope.Groups.Count; index++)
        {
            _list.Children.Add(GroupHeader(graph, scope, index, editable));
            AddSection(graph, scope, null, index, scope.Section(null, index));
        }
        var add = new Button
        {
            Name = "AddSortGroup_" + (scope.GroupId ?? Guid.Empty).ToString("N"), Content = text.Get("DrawOrder.AddGroup"),
            IsEnabled = editable && scope.Groups.Count < DrawOrder.MaximumGroups, Margin = new Thickness(16, 2, 0, 4)
        };
        add.Click += (_, _) => graph.AddSortGroup(scope.GroupId);
        _list.Children.Add(add);
        foreach (var section in scope.Sections().Where(section => section.Slot is not null))
        {
            _list.Children.Add(Heading(text.Get("DrawOrder.Slot", section.Slot!)));
            AddSection(graph, scope, section.Slot, null, section.Entries);
        }
    }

    private Control GroupHeader(GraphWorkspaceViewModel graph, DrawOrderScope scope, int index, bool editable)
    {
        var text = LocalizationService.Shared;
        var group = scope.Groups[index];
        var key = (scope.GroupId ?? Guid.Empty).ToString("N") + "_" + index;
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Margin = new Thickness(16, 4, 0, 0) };
        row.Children.Add(new TextBlock { Text = text.Get("DrawOrder.SortGroup"), VerticalAlignment = VerticalAlignment.Center });
        var name = new TextBox { Name = "SortGroupName_" + key, Text = group.Name, Width = 160, IsEnabled = editable };
        void Commit()
        {
            if (name.Text?.Trim() is { } value && value != group.Name && !graph.RenameSortGroup(scope.GroupId, index, value))
                name.Text = group.Name;
        }
        name.LostFocus += (_, _) => Commit();
        name.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Commit(); e.Handled = true; } };
        row.Children.Add(name);
        row.Children.Add(new TextBlock { Text = text.Get("DrawOrder.GlobalOrder"), VerticalAlignment = VerticalAlignment.Center });
        var order = new NumericUpDown
        {
            Name = "SortGroupOrder_" + key, Value = group.GlobalOrder, Minimum = DrawOrder.MinimumGlobalOrder,
            Maximum = DrawOrder.MaximumGlobalOrder, Increment = 1, FormatString = "0", Width = 120, IsEnabled = editable
        };
        ToolTip.SetTip(order, text.Get("DrawOrder.GlobalOrderTip"));
        order.ValueChanged += (_, e) =>
        {
            if (e.NewValue is { } value && (int)value != group.GlobalOrder) graph.SetSortGroupGlobalOrder(scope.GroupId, index, (int)value);
        };
        row.Children.Add(order);
        var remove = new Button { Name = "RemoveSortGroup_" + key, Content = "✕", IsEnabled = editable && scope.Groups.Count > 1 };
        ToolTip.SetTip(remove, text.Get("DrawOrder.RemoveGroup"));
        remove.Click += (_, _) => graph.RemoveSortGroup(scope.GroupId, index);
        row.Children.Add(remove);
        return row;
    }

    private void AddSection(GraphWorkspaceViewModel graph, DrawOrderScope scope, string? slot, int? group, IReadOnlyList<DrawOrderEntry> entries)
    {
        var panel = new StackPanel { Spacing = 4, Margin = new Thickness(16, 2, 0, 2), MinHeight = 28, Background = Brushes.Transparent };
        var section = new Section(scope.GroupId, slot, group, panel);
        _sections.Add(section);
        if (entries.Count == 0) panel.Children.Add(Muted(LocalizationService.Shared.Get("DrawOrder.EmptySection")));
        foreach (var entry in entries) panel.Children.Add(EntryCard(graph, scope, entry));
        _list.Children.Add(panel);
    }

    private Border EntryCard(GraphWorkspaceViewModel graph, DrawOrderScope scope, DrawOrderEntry entry)
    {
        var body = new DockPanel();
        var handle = new TextBlock { Text = "≡", Margin = new Thickness(0, 0, 10, 0), VerticalAlignment = VerticalAlignment.Center,
            Foreground = ThemeBrush("EffectMutedForegroundBrush") };
        DockPanel.SetDock(handle, Avalonia.Controls.Dock.Left);
        body.Children.Add(handle);
        var owner = new TextBlock { Text = (entry.Owner ?? entry.Renderer).Name, FontWeight = FontWeight.SemiBold, MinWidth = 180,
            TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center };
        DockPanel.SetDock(owner, Avalonia.Controls.Dock.Left);
        body.Children.Add(owner);
        body.Children.Add(new TextBlock { Text = CardLabel(entry), Foreground = ThemeBrush("EffectMutedForegroundBrush"),
            TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center });
        var card = new Border
        {
            Name = "DrawOrder_" + entry.Renderer.Id.ToString("N"),
            Child = body,
            Tag = entry,
            Padding = new Thickness(10, 6),
            CornerRadius = new CornerRadius(6),
            BorderThickness = new Thickness(1),
            Background = ThemeBrush("EffectSurfaceBrush"),
            BorderBrush = ThemeBrush("EffectBorderBrush"),
            Cursor = new Cursor(graph.IsReadOnly ? StandardCursorType.Hand : StandardCursorType.SizeNorthSouth)
        };
        ToolTip.SetTip(card, LocalizationService.Shared.Get("DrawOrder.EntryTip"));
        card.PointerPressed += (_, e) =>
        {
            if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
            _drag = new Drag(entry, scope.GroupId, card, e.GetPosition(this));
            e.Pointer.Capture(card);
            e.Handled = true;
        };
        card.PointerMoved += (_, e) => DragMoved(graph, e.GetPosition(this));
        card.PointerReleased += (_, e) =>
        {
            e.Pointer.Capture(null);
            e.Handled = true;
            DragReleased(graph, e.GetPosition(this));
        };
        card.PointerCaptureLost += (_, _) => { if (_drag?.Card == card) CancelDrag(); };
        return card;
    }

    /// <summary>The renderer card's label in its place, e.g. "GPU Sprite Renderer"; a standalone node shows its node name.</summary>
    internal static string CardLabel(DrawOrderEntry entry)
    {
        var definition = GraphNodeDefinition.Find(entry.Renderer.Kind);
        if (entry.Owner is null && definition is not null)
            return string.IsNullOrEmpty(definition.DisplayNameKey) ? definition.Name : LocalizationService.Shared.Get(definition.DisplayNameKey);
        var card = definition?.Card(entry.Context) ?? definition?.RendererCards.Values.FirstOrDefault();
        return card is null ? definition?.Name ?? entry.Renderer.Kind.Value
            : string.IsNullOrEmpty(card.DisplayNameKey) ? card.Name : LocalizationService.Shared.Get(card.DisplayNameKey);
    }

    private void DragMoved(GraphWorkspaceViewModel graph, Point position)
    {
        if (_drag is not { } drag || graph.IsReadOnly) return;
        if (!drag.Moving)
        {
            if (Math.Abs(position.Y - drag.Start.Y) < DragThreshold && Math.Abs(position.X - drag.Start.X) < DragThreshold) return;
            drag.Moving = true;
            drag.Card.Opacity = 0.5;
        }
        drag.Target = DropTarget(drag, position);
        (_indicator.Parent as Panel)?.Children.Remove(_indicator);
        if (drag.Target is { } target)
        {
            var rows = Rows(target.Section.Panel, drag.Card);
            var at = target.Index < rows.Count ? target.Section.Panel.Children.IndexOf(rows[target.Index]) : target.Section.Panel.Children.Count;
            target.Section.Panel.Children.Insert(at, _indicator);
        }
    }

    private void DragReleased(GraphWorkspaceViewModel graph, Point position)
    {
        var drag = _drag;
        CancelDrag();
        if (drag is null) return;
        if (!drag.Moving)
        {
            Open(graph, drag.Entry);
            return;
        }
        if (DropTarget(drag, position) is { } target)
            graph.MoveDrawOrderEntry(drag.Entry.Renderer.Id, target.Section.Group, target.Index);
    }

    private void CancelDrag()
    {
        (_indicator.Parent as Panel)?.Children.Remove(_indicator);
        if (_drag is { } drag) drag.Card.Opacity = 1;
        _drag = null;
    }

    // A section of the same scope and Target under the pointer, and the index among its other entries.
    private (Section Section, int Index)? DropTarget(Drag drag, Point position)
    {
        foreach (var section in _sections)
        {
            if (section.Scope != drag.Scope || section.Slot != drag.Entry.Slot) continue;
            var topLeft = section.Panel.TranslatePoint(new Point(0, 0), this);
            if (topLeft is not { } origin) continue;
            var bounds = new Rect(origin, section.Panel.Bounds.Size).Inflate(new Thickness(0, 6));
            if (!bounds.Contains(new Point(origin.X + 1, position.Y))) continue;
            var rows = Rows(section.Panel, drag.Card);
            var index = rows.Count(row => row.TranslatePoint(new Point(0, row.Bounds.Height / 2), this) is { } middle && middle.Y < position.Y);
            return (section, index);
        }
        return null;
    }

    private IReadOnlyList<Control> Rows(Panel panel, Control dragged) =>
        panel.Children.OfType<Border>().Where(child => child != _indicator && child != dragged && child.Tag is DrawOrderEntry).ToArray<Control>();

    private void Open(GraphWorkspaceViewModel graph, DrawOrderEntry entry)
    {
        if (entry.Owner is { } owner && GpuParticleEditorService.IsGpu(owner.Kind) &&
            this.FindAncestorOfType<GraphEditorView>() is { } editor)
        {
            editor.OpenGpuFlow(entry.OwnerPath, owner.Id);
            return;
        }
        graph.RunAuthoringAction(() => graph.OpenDrawOrderEntry(entry));
    }

    private static TextBlock Heading(string value) => new() { Text = value, FontWeight = FontWeight.SemiBold, Margin = new Thickness(8, 8, 0, 0) };

    private static TextBlock Muted(string value) =>
        new() { Text = value, TextWrapping = TextWrapping.Wrap, Foreground = ThemeBrush("EffectMutedForegroundBrush") };
}
