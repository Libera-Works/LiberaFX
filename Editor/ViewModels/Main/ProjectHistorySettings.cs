using System.Globalization;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Main;

/// <summary>#417: what the active project says about saved undo history, in its settings file. It goes before the person's choice.</summary>
public sealed class ProjectHistorySettings : ObservableObject
{
    private readonly TeamProfilesService _profiles;
    private int _last = 200;

    public ProjectHistorySettings(TeamProfilesService profiles)
    {
        _profiles = profiles;
        profiles.Changed += (_, _) => Refresh();
        Refresh();
    }

    /// <summary>0 each person decides, 1 save all, 2 the last entries, 3 do not save.</summary>
    public int Choice
    {
        get => _profiles.Active.Settings.UndoHistory?.Save switch { "all" => 1, "last" => 2, "none" => 3, _ => 0 };
        set
        {
            if (value < 0 || value == Choice) return; // -1 while the list is being filled
            Save(value switch { 1 => new("all"), 2 => new("last", _last), 3 => new("none"), _ => null });
        }
    }

    public string EntriesText
    {
        get => _last.ToString(CultureInfo.CurrentCulture);
        set
        {
            if (value == EntriesText) return;
            if (UndoHistorySettingsService.TryReadCount(value, out var count)) Save(new("last", _last = count));
            else { Status = LocalizationService.Shared.Get("History.InvalidLimit"); OnPropertyChanged(nameof(Status)); }
        }
    }

    public bool IsLast => Choice == 2;
    /// <summary>The person's own choice counts.</summary>
    public bool IsPersonal => Choice == 0;
    public string Status { get; private set; } = "";

    private void Save(SavedUndoHistory? choice)
    {
        Status = _profiles.SaveUndoHistory(_profiles.Active.Id, choice) ? "" : _profiles.Status;
        Refresh();
    }

    private void Refresh()
    {
        if (_profiles.Active.Settings.UndoHistory?.Entries is { } entries) _last = entries;
        OnPropertyChanged(nameof(Choice));
        OnPropertyChanged(nameof(EntriesText));
        OnPropertyChanged(nameof(IsLast));
        OnPropertyChanged(nameof(IsPersonal));
        OnPropertyChanged(nameof(Status));
    }
}
