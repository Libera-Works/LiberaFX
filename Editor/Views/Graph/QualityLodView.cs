using System.ComponentModel;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// #146/#185/#247 the Quality and LOD page of the Draw Stack screen (docs/design/quality-lod.md §5). One table for the
// whole effect. Quality Profiles: one row per draw (CPU Particle, GPU Particle, Direct Draw) with its renderer cards
// below it, and per Spawnable Group with its own rows below it; one check per quality tier. A row above is the parent:
// off at a tier, the rows below it do not draw there and their checks are disabled. #391: after the tiers one check per
// Feature Level, when the checked renderers of the effect's engines have more than one. LOD: one card per tier (the
// effect's bands, each Spawnable instance measuring from its own position) with "+ LOD"; selecting a card opens its
// LODs in the Inspector (QualityLodInspector). No LOD = the checks above at every distance. Every change is one undo
// step. Notes list what a compile would warn about.
public sealed class QualityLodView : UserControl
{
    private readonly StackPanel _list = new() { Spacing = 6, Margin = new Thickness(16, 0, 16, 24), HorizontalAlignment = HorizontalAlignment.Left };
    private readonly TextBlock _hint = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(16, 0, 16, 8), MaxWidth = 900, HorizontalAlignment = HorizontalAlignment.Left };
    private readonly TextBlock _title = new() { Margin = new Thickness(16, 10, 0, 4) };
    private readonly Button _drawOrderPage = new() { Name = "DrawOrderPage" };
    private readonly HashSet<Guid> _collapsed = [];
    private readonly QualityLodInspector _inspector = new();
    private readonly Border _inlineInspector = new() { Padding = new Thickness(8), CornerRadius = new CornerRadius(6), BorderThickness = new Thickness(1), MaxWidth = 520, HorizontalAlignment = HorizontalAlignment.Left };
    private ActiveGraphProvider? _inspectorProvider;
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;
    private bool _refreshQueued;

    public QualityLodView()
    {
        _hint.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        _inlineInspector.Bind(Border.BorderBrushProperty, new DynamicResourceExtension("EffectPanelBorderBrush"));
        var scroller = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = _list
        };
        var root = new DockPanel();
        _title.Classes.Add("flow-title");
        _drawOrderPage.Classes.Add("editor-action");
        _drawOrderPage.VerticalAlignment = VerticalAlignment.Bottom;
        _drawOrderPage.Margin = new Thickness(0, 6, 0, 2);
        _drawOrderPage.Click += (_, _) => _graph?.SetQualityLodPage(false);
        var titleRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12 };
        titleRow.Children.Add(_title);
        titleRow.Children.Add(_drawOrderPage);
        DockPanel.SetDock(titleRow, Avalonia.Controls.Dock.Top);
        DockPanel.SetDock(_hint, Avalonia.Controls.Dock.Top);
        root.Children.Add(titleRow);
        root.Children.Add(_hint);
        root.Children.Add(scroller);
        Content = root;
        this.Bind(BackgroundProperty, new DynamicResourceExtension("EffectWindowBackgroundBrush"));
        _inspector.Changed += QueueRefresh;
        AttachedToVisualTree += (_, _) => { _attached = true; Observe(); Refresh(); };
        DetachedFromVisualTree += (_, _) => { _attached = false; PublishInspector(); Observe(); };
        PropertyChanged += (_, e) => { if (e.Property == IsVisibleProperty) PublishInspector(); };
    }

    /// <summary>The Inspector content for the selected tier card (shown inline when no main window supplies an Inspector).</summary>
    internal QualityLodInspector Inspector => _inspector;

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
        _inspectorProvider = _attached && TopLevel.GetTopLevel(this)?.DataContext is ViewModels.Main.MainViewModel main ? main.ActiveGraphProvider : null;
        if (_graph is null) return;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.History.StateChanged += OnHistoryChanged;
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => QueueRefresh();

    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        if (!_inspector.Editing) QueueRefresh();
    }

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsQualityLodOverview) or nameof(GraphWorkspaceViewModel.IsReadOnly)
            or nameof(GraphWorkspaceViewModel.SelectedQualityLodTier))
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
        _inlineInspector.Child = null;
        _list.Children.Clear();
        if (_graph is not { IsQualityLodOverview: true } graph)
        {
            PublishInspector();
            return;
        }
        var text = LocalizationService.Shared;
        _title.Text = text.Get("QualityLod.Title");
        _drawOrderPage.Content = "← " + text.Get("QualityLod.DrawOrderTab");
        _hint.Text = text.Get("QualityLod.Hint");
        foreach (var note in graph.QualityLodNotes())
        {
            var warning = new TextBlock { Text = "⚠ " + note, TextWrapping = TextWrapping.Wrap, MaxWidth = 900 };
            warning.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectWarningForegroundBrush"));
            _list.Children.Add(warning);
        }
        var rows = graph.QualityLodRows();
        var tiers = QualityLevels.UsedTiers();
        _list.Children.Add(Heading(text.Get("QualityLod.Profiles")));
        _list.Children.Add(Muted(text.Get("QualityLod.ProfilesHint"), 900));
        _list.Children.Add(rows.Count == 0 ? Muted(text.Get("DrawOrder.NoRenderers")) : ProfileTable(graph, rows, tiers));
        _list.Children.Add(Heading(text.Get("QualityLod.Lod")));
        _list.Children.Add(Muted(text.Get("QualityLod.LodHint"), 900));
        if (graph.SelectedQualityLodTier is { } stale && !tiers.Contains(stale)) graph.SelectedQualityLodTier = null;
        _list.Children.Add(TierCards(graph, tiers));
        // #233: the effect's budget group, priority and When over budget.
        _list.Children.Add(Heading(text.Get("QualityLod.Budget")));
        _list.Children.Add(Muted(text.Get("QualityLod.BudgetHint"), 900));
        _list.Children.Add(QualityLodBudget.Build(graph, QueueRefresh));
        _inspector.ShowTitle = _inspectorProvider is null;
        if (graph.SelectedQualityLodTier is { } tier) _inspector.Show(graph, tier);
        else _inspector.Clear();
        PublishInspector();
        if (_inspectorProvider is null && graph.SelectedQualityLodTier is not null)
        {
            // No main window (tests, a bare editor view): the Inspector content shows below the cards.
            _inlineInspector.Child = _inspector;
            _list.Children.Add(_inlineInspector);
        }
    }

    // The tier card's LODs go to the main window's Inspector while this page is shown and a card is selected.
    private void PublishInspector()
    {
        if (_inspectorProvider is not { } provider) return;
        if (_attached && IsVisible && _graph is { IsQualityLodOverview: true, SelectedQualityLodTier: { } tier })
        {
            _inlineInspector.Child = null;
            provider.ActiveGpuContainerId = null;
            provider.ActiveInspectorTitle = LocalizationService.Shared.Get("QualityLod.InspectorTitle", QualityLevels.Tiers[tier].Name);
            provider.ActiveGpuInspector = _inspector;
        }
        else if (ReferenceEquals(provider.ActiveGpuInspector, _inspector))
        {
            provider.ActiveGpuInspector = null;
            provider.ActiveInspectorTitle = null;
        }
    }

    private Control ProfileTable(GraphWorkspaceViewModel graph, IReadOnlyList<DrawLevelsRow> rows, IReadOnlyList<int> tiers)
    {
        var text = LocalizationService.Shared;
        var editable = !graph.IsReadOnly;
        var levels = graph.FeatureLevelColumns(rows);
        var last = tiers.Count + levels.Count + 1;
        var grid = new Grid { Margin = new Thickness(0, 4, 0, 4), ColumnDefinitions = new ColumnDefinitions("Auto" + string.Concat(Enumerable.Repeat(",Auto", last))) };
        grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        AddCell(grid, new TextBlock { Text = text.Get("QualityLod.Draw"), FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 0, 16, 4) }, 0, 0);
        for (var column = 0; column < tiers.Count; column++)
            AddCell(grid, new TextBlock { Text = QualityLevels.Tiers[tiers[column]].Name, FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 0, 18, 4), HorizontalAlignment = HorizontalAlignment.Center }, 0, column + 1);
        for (var column = 0; column < levels.Count; column++)
        {
            var (level, renderers) = levels[column];
            var heading = new TextBlock { Name = "FeatureLevel_" + level, Text = text.Get("QualityLod.FeatureLevel", level), FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 0, 18, 4), HorizontalAlignment = HorizontalAlignment.Center };
            ToolTip.SetTip(heading, text.Get("TargetRenderers.FeatureLevel" + level) + "\n" + (renderers.Count == 0 ? text.Get("QualityLod.FeatureLevelUnused")
                : string.Join(", ", renderers.Select(renderer => renderer.Name))) + "\n" + text.Get("TargetRenderers.Settings.FeatureLevelHelp"));
            AddCell(grid, heading, 0, tiers.Count + 1 + column);
        }
        var whenOff = new TextBlock { Text = text.Get("QualityLod.WhenOff"), FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 0, 0, 4) };
        ToolTip.SetTip(whenOff, text.Get("QualityLod.WhenOffTip"));
        AddCell(grid, whenOff, 0, last);
        var row = 1;
        foreach (var place in DrawLevelsTree.Walk(rows))
        {
            if (place.Ancestors.Any(ancestor => _collapsed.Contains(ancestor.Node.Id))) continue;
            grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
            AddCell(grid, NameCell(place), row, 0);
            var membership = place.Row.Membership;
            for (var column = 0; column < tiers.Count; column++)
                AddCell(grid, ProfileCell(graph, place, tiers[column], membership[tiers[column]], editable), row, column + 1);
            for (var column = 0; column < levels.Count; column++)
                AddCell(grid, FeatureLevelCell(graph, place, levels[column].Level, editable), row, tiers.Count + 1 + column);
            if (DrawLevels.CanStop(place.Row.Node)) AddCell(grid, WhenOffCell(graph, place, editable), row, last);
            row++;
        }
        var table = new Border { Child = grid, Padding = new Thickness(8, 4), CornerRadius = new CornerRadius(6), BorderThickness = new Thickness(1), HorizontalAlignment = HorizontalAlignment.Left };
        table.Bind(Border.BorderBrushProperty, new DynamicResourceExtension("EffectPanelBorderBrush"));
        return table;
    }

    private Control ProfileCell(GraphWorkspaceViewModel graph, DrawLevelsPlace place, int tier, TierMembership membership, bool editable)
    {
        var text = LocalizationService.Shared;
        var check = new CheckBox
        {
            Name = $"Quality_{place.Row.Node.Id:N}_{tier}",
            IsChecked = !membership.IsNever,
            IsEnabled = editable && !place.Row.ReadOnly && place.ParentsOn(tier),
            MinWidth = 0
        };
        AutomationProperties.SetName(check, $"{place.Row.Node.Name} · {QualityLevels.Tiers[tier].Name}");
        if (place.Row.ReadOnly) ToolTip.SetTip(check, text.Get("QualityLod.ReadOnlyCopy"));
        else if (place.Ancestors.FirstOrDefault(ancestor => ancestor.Membership[tier].IsNever) is { } off)
            ToolTip.SetTip(check, text.Get("QualityLod.ParentOff", off.Node.Name, QualityLevels.Tiers[tier].Name));
        var id = place.Row.Node.Id;
        check.IsCheckedChanged += (_, _) => { if (!graph.SetQualityOn(id, tier, check.IsChecked == true)) QueueRefresh(); };
        var cell = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 2, Margin = new Thickness(0, 2, 18, 2), HorizontalAlignment = HorizontalAlignment.Center };
        cell.Children.Add(check);
        if (!membership.All && !membership.IsNever)
        {
            // Drawn in some LODs only: the tier card's Inspector edits which.
            var limited = Muted(text.Get("QualityLod.Limited"));
            limited.VerticalAlignment = VerticalAlignment.Center;
            ToolTip.SetTip(limited, text.Get("QualityLod.LimitedTip"));
            cell.Children.Add(limited);
        }
        return cell;
    }

    // #391: a row's check at a Feature Level (target-renderers.md §12). The parent rule is the one of the tiers.
    private Control FeatureLevelCell(GraphWorkspaceViewModel graph, DrawLevelsPlace place, int level, bool editable)
    {
        var text = LocalizationService.Shared;
        var bit = DrawLevels.LevelBit(level);
        var off = place.Ancestors.FirstOrDefault(ancestor => (ancestor.OffAt & bit) != 0);
        var name = text.Get("QualityLod.FeatureLevel", level);
        var check = new CheckBox
        {
            Name = $"FeatureLevel_{place.Row.Node.Id:N}_{level}",
            IsChecked = (place.Row.OffAt & bit) == 0,
            IsEnabled = editable && !place.Row.ReadOnly && off is null,
            MinWidth = 0,
            Margin = new Thickness(0, 2, 18, 2),
            HorizontalAlignment = HorizontalAlignment.Center
        };
        AutomationProperties.SetName(check, $"{place.Row.Node.Name} · {name}");
        if (place.Row.ReadOnly) ToolTip.SetTip(check, text.Get("QualityLod.ReadOnlyCopy"));
        else if (off is not null) ToolTip.SetTip(check, text.Get("QualityLod.ParentOff", off.Node.Name, name));
        var id = place.Row.Node.Id;
        check.IsCheckedChanged += (_, _) => { if (!graph.SetFeatureLevelOn(id, level, check.IsChecked == true)) QueueRefresh(); };
        return check;
    }

    // #231 Hide or Stop (quality-lod.md §8.1): Spawnable Groups and CPU / GPU Particles only.
    private Control WhenOffCell(GraphWorkspaceViewModel graph, DrawLevelsPlace place, bool editable)
    {
        var text = LocalizationService.Shared;
        var choice = new ComboBox
        {
            Name = $"WhenOff_{place.Row.Node.Id:N}",
            ItemsSource = new[] { text.Get("QualityLod.Hide"), text.Get("QualityLod.Stop") },
            SelectedIndex = DrawLevels.Stops(place.Row.Node) ? 1 : 0,
            IsEnabled = editable && !place.Row.ReadOnly,
            MinWidth = 90,
            Margin = new Thickness(0, 2, 0, 2),
            VerticalAlignment = VerticalAlignment.Center
        };
        AutomationProperties.SetName(choice, $"{place.Row.Node.Name} · {text.Get("QualityLod.WhenOff")}");
        ToolTip.SetTip(choice, place.Row.ReadOnly ? text.Get("QualityLod.ReadOnlyCopy") : text.Get("QualityLod.WhenOffTip"));
        var id = place.Row.Node.Id;
        choice.SelectionChanged += (_, _) => { if (!graph.SetQualityStop(id, choice.SelectedIndex == 1)) QueueRefresh(); };
        return choice;
    }

    private Control NameCell(DrawLevelsPlace place)
    {
        var text = LocalizationService.Shared;
        var row = place.Row;
        var cell = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, Margin = new Thickness(place.Ancestors.Count * 20, 3, 16, 3), VerticalAlignment = VerticalAlignment.Center };
        if (row.Children.Count > 0)
        {
            var collapsed = _collapsed.Contains(row.Node.Id);
            var expand = new Button
            {
                Name = "QualityExpand_" + row.Node.Id.ToString("N"),
                Content = collapsed ? "▶" : "▼",
                Padding = new Thickness(4, 0),
                MinWidth = 0,
                MinHeight = 0,
                Background = Brushes.Transparent,
                BorderThickness = new Thickness(0),
                VerticalAlignment = VerticalAlignment.Center
            };
            AutomationProperties.SetName(expand, row.Node.Name);
            expand.Click += (_, _) =>
            {
                if (!_collapsed.Remove(row.Node.Id)) _collapsed.Add(row.Node.Id);
                QueueRefresh();
            };
            cell.Children.Add(expand);
        }
        else cell.Children.Add(new Border { Width = 18 });
        var name = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        name.Children.Add(new TextBlock
        {
            Text = RowName(row),
            FontWeight = row.Kind == DrawLevelsRowKind.Card ? FontWeight.Normal : FontWeight.SemiBold,
            MaxWidth = 280,
            TextTrimming = TextTrimming.CharacterEllipsis
        });
        name.Children.Add(Muted(RowKind(row)));
        cell.Children.Add(name);
        return cell;
    }

    /// <summary>A row's name: a card shows its renderer's own name, or its card label while it was never renamed.</summary>
    internal static string RowName(DrawLevelsRow row)
    {
        if (row.Kind != DrawLevelsRowKind.Card || row.Entry is not { } entry) return row.Node.Name;
        var label = DrawStackView.CardLabel(entry);
        return entry.Owner is not null && (string.Equals(entry.Renderer.Name, label, StringComparison.Ordinal) ||
            string.Equals(entry.Renderer.Name, GraphNodeDefinition.Find(entry.Renderer.Kind)?.Card(entry.Context)?.Name, StringComparison.Ordinal))
            ? label : entry.Renderer.Name;
    }

    /// <summary>What the row is: Spawnable Group, Effect, the draw's node type or the card label.</summary>
    internal static string RowKind(DrawLevelsRow row) => row.Kind switch
    {
        DrawLevelsRowKind.Group => LocalizationService.Shared.Get(row.OwnBands ? "QualityLod.EffectNode" : "QualityLod.Spawnable"),
        DrawLevelsRowKind.Card when row.Entry is { } card => DrawStackView.CardLabel(card),
        _ => GraphNodeDefinition.Find(row.Node.Kind) is { } definition
            ? string.IsNullOrEmpty(definition.DisplayNameKey) ? definition.Name : LocalizationService.Shared.Get(definition.DisplayNameKey)
            : row.Node.Kind.Value
    };

    private Control TierCards(GraphWorkspaceViewModel graph, IReadOnlyList<int> tiers)
    {
        var text = LocalizationService.Shared;
        var levels = graph.QualityLodLevels();
        var panel = new WrapPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 4, 0, 4) };
        foreach (var tier in tiers)
        {
            var bands = levels.Tiers[tier];
            var body = new StackPanel { Spacing = 4 };
            body.Children.Add(new TextBlock { Text = QualityLevels.Tiers[tier].Name, FontWeight = FontWeight.SemiBold, FontSize = 14 });
            body.Children.Add(Muted(bands.Bands.Count == 0 ? text.Get("QualityLod.NoLod")
                : text.Get("QualityLod.LodCount", bands.Bands.Count, DrawLevels.Describe(bands.Bands)), 220));
            if (bands.Preset is { } preset)
                body.Children.Add(Muted(graph.LodPresets.FirstOrDefault(item => item.Id == preset)?.Name ?? text.Get("QualityLod.MissingPreset"), 220));
            var add = new Button { Name = "LodAdd_" + tier, Content = text.Get("QualityLod.AddLod"), IsEnabled = !graph.IsReadOnly, Margin = new Thickness(0, 4, 0, 0) };
            add.Classes.Add("editor-action");
            AutomationProperties.SetName(add, text.Get("QualityLod.AddLodTo", QualityLevels.Tiers[tier].Name));
            add.Click += (_, e) =>
            {
                e.Handled = true;
                SelectTier(graph, tier);
                graph.AddLodBand(tier);
            };
            body.Children.Add(add);
            var card = new Border
            {
                Name = "LodTier_" + tier,
                Child = body,
                Padding = new Thickness(12, 8),
                Margin = new Thickness(0, 0, 10, 10),
                MinWidth = 150,
                Cursor = new Cursor(StandardCursorType.Hand)
            };
            card.Classes.Add("flow-card");
            card.Classes.Add("clickable");
            if (graph.SelectedQualityLodTier == tier) card.Classes.Add("selected");
            ToolTip.SetTip(card, text.Get("QualityLod.TierCardTip"));
            card.PointerPressed += (_, e) =>
            {
                if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
                e.Handled = true;
                SelectTier(graph, tier);
            };
            panel.Children.Add(card);
        }
        return panel;
    }

    /// <summary>Selects a tier card: the Inspector shows its LODs (node selection is cleared so the Inspector is free).</summary>
    internal void SelectTier(GraphWorkspaceViewModel graph, int tier)
    {
        graph.SelectNode(null);
        graph.SelectedQualityLodTier = tier;
        QueueRefresh();
    }

    private static TextBlock Heading(string value) => new() { Text = value, FontSize = 16, FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 14, 0, 0) };

    private static void AddCell(Grid grid, Control control, int row, int column)
    {
        Grid.SetRow(control, row);
        Grid.SetColumn(control, column);
        grid.Children.Add(control);
    }

    internal static TextBlock Muted(string value, double maxWidth = double.PositiveInfinity)
    {
        var block = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap, MaxWidth = maxWidth, HorizontalAlignment = HorizontalAlignment.Left };
        block.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        return block;
    }
}
