using System.ComponentModel;
using System.Globalization;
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

// #146/#185 the Quality and LOD page of the Draw Stack screen (docs/design/quality-lod.md §5). One block per scope
// (the effect root, each Spawnable Group): its hysteresis, then per quality tier the project uses its LOD bands (a
// project preset or Custom, edited as a distance list), then a table of the scope's renderer cards in Draw Stack order
// with one cell per tier: "All" (every distance) and one check per band ("< 20 m"); nothing checked = never drawn at
// that tier. Every change is one undo step. Notes list what a compile would warn about.
public sealed class QualityLodView : UserControl
{
    private readonly StackPanel _list = new() { Spacing = 6, Margin = new Thickness(16, 0, 16, 24), HorizontalAlignment = HorizontalAlignment.Left };
    private readonly TextBlock _hint = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(16, 0, 16, 8) };
    private readonly TextBlock _title = new() { Margin = new Thickness(16, 10, 0, 4) };
    private readonly Button _drawOrderPage = new() { Name = "DrawOrderPage" };
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;
    private bool _refreshQueued;
    private bool _editing;

    public QualityLodView()
    {
        _hint.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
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

    private void OnLanguageChanged(object? sender, EventArgs e) => QueueRefresh();

    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        if (!_editing) QueueRefresh();
    }

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsQualityLodOverview) or nameof(GraphWorkspaceViewModel.IsReadOnly))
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
        if (_graph is not { IsQualityLodOverview: true } graph) return;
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
        foreach (var scope in graph.DrawOrderScopes()) AddScope(graph, scope);
    }

    private void AddScope(GraphWorkspaceViewModel graph, DrawOrderScope scope)
    {
        var text = LocalizationService.Shared;
        var editable = !graph.IsReadOnly;
        var key = (scope.GroupId ?? Guid.Empty).ToString("N");
        var levels = graph.QualityLodLevels(scope.GroupId);
        var tiers = QualityLevels.UsedTiers();
        var header = new StackPanel { Spacing = 2, Margin = new Thickness(0, _list.Children.Count == 0 ? 4 : 18, 0, 2) };
        header.Children.Add(new TextBlock { Text = scope.Name, FontSize = 16, FontWeight = FontWeight.SemiBold });
        header.Children.Add(Muted(text.Get(scope.GroupId is null ? "DrawOrder.RootScope" : "DrawOrder.SpawnableScope")));
        _list.Children.Add(header);
        if (scope.Entries.Count == 0 && scope.GroupId is not null)
        {
            _list.Children.Add(Muted(text.Get("DrawOrder.NoRenderers")));
            return;
        }

        // Hysteresis (percent of a band border).
        var hysteresisRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Margin = new Thickness(16, 2, 0, 2) };
        hysteresisRow.Children.Add(new TextBlock { Text = text.Get("QualityLod.Hysteresis"), VerticalAlignment = VerticalAlignment.Center });
        var hysteresis = NumberBox("LodHysteresis_" + key, (levels.Hysteresis * 100).ToString("0.#", CultureInfo.InvariantCulture), 64, editable);
        ToolTip.SetTip(hysteresis, text.Get("QualityLod.HysteresisTip"));
        Commit(hysteresis, value =>
        {
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var percent)) return;
            graph.SetLodHysteresis(scope.GroupId, Math.Clamp(percent, 0, DrawLevels.MaximumHysteresis * 100) / 100);
        });
        hysteresisRow.Children.Add(hysteresis);
        hysteresisRow.Children.Add(new TextBlock { Text = "%", VerticalAlignment = VerticalAlignment.Center });
        _list.Children.Add(hysteresisRow);

        // Bands per tier: a preset or Custom.
        foreach (var tier in tiers) _list.Children.Add(TierRow(graph, scope, key, tier, levels.Tiers[tier], editable));

        // Membership table: one row per card, one cell per tier.
        var grid = new Grid { Margin = new Thickness(16, 6, 0, 4), ColumnDefinitions = new ColumnDefinitions("Auto" + string.Concat(tiers.Select(_ => ",Auto"))) };
        grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        AddCell(grid, new TextBlock { Text = text.Get("QualityLod.Draw"), FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 0, 16, 4) }, 0, 0);
        for (var column = 0; column < tiers.Count; column++)
            AddCell(grid, new TextBlock { Text = QualityLevels.Tiers[tiers[column]].Name, FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 0, 18, 4) }, 0, column + 1);
        var row = 1;
        foreach (var entry in scope.Entries)
        {
            grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
            var name = new StackPanel { Margin = new Thickness(0, 3, 16, 3), VerticalAlignment = VerticalAlignment.Center };
            name.Children.Add(new TextBlock { Text = DrawStackView.EntryDisplayName(entry), FontWeight = FontWeight.SemiBold, MaxWidth = 260, TextTrimming = TextTrimming.CharacterEllipsis });
            name.Children.Add(Muted(DrawStackView.CardLabel(entry)));
            AddCell(grid, name, row, 0);
            var membership = DrawLevels.Membership(entry.Renderer);
            for (var column = 0; column < tiers.Count; column++)
                AddCell(grid, MembershipCell(graph, entry, tiers[column], levels.Tiers[tiers[column]].Bands, membership[tiers[column]], editable), row, column + 1);
            row++;
        }
        var table = new Border { Child = grid, Padding = new Thickness(4), CornerRadius = new CornerRadius(6), BorderThickness = new Thickness(1) };
        table.Bind(Border.BorderBrushProperty, new DynamicResourceExtension("EffectPanelBorderBrush"));
        _list.Children.Add(table);
    }

    private Control TierRow(GraphWorkspaceViewModel graph, DrawOrderScope scope, string key, int tier, LodTierBands bands, bool editable)
    {
        var text = LocalizationService.Shared;
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Margin = new Thickness(16, 2, 0, 2) };
        row.Children.Add(new TextBlock { Text = QualityLevels.Tiers[tier].Name, MinWidth = 90, VerticalAlignment = VerticalAlignment.Center, FontWeight = FontWeight.SemiBold });
        var presets = graph.LodPresets;
        var picker = new ComboBox { Name = $"LodPreset_{key}_{tier}", MinWidth = 160, IsEnabled = editable };
        picker.Items.Add(text.Get("QualityLod.Custom"));
        foreach (var preset in presets) picker.Items.Add(preset.Name);
        var selected = bands.Preset is { } id ? presets.ToList().FindIndex(preset => preset.Id == id) : -1;
        if (bands.Preset is not null && selected < 0) picker.Items.Add(text.Get("QualityLod.MissingPreset"));
        picker.SelectedIndex = bands.Preset is null ? 0 : selected >= 0 ? selected + 1 : picker.Items.Count - 1;
        AutomationProperties.SetName(picker, text.Get("QualityLod.BandsOf", QualityLevels.Tiers[tier].Name));
        picker.SelectionChanged += (_, _) =>
        {
            if (picker.SelectedIndex < 0 || picker.SelectedIndex > presets.Count) return;
            var preset = picker.SelectedIndex == 0 ? (Guid?)null : presets[picker.SelectedIndex - 1].Id;
            if (preset == bands.Preset) return;
            graph.SetLodPreset(scope.GroupId, tier, preset);
        };
        row.Children.Add(picker);
        var list = NumberBox($"LodBands_{key}_{tier}", string.Join(", ", bands.Bands.Select(band => band.ToString("0.###", CultureInfo.InvariantCulture))), 220,
            editable && bands.Preset is null);
        list.Watermark = text.Get("QualityLod.BandsWatermark");
        ToolTip.SetTip(list, text.Get("QualityLod.BandsTip"));
        Commit(list, value =>
        {
            var parts = (value ?? "").Split([',', ' ', ';'], StringSplitOptions.RemoveEmptyEntries);
            var parsed = new List<double>();
            foreach (var part in parts)
            {
                if (!double.TryParse(part, NumberStyles.Float, CultureInfo.InvariantCulture, out var distance)) return;
                parsed.Add(distance);
            }
            parsed = parsed.Distinct().Order().ToList();
            if (!parsed.SequenceEqual(bands.Bands)) graph.SetLodBands(scope.GroupId, tier, parsed);
        });
        row.Children.Add(list);
        row.Children.Add(new TextBlock { Text = "m", VerticalAlignment = VerticalAlignment.Center });
        return row;
    }

    private Control MembershipCell(GraphWorkspaceViewModel graph, DrawOrderEntry entry, int tier, IReadOnlyList<double> bands,
        TierMembership membership, bool editable)
    {
        var text = LocalizationService.Shared;
        var key = entry.Renderer.Id.ToString("N") + "_" + tier;
        var cell = new WrapPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 3, 18, 3), MaxWidth = 260, VerticalAlignment = VerticalAlignment.Center };
        var all = new CheckBox { Name = "LodAll_" + key, Content = text.Get("QualityLod.AllLods"), IsChecked = membership.All, IsEnabled = editable, Margin = new Thickness(0, 0, 8, 0) };
        cell.Children.Add(all);
        var checks = new List<CheckBox>();
        for (var band = 0; band < bands.Count; band++)
        {
            var check = new CheckBox
            {
                Name = $"LodBand_{key}_{band}",
                Content = text.Get("QualityLod.BandUpTo", bands[band].ToString("0.###", CultureInfo.InvariantCulture)),
                IsChecked = membership.All || membership.Bands.Contains(band),
                IsEnabled = editable && !membership.All,
                Margin = new Thickness(0, 0, 8, 0)
            };
            checks.Add(check);
            cell.Children.Add(check);
        }
        if (!membership.All && membership.Bands.Count == 0) cell.Children.Add(Muted(text.Get("QualityLod.Never")));
        void Apply()
        {
            var next = all.IsChecked == true ? TierMembership.Always
                : new TierMembership(false, checks.Select((check, band) => (check, band)).Where(item => item.check.IsChecked == true).Select(item => item.band).ToArray());
            graph.SetDrawLevel(entry.Renderer.Id, tier, next);
        }
        all.IsCheckedChanged += (_, _) => Apply();
        foreach (var check in checks) check.IsCheckedChanged += (_, _) => Apply();
        return cell;
    }

    private TextBox NumberBox(string name, string value, double width, bool editable) => new()
    {
        Name = name,
        Text = value,
        Width = width,
        MinHeight = 26,
        Padding = new Thickness(6, 3),
        VerticalContentAlignment = VerticalAlignment.Center,
        IsEnabled = editable
    };

    // A text box commits on Enter or when it loses focus; the page refreshes afterwards.
    private void Commit(TextBox box, Action<string?> commit)
    {
        void Run()
        {
            _editing = false;
            commit(box.Text);
            QueueRefresh();
        }
        box.GotFocus += (_, _) => _editing = true;
        box.LostFocus += (_, _) => Run();
        box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Run(); e.Handled = true; } };
    }

    private static void AddCell(Grid grid, Control control, int row, int column)
    {
        Grid.SetRow(control, row);
        Grid.SetColumn(control, column);
        grid.Children.Add(control);
    }

    private static TextBlock Muted(string value)
    {
        var block = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap };
        block.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        return block;
    }
}
