using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// #247 the Inspector of a Quality and LOD tier card (docs/design/quality-lod.md §5): the tier's bands (a project preset
// or Custom; each LOD's far distance, "+ LOD", remove), the effect's hysteresis, then per LOD (and beyond the last one)
// the rows that are on at this tier in Quality Profiles, each with a check. The parent rule holds here too: a row whose
// parent is off in an LOD cannot be checked there. A row keeps at least one LOD (turn it off in Quality Profiles
// instead), and draws beyond the last LOD only while it is on in every LOD. Every change is one undo step.
public sealed class QualityLodInspector : UserControl
{
    private readonly StackPanel _panel = new() { Spacing = 6, Margin = new Thickness(8, 6, 8, 12) };

    public QualityLodInspector()
    {
        Content = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = _panel
        };
    }

    /// <summary>Raised after an edit the page should show (the page refreshes this content too).</summary>
    public event Action? Changed;

    /// <summary>A text box has focus: the page waits with its refresh until it commits.</summary>
    public bool Editing { get; private set; }

    public int? Tier { get; private set; }

    public void Clear()
    {
        Tier = null;
        _panel.Children.Clear();
    }

    public bool ShowTitle { get; set; } = true;

    public void Show(GraphWorkspaceViewModel graph, int tier)
    {
        Tier = tier;
        _panel.Children.Clear();
        var text = LocalizationService.Shared;
        var editable = !graph.IsReadOnly;
        var levels = graph.QualityLodLevels();
        var bands = levels.Tiers[tier];
        // In the main window's Inspector the pane's heading names the tier; shown on the page, the editor names it itself.
        if (ShowTitle)
            _panel.Children.Add(new TextBlock { Text = text.Get("QualityLod.InspectorTitle", QualityLevels.Tiers[tier].Name), FontSize = 15, FontWeight = FontWeight.SemiBold });

        // Preset or Custom.
        var presets = graph.LodPresets;
        var picker = new ComboBox { Name = $"LodPreset_{tier}", MinWidth = 180, IsEnabled = editable };
        picker.Items.Add(text.Get("QualityLod.Custom"));
        foreach (var preset in presets) picker.Items.Add(preset.Name);
        var selected = bands.Preset is { } id ? presets.ToList().FindIndex(preset => preset.Id == id) : -1;
        if (bands.Preset is not null && selected < 0) picker.Items.Add(text.Get("QualityLod.MissingPreset"));
        picker.SelectedIndex = bands.Preset is null ? 0 : selected >= 0 ? selected + 1 : picker.Items.Count - 1;
        AutomationProperties.SetName(picker, text.Get("QualityLod.BandsOf", QualityLevels.Tiers[tier].Name));
        ToolTip.SetTip(picker, text.Get("QualityLod.PresetTip"));
        picker.SelectionChanged += (_, _) =>
        {
            if (picker.SelectedIndex < 0 || picker.SelectedIndex > presets.Count) return;
            var preset = picker.SelectedIndex == 0 ? (Guid?)null : presets[picker.SelectedIndex - 1].Id;
            if (preset == bands.Preset) return;
            graph.SetLodPreset(tier, preset);
            Changed?.Invoke();
        };
        _panel.Children.Add(Labeled(text.Get("QualityLod.Preset"), picker));

        // The LODs: each from the previous border to its own.
        if (bands.Bands.Count == 0) _panel.Children.Add(QualityLodView.Muted(text.Get("QualityLod.NoLodHint"), 420));
        for (var band = 0; band < bands.Bands.Count; band++) _panel.Children.Add(BandRow(graph, tier, bands, band, editable));
        var add = new Button { Name = $"LodAddInspector_{tier}", Content = text.Get("QualityLod.AddLod"), IsEnabled = editable, HorizontalAlignment = HorizontalAlignment.Left };
        add.Classes.Add("editor-action");
        AutomationProperties.SetName(add, text.Get("QualityLod.AddLodTo", QualityLevels.Tiers[tier].Name));
        add.Click += (_, _) => { graph.AddLodBand(tier); Changed?.Invoke(); };
        _panel.Children.Add(add);

        // Hysteresis (percent of a band border, the whole effect).
        var hysteresis = NumberBox("LodHysteresis", (levels.Hysteresis * 100).ToString("0.#", CultureInfo.InvariantCulture), 64, editable);
        Controls.NumberDrag.SetMaximum(hysteresis, DrawLevels.MaximumHysteresis * 100);
        ToolTip.SetTip(hysteresis, text.Get("QualityLod.HysteresisTip"));
        Commit(hysteresis, value =>
        {
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var percent)) return;
            graph.SetLodHysteresis(Math.Clamp(percent, 0, DrawLevels.MaximumHysteresis * 100) / 100);
        });
        var hysteresisRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        hysteresisRow.Children.Add(hysteresis);
        hysteresisRow.Children.Add(new TextBlock { Text = "%", VerticalAlignment = VerticalAlignment.Center });
        _panel.Children.Add(Labeled(text.Get("QualityLod.Hysteresis"), hysteresisRow));
        // #249: the transition window (seconds, the whole effect) for draws whose material reads LOD Fade; empty = the
        // project's value (Settings ▸ Project ▸ Quality and LOD), shown beside the box.
        var transition = NumberBox("LodTransition", levels.Transition?.ToString("0.##", CultureInfo.InvariantCulture) ?? "", 64, editable);
        Controls.NumberDrag.SetMaximum(transition, DrawLevels.MaximumTransition);
        ToolTip.SetTip(transition, text.Get("QualityLod.TransitionTip"));
        Commit(transition, value =>
        {
            if (string.IsNullOrWhiteSpace(value))
            {
                graph.SetLodTransition(null);
                return;
            }
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var seconds)) return;
            graph.SetLodTransition(Math.Clamp(seconds, 0, DrawLevels.MaximumTransition));
        });
        var transitionRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        transitionRow.Children.Add(transition);
        transitionRow.Children.Add(new TextBlock
        {
            Name = "LodTransitionProject", VerticalAlignment = VerticalAlignment.Center,
            Text = text.Get("QualityLod.TransitionProject",
                QualityLevels.CurrentTransition.ToString("0.##", CultureInfo.InvariantCulture))
        });
        _panel.Children.Add(Labeled(text.Get("QualityLod.Transition"), transitionRow));

        if (bands.Bands.Count == 0) return;
        // Per LOD, the rows on at this tier, then beyond the last LOD.
        var rows = graph.QualityLodRows();
        for (var band = 0; band <= bands.Bands.Count; band++)
        {
            var title = band < bands.Bands.Count
                ? text.Get("QualityLod.LodRange", band, Distance(band == 0 ? 0 : bands.Bands[band - 1]), Distance(bands.Bands[band]))
                : text.Get("QualityLod.Beyond", Distance(bands.Bands[^1]));
            _panel.Children.Add(new TextBlock { Text = title, FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 10, 0, 0) });
            if (band == bands.Bands.Count) _panel.Children.Add(QualityLodView.Muted(text.Get("QualityLod.BeyondHint"), 420));
            var any = false;
            foreach (var place in DrawLevelsTree.Walk(rows))
            {
                if (place.Row.Kind is DrawLevelsRowKind.Screen or DrawLevelsRowKind.Fluid || place.Row.Membership[tier].IsNever || !place.ParentsOn(tier) || place.Ancestors.Any(ancestor => ancestor.OwnBands)) continue;
                _panel.Children.Add(LodCheck(graph, place, tier, band, bands.Bands.Count, editable));
                any = true;
            }
            if (!any) _panel.Children.Add(QualityLodView.Muted(text.Get("QualityLod.NothingOn"), 420));
        }
    }

    private Control BandRow(GraphWorkspaceViewModel graph, int tier, LodTierBands bands, int band, bool editable)
    {
        var text = LocalizationService.Shared;
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        row.Children.Add(new TextBlock { Text = text.Get("QualityLod.LodName", band), MinWidth = 52, VerticalAlignment = VerticalAlignment.Center, FontWeight = FontWeight.SemiBold });
        row.Children.Add(new TextBlock { Text = Distance(band == 0 ? 0 : bands.Bands[band - 1]) + " –", VerticalAlignment = VerticalAlignment.Center });
        var distance = NumberBox($"LodDistance_{tier}_{band}", Distance(bands.Bands[band]), 72, editable && bands.Preset is null);
        ToolTip.SetTip(distance, text.Get(bands.Preset is null ? "QualityLod.DistanceTip" : "QualityLod.PresetDistanceTip"));
        AutomationProperties.SetName(distance, text.Get("QualityLod.LodName", band));
        Commit(distance, value =>
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var metres) && metres != bands.Bands[band])
                graph.MoveLodBand(tier, band, metres);
        });
        row.Children.Add(distance);
        row.Children.Add(new TextBlock { Text = "m", VerticalAlignment = VerticalAlignment.Center });
        var remove = new Button { Name = $"LodRemove_{tier}_{band}", Content = "×", IsEnabled = editable, Padding = new Thickness(6, 0) };
        remove.Classes.Add("editor-tool");
        ToolTip.SetTip(remove, text.Get("QualityLod.RemoveLod"));
        AutomationProperties.SetName(remove, text.Get("QualityLod.RemoveLod") + " " + text.Get("QualityLod.LodName", band));
        remove.Click += (_, _) => { graph.RemoveLodBand(tier, band); Changed?.Invoke(); };
        row.Children.Add(remove);
        return row;
    }

    // One row's check in one LOD (band = count: beyond the last LOD).
    private Control LodCheck(GraphWorkspaceViewModel graph, DrawLevelsPlace place, int tier, int band, int count, bool editable)
    {
        var text = LocalizationService.Shared;
        var membership = place.Row.Membership[tier];
        bool On(TierMembership item) => band == count ? item.All : item.All || item.Bands.Contains(band);
        var on = On(membership);
        var check = new CheckBox
        {
            Name = $"LodOn_{place.Row.Node.Id:N}_{tier}_{band}",
            IsChecked = on,
            Margin = new Thickness(place.Ancestors.Count * 18, 0, 0, 0),
            Content = new StackPanel
            {
                Orientation = Orientation.Horizontal,
                Spacing = 6,
                Children =
                {
                    new TextBlock { Text = QualityLodView.RowName(place.Row), FontWeight = place.Row.Kind == DrawLevelsRowKind.Card ? FontWeight.Normal : FontWeight.SemiBold, MaxWidth = 220, TextTrimming = TextTrimming.CharacterEllipsis },
                    QualityLodView.Muted(QualityLodView.RowKind(place.Row))
                }
            }
        };
        AutomationProperties.SetName(check, $"{place.Row.Node.Name} · {QualityLevels.Tiers[tier].Name} · {band}");
        string? why = null;
        if (place.Row.ReadOnly) why = text.Get("QualityLod.ReadOnlyCopy");
        else if (place.Row.OwnBands) why = text.Get("QualityLod.OwnBands");
        else if (place.Ancestors.FirstOrDefault(ancestor => !On(ancestor.Membership[tier])) is { } off) why = text.Get("QualityLod.ParentOffInLod", off.Node.Name);
        else if (band == count && !on && !membership.All && membership.Bands.Count < count) why = text.Get("QualityLod.BeyondNeedsAll");
        else if (band < count && on && (membership.All ? count == 1 : membership.Bands.Count == 1)) why = text.Get("QualityLod.KeepOne");
        check.IsEnabled = editable && why is null;
        if (why is not null) ToolTip.SetTip(check, why);
        var id = place.Row.Node.Id;
        check.IsCheckedChanged += (_, _) => { graph.SetLodOn(id, tier, band, check.IsChecked == true); Changed?.Invoke(); };
        return check;
    }

    private static Control Labeled(string label, Control control)
    {
        var row = new StackPanel { Spacing = 2 };
        row.Children.Add(QualityLodView.Muted(label));
        row.Children.Add(control);
        return row;
    }

    private static string Distance(double metres) => metres.ToString("0.###", CultureInfo.InvariantCulture);

    private static TextBox NumberBox(string name, string value, double width, bool editable) => Controls.NumberDrag.Enable(new TextBox
    {
        Name = name,
        Text = value,
        Width = width,
        MinHeight = 26,
        Padding = new Thickness(6, 3),
        VerticalContentAlignment = VerticalAlignment.Center,
        IsEnabled = editable
    }, minimum: 0);

    // A text box commits on Enter or when it loses focus; the page refreshes afterwards.
    private void Commit(TextBox box, Action<string?> commit)
    {
        void Run()
        {
            if (!Editing) return;
            Editing = false;
            commit(box.Text);
            Changed?.Invoke();
        }
        box.GotFocus += (_, _) => Editing = true;
        box.LostFocus += (_, _) => Run();
        box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Run(); e.Handled = true; } };
    }
}
