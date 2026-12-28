using LiberaFx.ViewModels.Graph;
using System.Globalization;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Quality and LOD (#146/#185, docs/design/quality-lod.md §3.1, §3.2.1): the active project's five tier slots
// (name, used, default) and its LOD presets (name, distances). Save validates everything and writes the project
// settings file (TeamProfilesService.SaveQualityLevels); #233 also the budget group names (SaveBudgetGroups).
public partial class SettingsWindow
{
    private readonly List<(TextBox Name, CheckBox Used, RadioButton Default)> _qualityTierRows = [];
    private readonly List<(Guid Id, TextBox Name, TextBox Bands, Control View)> _lodPresetRows = [];

    private void LoadQualityLevels(TeamProfile profile)
    {
        var text = LocalizationService.Shared;
        QualityLevelsProject.Text = text.Get("QualityLod.Settings.Project", profile.Name);
        _qualityTierRows.Clear();
        QualityTierRows.Children.Clear();
        var tiers = profile.Settings.EffectiveQualityTiers;
        for (var index = 0; index < tiers.Count; index++)
        {
            var name = new TextBox { Name = "QualityTierName" + index, Text = tiers[index].Name, Width = 160 };
            var used = new CheckBox { Name = "QualityTierUsed" + index, IsChecked = tiers[index].Used };
            var isDefault = new RadioButton
            {
                Name = "QualityTierDefault" + index, GroupName = "QualityDefaultTier",
                IsChecked = index == profile.Settings.EffectiveDefaultQualityTier
            };
            Localize(used, ContentProperty, "QualityLod.Settings.Used");
            Localize(isDefault, ContentProperty, "QualityLod.Settings.Default");
            var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
            row.Children.Add(new TextBlock { Text = index.ToString(CultureInfo.InvariantCulture), Width = 16, VerticalAlignment = VerticalAlignment.Center });
            row.Children.Add(name);
            row.Children.Add(used);
            row.Children.Add(isDefault);
            _qualityTierRows.Add((name, used, isDefault));
            QualityTierRows.Children.Add(row);
        }
        // #249: the project's LOD transition window (effects without their own use it).
        ProjectLodTransition.Text = NumberText.Show(profile.Settings.EffectiveLodTransition, 2, CultureInfo.InvariantCulture);
        _lodPresetRows.Clear();
        LodPresetRows.Children.Clear();
        foreach (var preset in profile.Settings.EffectiveLodPresets) AddLodPresetRow(preset);
        BudgetGroupsBox.Text = string.Join(", ", profile.Settings.EffectiveBudgetGroups); // #233
    }

    // Follows a change of the language while the window is open, with what is typed left alone.
    private static void Localize(Control control, Avalonia.AvaloniaProperty property, string key) =>
        control.Bind(property, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("Text." + key));

    private void AddLodPresetRow(LodPreset preset)
    {
        var name = new TextBox { Text = preset.Name, Width = 160 };
        var bands = new TextBox
        {
            Text = string.Join(", ", preset.Bands.Select(band => NumberText.Show(band, 3, CultureInfo.InvariantCulture))),
            Width = 220
        };
        Localize(name, TextBox.PlaceholderTextProperty, "QualityLod.Settings.PresetName");
        Localize(bands, TextBox.PlaceholderTextProperty, "QualityLod.Settings.PresetBands");
        var remove = new Button();
        Localize(remove, ContentProperty, "QualityLod.Settings.Remove");
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { name, bands, remove } };
        var entry = (preset.Id, name, bands, (Control)row);
        remove.Click += (_, _) =>
        {
            _lodPresetRows.Remove(entry);
            LodPresetRows.Children.Remove(row);
        };
        _lodPresetRows.Add(entry);
        LodPresetRows.Children.Add(row);
    }

    private void OnAddLodPresetClick(object? sender, RoutedEventArgs e)
    {
        var names = _lodPresetRows.Select(row => row.Name.Text?.Trim() ?? "").ToHashSet(StringComparer.OrdinalIgnoreCase);
        var name = "LOD";
        for (var suffix = 2; names.Contains(name); ++suffix) name = "LOD" + suffix;
        AddLodPresetRow(new LodPreset(Guid.NewGuid(), name, [20, 60]));
    }

    private void OnSaveQualityLevelsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        var tiers = _qualityTierRows.Select(row => new QualityTierSlot(row.Name.Text?.Trim() ?? "", row.Used.IsChecked == true)).ToArray();
        var defaultTier = Math.Max(0, _qualityTierRows.FindIndex(row => row.Default.IsChecked == true));
        // A distance that does not parse reaches the validation as NaN, which the status names.
        var presets = _lodPresetRows.Select(row => new LodPreset(row.Id, row.Name.Text?.Trim() ?? "",
            (row.Bands.Text ?? "").Split([',', ' ', ';'], StringSplitOptions.RemoveEmptyEntries)
                .Select(part => double.TryParse(part, NumberStyles.Float, CultureInfo.InvariantCulture, out var value) ? value : double.NaN).ToArray())).ToArray();
        // A window that does not parse reaches the validation as NaN, which the status names.
        double? transition = string.IsNullOrWhiteSpace(ProjectLodTransition.Text) ? null
            : double.TryParse(ProjectLodTransition.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var seconds) ? seconds : double.NaN;
        var groups = (BudgetGroupsBox.Text ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (model.TeamProfiles.SaveQualityLevels(model.TeamProfiles.Active.Id, tiers, defaultTier, presets, transition) &&
            model.TeamProfiles.SaveBudgetGroups(model.TeamProfiles.Active.Id, groups))
            LoadQualityLevels(model.TeamProfiles.Active);
    }
}
