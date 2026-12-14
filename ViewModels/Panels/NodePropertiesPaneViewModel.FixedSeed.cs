using System.Globalization;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #213: the effect's Fixed Seed (root only; docs/design/shared-random.md, "Instance seeds").
public sealed partial class NodePropertiesPaneViewModel
{
    public bool RootFixedSeedEnabled
    {
        get => _graph.FixedSeed is not null;
        set
        {
            if (!CanEditRootWarmup || value == (_graph.FixedSeed is not null)) return;
            _graph.SetRootFixedSeed(value ? 0u : null);
            RaiseFixedSeedChanged();
        }
    }

    public bool CanEditRootFixedSeedValue => CanEditRootWarmup && _graph.FixedSeed is not null;

    public string RootFixedSeedValue
    {
        get => (_graph.FixedSeed ?? 0).ToString(CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootFixedSeedValue) return;
            if (uint.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed)) _graph.SetRootFixedSeed(parsed);
            else _graph.ReportStatus(LocalizationService.Shared.Get("FixedSeed.Invalid"));
            RaiseFixedSeedChanged();
        }
    }

    private void RaiseFixedSeedChanged()
    {
        OnPropertyChanged(nameof(RootFixedSeedEnabled));
        OnPropertyChanged(nameof(RootFixedSeedValue));
        OnPropertyChanged(nameof(CanEditRootFixedSeedValue));
    }
}
