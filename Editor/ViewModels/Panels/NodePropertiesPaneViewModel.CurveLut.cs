using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #270: the effect's F-Curve table defaults (root only, Advanced; docs/design/vm-speed.md, "F-Curve tables").
public sealed partial class NodePropertiesPaneViewModel
{
    private static readonly IReadOnlyList<int> CurveLutBits = [8, 16, 24];
    public IReadOnlyList<int> CurveLutBitChoices => CurveLutBits;

    public bool RootCurveLutEnabled
    {
        get => _graph.CurveLut.Enabled;
        set
        {
            if (!CanEditRootWarmup || value == _graph.CurveLut.Enabled) return;
            _graph.SetRootCurveLut(_graph.CurveLut with { Enabled = value });
            RaiseCurveLutChanged();
        }
    }

    public bool CanEditRootCurveLutTable => CanEditRootWarmup && _graph.CurveLut.Enabled;

    public string RootCurveLutSamples
    {
        get => _graph.CurveLut.Samples.ToString(CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootCurveLutTable) return;
            if (int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed) &&
                parsed >= FCurveLut.MinSamples && parsed <= FCurveLut.MaxSamples)
                _graph.SetRootCurveLut(_graph.CurveLut with { Samples = parsed });
            else _graph.ReportStatus(LocalizationService.Shared.Get("CurveLut.Effect.InvalidSamples"));
            RaiseCurveLutChanged();
        }
    }

    public int RootCurveLutBits
    {
        get => _graph.CurveLut.Bits;
        set
        {
            if (!CanEditRootCurveLutTable || !FCurveLut.ValidBits(value) || value == _graph.CurveLut.Bits) return;
            _graph.SetRootCurveLut(_graph.CurveLut with { Bits = value });
            RaiseCurveLutChanged();
        }
    }

    private void RaiseCurveLutChanged()
    {
        OnPropertyChanged(nameof(RootCurveLutEnabled));
        OnPropertyChanged(nameof(RootCurveLutSamples));
        OnPropertyChanged(nameof(RootCurveLutBits));
        OnPropertyChanged(nameof(CanEditRootCurveLutTable));
    }
}
