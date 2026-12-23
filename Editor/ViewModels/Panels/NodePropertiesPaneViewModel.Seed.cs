using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #416: the effect's Use Seed (root only; docs/design/game-seed.md §3).
public sealed partial class NodePropertiesPaneViewModel
{
    public bool RootUseSeed
    {
        get => _graph.Seed.Source == SeedSource.Fixed;
        set
        {
            if (!CanEditRootWarmup || value == RootUseSeed) return;
            _graph.SetRootSeed(new(value ? SeedSource.Fixed : SeedSource.Shared));
            RaiseSeedChanged();
        }
    }

    public bool RootSeedIsRandom => !RootUseSeed;

    public string RootSeedNumber
    {
        get => _graph.Seed.Number.ToString(CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootWarmup || !RootUseSeed) return;
            if (uint.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed)) _graph.SetRootSeed(new(SeedSource.Fixed, parsed));
            else _graph.ReportStatus(LocalizationService.Shared.Get("Seed.Invalid"));
            RaiseSeedChanged();
        }
    }

    public IReadOnlyList<string> RootSeedSourceOptions =>
        [LocalizationService.Shared.Get("Seed.Shared"), LocalizationService.Shared.Get("Seed.TrulyRandom")];

    /// <summary>0 Shared, 1 Truly Random; -1 while Use Seed is on.</summary>
    public int RootSeedSourceIndex
    {
        get => (int)_graph.Seed.Source - 1;
        set
        {
            if (!CanEditRootWarmup || RootUseSeed || value is not (0 or 1)) return;
            _graph.SetRootSeed(new((SeedSource)(value + 1)));
            RaiseSeedChanged();
        }
    }

    private void RaiseSeedChanged()
    {
        OnPropertyChanged(nameof(RootUseSeed));
        OnPropertyChanged(nameof(RootSeedIsRandom));
        OnPropertyChanged(nameof(RootSeedNumber));
        OnPropertyChanged(nameof(RootSeedSourceIndex));
    }
}
