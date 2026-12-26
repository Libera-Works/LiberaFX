using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #147: the effect's fixed-step simulation (root only; docs/design/time-determinism.md, "Fixed step").
public sealed partial class NodePropertiesPaneViewModel
{
    // Index 0 = Off, then FixedStepSettings.Rates in order.
    public IReadOnlyList<string> FixedStepRateOptions =>
        [LocalizationService.Shared.Get("FixedStep.Off"), .. FixedStepSettings.Rates.Select(rate => $"{rate} Hz")];

    public int RootFixedStepRateIndex
    {
        get => _graph.FixedStepRate == FixedStepSettings.Off ? 0 : FixedStepSettings.Rates.ToList().IndexOf(_graph.FixedStepRate) + 1;
        set
        {
            if (!CanEditRootWarmup || value < 0 || value > FixedStepSettings.Rates.Count) return;
            var rate = value == 0 ? FixedStepSettings.Off : FixedStepSettings.Rates[value - 1];
            try { _graph.SetRootFixedStep(rate, _graph.FixedStepMaxSteps); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            RaiseFixedStepChanged();
        }
    }

    public bool CanEditRootFixedStepMaxSteps => CanEditRootWarmup && _graph.FixedStepRate != FixedStepSettings.Off;

    public string RootFixedStepMaxSteps
    {
        get => _graph.FixedStepMaxSteps.ToString(CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootFixedStepMaxSteps) return;
            if (!int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed))
                _graph.ReportStatus(LocalizationService.Shared.Get("FixedStep.MaxStepsInvalid"));
            else
            {
                try { _graph.SetRootFixedStep(_graph.FixedStepRate, parsed); }
                catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            }
            RaiseFixedStepChanged();
        }
    }

    // The texts of the effect's own settings in a new language.
    private void RefreshRootTexts()
    {
        OnPropertyChanged(nameof(FixedStepRateOptions));
        RaiseRootLifecycleChanged();
    }

    private void RaiseFixedStepChanged()
    {
        OnPropertyChanged(nameof(RootFixedStepRateIndex));
        OnPropertyChanged(nameof(RootFixedStepMaxSteps));
        OnPropertyChanged(nameof(CanEditRootFixedStepMaxSteps));
    }
}
