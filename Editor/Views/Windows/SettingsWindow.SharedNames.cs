using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Shared Names (#367, docs/design/shared-point-sets.md §5a): the project's shared Point Set names with
// their attributes, and a way to add a name. Renaming, groups and removing are in the MCP tool.
public partial class SettingsWindow
{
    private static string Shared(string key, params object[] values) => LocalizationService.Shared.Get("PointSet.SharedNames." + key, values);

    private void LoadSharedNames(TeamProfile profile)
    {
        SharedNamesProject.Text = Shared("Project", profile.Name);
        SharedNameRows.Children.Clear();
        var names = profile.EffectiveSharedPointNames;
        SharedNamesNone.IsVisible = names.Count == 0;
        foreach (var name in names)
        {
            SharedNameRows.Children.Add(new TextBlock { Text = name.Name + (name.IsGroup ? " " + Shared("Group") : ""), Classes = { "editor-title" } });
            if (name.Attributes.Count == 0) SharedNameRows.Children.Add(new TextBlock { Text = Shared("NoAttributes"), Classes = { "editor-label" } });
            else SharedNameRows.Children.Add(new TextBlock { Text = SharedPointNames.AttributeText(name.Attributes), TextWrapping = TextWrapping.Wrap });
        }
    }

    private void OnAddSharedNameClick(object? sender, RoutedEventArgs e)
    {
        if (SaveSharedNames(names => [.. names,
                new SharedPointName(Guid.NewGuid(), SharedNameName.Text?.Trim() ?? "", SharedPointNames.ParseAttributes(SharedNameAttributes.Text))]))
            SharedNameName.Text = SharedNameAttributes.Text = "";
    }

    private bool SaveSharedNames(Func<IReadOnlyList<SharedPointName>, IReadOnlyList<SharedPointName>> change)
    {
        if (DataContext is not MainViewModel model) return false;
        SharedNameError.Text = "";
        try
        {
            var profiles = model.TeamProfiles;
            var names = change(profiles.Active.EffectiveSharedPointNames);
            SharedPointNames.Validate(names);
            if (!profiles.SaveSharedPointNames(profiles.Active.Id, names)) return false;
            LoadSharedNames(profiles.Active);
            foreach (var document in model.Documents) document.Workspace.RefreshTypeDiagnostics();
            return true;
        }
        catch (InvalidDataException ex)
        {
            SharedNameError.Text = ex.Message;
            return false;
        }
    }
}
