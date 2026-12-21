using System.Globalization;
using Avalonia.Interactivity;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Material Parameters (#300, docs/design/shared-materials.md §4, §7): the values engine materials read per
// particle. The project's list only grows (add, retire): an entry's place is its number.
public partial class SettingsWindow
{
    private void LoadMaterialParameters(TeamProfile profile)
    {
        var list = profile.Settings.EffectiveMaterialParameters;
        MaterialParametersProject.Text = LocalizationService.Shared.Get("MaterialParameters.Settings.Project", profile.Name);
        ShowMaterialParameterRows(list);
        MaterialParameterOwner.Text = list.Owner;
        MaterialParameterOwner.IsEnabled = list.Parameters.Count == 0;
        AddMaterialParameterButton.IsEnabled = list.Parameters.Count < MaterialParameterList.Maximum;
    }

    private void ShowMaterialParameterRows(MaterialParameterList list) =>
        MaterialParameterRows.Child = new MaterialParametersView(list, retire: name => SaveMaterialParameters(list => list.Retire(name)));

    private void OnAddMaterialParameterClick(object? sender, RoutedEventArgs e)
    {
        var saved = SaveMaterialParameters(list =>
        {
            var defaults = Split(MaterialParameterDefault.Text).Select(item =>
                float.TryParse(item, NumberStyles.Float, CultureInfo.InvariantCulture, out var value) ? value : float.NaN).ToArray();
            return (list with { Owner = MaterialParameterOwner.Text?.Trim() ?? "" }).Append(new MaterialParameter(
                MaterialParameterName.Text?.Trim() ?? "", MaterialParameterMeaning.Text?.Trim() ?? "",
                Split(MaterialParameterLanes.Text) is { Length: > 0 } lanes ? lanes : null, defaults.Length > 0 ? defaults : null));
        });
        if (saved) MaterialParameterName.Text = MaterialParameterMeaning.Text = MaterialParameterLanes.Text = MaterialParameterDefault.Text = "";
    }

    private static string[] Split(string? text) =>
        string.IsNullOrWhiteSpace(text) ? [] : text.Split(',', StringSplitOptions.TrimEntries);

    private bool SaveMaterialParameters(Func<MaterialParameterList, MaterialParameterList> change)
    {
        if (DataContext is not MainViewModel model) return false;
        MaterialParameterError.Text = "";
        try
        {
            var profiles = model.TeamProfiles;
            if (!profiles.SaveMaterialParameters(profiles.Active.Id, change(profiles.Active.Settings.EffectiveMaterialParameters))) return false;
            LoadMaterialParameters(profiles.Active);
            return true;
        }
        catch (InvalidDataException ex)
        {
            MaterialParameterError.Text = ex.Message;
            return false;
        }
    }
}
