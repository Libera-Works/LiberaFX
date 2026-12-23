using System.ComponentModel;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

// The Draw Stack (docs/design/sort-order.md §1, #130): one list for the document. Each scope (the effect root, each
// Spawnable Group) has its Framebuffer section, split into Sort Groups (name and Global Order editable), and one plain
// section per Render Texture slot. Entries are renderer cards; dragging one changes its order, Sort Group, or Target
// inside its scope. Single click selects; double-click or the Open button navigates to the node.
public sealed class DrawStackView : UserControl
{
    private const double DragThreshold = 4;
    private const double AutoScrollEdge = 48;
    private const double AutoScrollStep = 14;

    private readonly StackPanel _list = new() { Spacing = 6, Margin = new Thickness(16, 0, 16, 24), MaxWidth = 760, HorizontalAlignment = HorizontalAlignment.Left };
    private readonly TextBlock _title = new() { Margin = new Thickness(16, 10, 16, 4) };
    private readonly TextBlock _hint = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(16, 0, 16, 8) };
    private readonly Button _qualityLodPage = new() { Name = "QualityLodPage" };
    private readonly Border _indicator = new() { Height = 2, Margin = new Thickness(0, -1), IsHitTestVisible = false };
    private readonly ScrollViewer _scroller;
    private readonly List<Section> _sections = [];
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;
    private bool _refreshQueued;
    private bool _editingGroupHeader;
    private Guid? _selectedId;
    private Drag? _drag;
    private Border? _forbiddenSection;

    private sealed record Section(Guid? Scope, string? Slot, int? Group, StackPanel Panel, Border Container);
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
        _title.Classes.Add("flow-title");
        _hint.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        _indicator.Bind(Border.BackgroundProperty, new DynamicResourceExtension("DockApplicationAccentBrushIndicator"));
        _scroller = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = _list
        };
        var root = new DockPanel();
        // #146/#185: the screen's second page, Quality and LOD (QualityLodView).
        _qualityLodPage.Classes.Add("editor-action");
        _qualityLodPage.Click += (_, _) => _graph?.SetQualityLodPage(true);
        var titleRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12 };
        titleRow.Children.Add(_title);
        _qualityLodPage.VerticalAlignment = VerticalAlignment.Bottom;
        _qualityLodPage.Margin = new Thickness(0, 6, 0, 2);
        titleRow.Children.Add(_qualityLodPage);
        DockPanel.SetDock(titleRow, Avalonia.Controls.Dock.Top);
        DockPanel.SetDock(_hint, Avalonia.Controls.Dock.Top);
        root.Children.Add(titleRow);
        root.Children.Add(_hint);
        root.Children.Add(_scroller);
        Content = root;
        this.Bind(BackgroundProperty, new DynamicResourceExtension("EffectWindowBackgroundBrush"));
        ActualThemeVariantChanged += (_, _) => QueueRefresh();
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
        if (_graph is not null)
        {
            _graph.PropertyChanged -= OnGraphChanged;
            _graph.History.StateChanged -= OnHistoryChanged;
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        }
        _graph = _attached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is null) return;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.History.StateChanged += OnHistoryChanged;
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

    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        if (!_editingGroupHeader) QueueRefresh();
    }

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsDrawOrderOverview) or nameof(GraphWorkspaceViewModel.FadedNodes) or nameof(GraphWorkspaceViewModel.IsReadOnly))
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
        _forbiddenSection = null;
        if (_graph is not { IsDrawOrderOverview: true } graph) return;
        var text = LocalizationService.Shared;
        _title.Text = text.Get("DrawOrder.Title");
        _qualityLodPage.Content = text.Get("QualityLod.Tab") + " →";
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
            Name = "AddSortGroup_" + (scope.GroupId ?? Guid.Empty).ToString("N"),
            Content = text.Get("DrawOrder.AddGroup"),
            IsEnabled = editable && scope.Groups.Count < DrawOrder.MaximumGroups,
            Margin = new Thickness(16, 2, 0, 4)
        };
        add.Classes.Add("editor-action");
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
        void CommitName()
        {
            if (name.Text?.Trim() is { } value && value != group.Name && !graph.RenameSortGroup(scope.GroupId, index, value))
                name.Text = group.Name;
        }
        name.GotFocus += (_, _) => _editingGroupHeader = true;
        name.LostFocus += (_, _) => { _editingGroupHeader = false; CommitName(); QueueRefresh(); };
        name.KeyDown += (_, e) => { if (e.Key == Key.Enter) { _editingGroupHeader = false; CommitName(); QueueRefresh(); e.Handled = true; } };
        row.Children.Add(name);
        row.Children.Add(new TextBlock { Text = text.Get("DrawOrder.GlobalOrder"), VerticalAlignment = VerticalAlignment.Center });
        var order = new TextBox
        {
            Name = "SortGroupOrder_" + key,
            Text = group.GlobalOrder.ToString(System.Globalization.CultureInfo.InvariantCulture),
            Width = 72,
            MinHeight = 26,
            Padding = new Thickness(6, 3),
            VerticalContentAlignment = VerticalAlignment.Center,
            IsEnabled = editable
        };
        ToolTip.SetTip(order, text.Get("DrawOrder.GlobalOrderTip"));
        void CommitGlobalOrder()
        {
            if (int.TryParse(order.Text, out var parsed))
            {
                var clamped = Math.Clamp(parsed, DrawOrder.MinimumGlobalOrder, DrawOrder.MaximumGlobalOrder);
                order.Text = clamped.ToString(System.Globalization.CultureInfo.InvariantCulture);
                if (clamped != group.GlobalOrder) graph.SetSortGroupGlobalOrder(scope.GroupId, index, clamped);
            }
            else
            {
                order.Text = group.GlobalOrder.ToString(System.Globalization.CultureInfo.InvariantCulture);
            }
        }
        order.GotFocus += (_, _) => _editingGroupHeader = true;
        order.LostFocus += (_, _) => { _editingGroupHeader = false; CommitGlobalOrder(); QueueRefresh(); };
        order.KeyDown += (_, e) => { if (e.Key == Key.Enter) { _editingGroupHeader = false; CommitGlobalOrder(); QueueRefresh(); e.Handled = true; } };
        row.Children.Add(Controls.NumberDrag.Enable(order, whole: true, DrawOrder.MinimumGlobalOrder, DrawOrder.MaximumGlobalOrder));
        var remove = new IconButton
        {
            Name = "RemoveSortGroup_" + key,
            Icon = EditorIcon.Close,
            IsEnabled = editable && scope.Groups.Count > 1
        };
        remove.Classes.Add("editor-tool");
        ToolTip.SetTip(remove, text.Get("DrawOrder.RemoveGroup"));
        AutomationProperties.SetName(remove, text.Get("DrawOrder.RemoveGroup"));
        remove.Click += (_, _) => graph.RemoveSortGroup(scope.GroupId, index);
        row.Children.Add(remove);
        return row;
    }

    private void AddSection(GraphWorkspaceViewModel graph, DrawOrderScope scope, string? slot, int? group, IReadOnlyList<DrawOrderEntry> entries)
    {
        var panel = new StackPanel { Spacing = 4, MinHeight = 28, Background = Brushes.Transparent };
        var container = new Border
        {
            Margin = new Thickness(16, 2, 0, 2),
            Padding = new Thickness(4),
            CornerRadius = new CornerRadius(6),
            BorderThickness = new Thickness(1),
            BorderBrush = Brushes.Transparent,
            Child = panel
        };
        var section = new Section(scope.GroupId, slot, group, panel, container);
        _sections.Add(section);
        if (entries.Count == 0) panel.Children.Add(Muted(LocalizationService.Shared.Get("DrawOrder.EmptySection")));
        foreach (var entry in entries) panel.Children.Add(EntryCard(graph, scope, entry));
        _list.Children.Add(container);
    }

    private Border EntryCard(GraphWorkspaceViewModel graph, DrawOrderScope scope, DrawOrderEntry entry)
    {
        var body = new DockPanel();
        var handle = new TextBlock { Text = "≡", Margin = new Thickness(0, 0, 10, 0), VerticalAlignment = VerticalAlignment.Center };
        handle.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        DockPanel.SetDock(handle, Avalonia.Controls.Dock.Left);
        body.Children.Add(handle);

        var openBtn = new IconButton { Icon = EditorIcon.Open, Margin = new Thickness(6, 0, 0, 0) };
        openBtn.Classes.Add("editor-tool");
        ToolTip.SetTip(openBtn, LocalizationService.Shared.Get("DrawOrder.EntryTip"));
        AutomationProperties.SetName(openBtn, EntryDisplayName(entry));
        openBtn.Click += (_, e) => { Open(graph, entry); e.Handled = true; };
        DockPanel.SetDock(openBtn, Avalonia.Controls.Dock.Right);
        body.Children.Add(openBtn);

        var owner = new TextBlock
        {
            Text = EntryDisplayName(entry),
            FontWeight = FontWeight.SemiBold,
            MinWidth = 180,
            Margin = new Thickness(0, 0, 12, 0),
            TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center
        };
        DockPanel.SetDock(owner, Avalonia.Controls.Dock.Left);
        body.Children.Add(owner);
        var cardType = new TextBlock
        {
            Text = CardLabel(entry),
            TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center
        };
        cardType.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        body.Children.Add(cardType);

        var card = new Border
        {
            Name = "DrawOrder_" + entry.Renderer.Id.ToString("N"),
            Child = body,
            Tag = entry,
            Padding = new Thickness(10, 6),
            Cursor = new Cursor(graph.IsReadOnly ? StandardCursorType.Hand : StandardCursorType.SizeNorthSouth)
        };
        card.Classes.Add("flow-card");
        card.Classes.Add("clickable");
        Controls.NotDrawnSurface.SetIsFaded(card, graph.FadedNodes.Contains(entry.Renderer.Id));
        if (_selectedId == entry.Renderer.Id)
            card.Classes.Add("selected");
        ToolTip.SetTip(card, LocalizationService.Shared.Get("DrawOrder.EntryTip"));
        card.PointerPressed += (_, e) =>
        {
            if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
            _drag = new Drag(entry, scope.GroupId, card, e.GetPosition(this));
            if (e.ClickCount >= 2)
            {
                _drag = null;
                Open(graph, entry);
                e.Handled = true;
                return;
            }
            e.Pointer.Capture(card);
            e.Handled = true;
        };
        card.PointerMoved += (_, e) => DragMoved(graph, e.GetPosition(this));
        card.PointerReleased += (_, e) =>
        {
            e.Handled = true;
            DragReleased(graph, e.GetPosition(this));
            e.Pointer.Capture(null);
        };
        card.PointerCaptureLost += (_, _) => { if (_drag?.Card == card) CancelDrag(); };
        return card;
    }

    // #229: a renderer still named after its card ("CPU Sprite Renderer") shows only its owner, since the muted card
    // label beside it already names the card; a renamed renderer keeps "Owner · Renderer".
    internal static string EntryDisplayName(DrawOrderEntry entry) =>
        entry.Owner is null ? entry.Renderer.Name
        : string.Equals(entry.Owner.Name, entry.Renderer.Name, StringComparison.Ordinal) ||
          string.Equals(entry.Renderer.Name, CardLabel(entry), StringComparison.Ordinal) ||
          string.Equals(entry.Renderer.Name, GraphNodeDefinition.Find(entry.Renderer.Kind)?.Card(entry.Context)?.Name, StringComparison.Ordinal)
            ? entry.Owner.Name
        : $"{entry.Owner.Name} · {entry.Renderer.Name}";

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
            Controls.CardDrag.Begin(drag.Card);
        }
        AutoScroll(position);
        drag.Target = DropTarget(drag, position);
        (_indicator.Parent as Panel)?.Children.Remove(_indicator);
        if (drag.Target is { } target)
        {
            var rows = Rows(target.Section.Panel, drag.Card);
            var at = target.Index < rows.Count ? target.Section.Panel.Children.IndexOf(rows[target.Index]) : target.Section.Panel.Children.Count;
            target.Section.Panel.Children.Insert(at, _indicator);
        }
    }

    private void AutoScroll(Point position)
    {
        var scrollerPos = this.TranslatePoint(position, _scroller);
        if (scrollerPos is not { } p) return;
        var offset = _scroller.Offset;
        if (p.Y < AutoScrollEdge && offset.Y > 0)
            _scroller.Offset = new Vector(offset.X, Math.Max(0, offset.Y - AutoScrollStep));
        else if (p.Y > _scroller.Bounds.Height - AutoScrollEdge)
            _scroller.Offset = new Vector(offset.X, offset.Y + AutoScrollStep);
    }

    private void DragReleased(GraphWorkspaceViewModel graph, Point position)
    {
        var drag = _drag;
        CancelDrag();
        if (drag is null) return;
        if (!drag.Moving)
        {
            SelectCard(drag.Entry.Renderer.Id);
            return;
        }
        if (DropTarget(drag, position) is { } target)
            graph.MoveDrawOrderEntry(drag.Entry.Renderer.Id, target.Section.Slot, target.Section.Group, target.Index);
    }

    private void SelectCard(Guid rendererId)
    {
        _selectedId = rendererId;
        foreach (var section in _sections)
            foreach (var border in section.Panel.Children.OfType<Border>())
                if (border.Tag is DrawOrderEntry entry)
                    border.Classes.Set("selected", entry.Renderer.Id == rendererId);
    }

    private void CancelDrag()
    {
        (_indicator.Parent as Panel)?.Children.Remove(_indicator);
        if (_forbiddenSection is not null)
        {
            _forbiddenSection.BorderBrush = Brushes.Transparent;
            _forbiddenSection = null;
        }
        if (_drag is { } drag) Controls.CardDrag.End(drag.Card);
        _drag = null;
    }

    private static bool CanDrop(DrawOrderEntry entry, string? targetSlot) =>
        GraphNodeDefinition.Find(entry.Renderer.Kind)?.Card(entry.Context)?.Accepts(RenderTargets.Kind(targetSlot)) ?? true;

    // A section of the same scope under the pointer (when Target accepts the renderer), and the index among its other entries.
    private (Section Section, int Index)? DropTarget(Drag drag, Point position)
    {
        if (_forbiddenSection is not null)
        {
            _forbiddenSection.BorderBrush = Brushes.Transparent;
            _forbiddenSection = null;
        }
        foreach (var section in _sections)
        {
            if (section.Scope != drag.Scope) continue;
            var topLeft = section.Panel.TranslatePoint(new Point(0, 0), this);
            if (topLeft is not { } origin) continue;
            var bounds = new Rect(origin, section.Panel.Bounds.Size).Inflate(new Thickness(0, 6));
            if (!bounds.Contains(new Point(origin.X + 1, position.Y))) continue;
            if (!CanDrop(drag.Entry, section.Slot))
            {
                _forbiddenSection = section.Container;
                _forbiddenSection.Bind(Border.BorderBrushProperty, new DynamicResourceExtension("EffectErrorBrush"));
                return null;
            }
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

    private static TextBlock Muted(string value)
    {
        var block = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap };
        block.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        return block;
    }
}
