using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Target Renderers (#391, docs/design/target-renderers.md §3): the renderers the game can run with, one checkbox
// each below its engine. The choice is in the project settings file.
public partial class SettingsWindow
{
    /// <summary>Opens the page with this name (MainViewModel.OpenSettings).</summary>
    internal void SelectPage(string? name)
    {
        if (name is not null && this.FindControl<TabItem>(name) is { } page) SettingsTabs.SelectedItem = page;
    }

    private void LoadTargetRenderers(TeamProfile profile)
    {
        var text = LocalizationService.Shared;
        TargetRenderersProject.Text = text.Get("TargetRenderers.Settings.Project", profile.Name);
        var choices = TargetRenderers.Choices(profile.Settings.EffectiveTargetRenderers);
        TargetRenderersNone.IsVisible = choices.All(choice => !choice.Used);
        TargetRendererRows.Children.Clear();
        foreach (var engine in choices.GroupBy(choice => choice.Engine))
        {
            var rows = new StackPanel { Spacing = 4 };
            var title = new TextBlock { Text = engine.Key?.DisplayName ?? text.Get("TargetRenderers.Settings.NotInstalled") };
            title.Classes.Add("editor-heading");
            rows.Children.Add(title);
            if (engine.Key is null) rows.Children.Add(Note(text.Get("TargetRenderers.Settings.NotInstalledHelp"), 0));
            foreach (var choice in engine) AddTargetRenderer(rows, choice);
            var card = new Border { Padding = new Avalonia.Thickness(8), Child = rows };
            card.Classes.Add("editor-card");
            TargetRendererRows.Children.Add(card);
        }
    }

    private static TextBlock Note(string value, double indent)
    {
        var note = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap, Margin = new Avalonia.Thickness(indent, 0, 0, 0) };
        note.Classes.Add("editor-label");
        return note;
    }

    private void AddTargetRenderer(StackPanel rows, TargetRendererChoice choice)
    {
        var text = LocalizationService.Shared;
        var used = new CheckBox { Content = choice.Renderer?.Name ?? choice.Id, IsChecked = choice.Used, Tag = choice.Id };
        AutomationProperties.SetName(used, choice.Name);
        used.Click += (_, _) => UseTargetRenderer(choice.Id, used.IsChecked == true);
        var line = new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 12, Children = { used } };
        if (choice is { Used: true, Renderer: { } renderer })
        {
            var levels = Enumerable.Range(LiberaFeatureLevels.Minimal, LiberaFeatureLevels.Full).ToArray();
            var level = new ComboBox
            {
                Tag = choice.Id, Width = 270,
                ItemsSource = levels.Select(item => text.Get("TargetRenderers.FeatureLevel" + item) +
                    (item == renderer.LiberaFeatureLevel ? " " + text.Get("TargetRenderers.Settings.DefaultLevel") : "")).ToArray(),
                SelectedIndex = Array.IndexOf(levels, choice.LiberaFeatureLevel)
            };
            AutomationProperties.SetName(level, text.Get("TargetRenderers.Settings.LevelOf", choice.Name));
            ToolTip.SetTip(level, text.Get("TargetRenderers.Settings.LevelTip"));
            level.SelectionChanged += (_, _) =>
            {
                if (level.SelectedIndex >= 0 && level.IsAttachedToVisualTree())
                    ChangeTargetRenderers(list => TargetRenderers.WithFeatureLevel(list, choice.Id, levels[level.SelectedIndex]), choice.Id, box => box is ComboBox);
            };
            line.Children.Add(level);
        }
        rows.Children.Add(line);
        if (choice.NotChecked is { Count: > 0 } open)
        {
            var names = string.Join(", ", open.Select(feature => text.Get(feature.NameKey)));
            var note = Note(text.Get("TargetRenderers.Settings.NotChecked", open.Count, EngineFeatures.All.Count), 28);
            ToolTip.SetTip(note, names);
            rows.Children.Add(note);
        }
        if (choice.Renderer?.Note is { } hint) rows.Children.Add(Note(text.GetOrDefault(hint, hint), 28));
    }

    private void UseTargetRenderer(string id, bool used) =>
        ChangeTargetRenderers(list => TargetRenderers.With(list, list.Select(entry => entry.Id).Where(item => item != id).Concat(used ? [id] : [])),
            id, box => box is CheckBox);

    private void ChangeTargetRenderers(Func<IReadOnlyList<TargetRenderer>, IReadOnlyList<TargetRenderer>> change, string id, Func<Control, bool> changed)
    {
        if (DataContext is not MainViewModel model) return;
        // Saved or not, the boxes show what the project uses now.
        model.TeamProfiles.SaveTargetRenderers(model.TeamProfiles.Active.Id, change);
        LoadTargetRenderers(model.TeamProfiles.Active);
        // The rows are new; the keyboard stays where it was.
        TargetRendererRows.GetLogicalDescendants().OfType<Control>().FirstOrDefault(box => Equals(box.Tag, id) && changed(box))?.Focus();
    }
}
