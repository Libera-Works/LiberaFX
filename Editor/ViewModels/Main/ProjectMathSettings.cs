using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Main;

/// <summary>#361: the formula that Sin, Pow and the like use in the active project (its settings file), a list in the settings.</summary>
public sealed class ProjectMathSettings : ObservableObject
{
    private readonly TeamProfilesService _profiles;

    public ProjectMathSettings(TeamProfilesService profiles)
    {
        _profiles = profiles;
        profiles.Changed += (_, _) => OnPropertyChanged(nameof(Choice));
    }

    /// <summary>0 fast, 1 exact.</summary>
    public int Choice
    {
        get => _profiles.Active.Settings.EffectiveMathPrecision == MathPrecision.Exact ? 1 : 0;
        set
        {
            if (value < 0 || value == Choice) return; // -1 while the list is being filled
            _profiles.SaveMathPrecision(_profiles.Active.Id, value == 1 ? MathPrecision.Exact : MathPrecision.Fast);
            OnPropertyChanged(nameof(Choice)); // the file may not be writable
        }
    }
}
