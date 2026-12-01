using System.Globalization;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

public sealed class CpuRibbonWidthKeyViewModel
{
    private readonly FCurveKey _key;
    private readonly Action<FCurveKey, bool> _change;
    private readonly Action _invalid;

    internal CpuRibbonWidthKeyViewModel(FCurveKey key, bool editable, bool canDelete,
        Action<FCurveKey, bool> change, Action invalid)
    {
        _key = key;
        _change = change;
        _invalid = invalid;
        IsEditable = editable;
        DeleteCommand = new RelayCommand(() => _change(_key, true), () => editable && canDelete);
        InterpolationCommand = new RelayCommand(() => _change(_key with
        {
            Interpolation = _key.Interpolation switch
            {
                CurveInterpolation.Constant => CurveInterpolation.Linear,
                CurveInterpolation.Linear => CurveInterpolation.Cubic,
                _ => CurveInterpolation.Constant
            }
        }, false), () => editable);
    }

    public bool IsEditable { get; }
    public string Distance
    {
        get => _key.TimeSeconds.ToString("G17", CultureInfo.InvariantCulture);
        set { if (TryNumber(value, out var number)) _change(_key with { TimeSeconds = number }, false); else _invalid(); }
    }
    public string Value
    {
        get => _key.Value.ToString("G17", CultureInfo.InvariantCulture);
        set { if (TryNumber(value, out var number)) _change(_key with { Value = number }, false); else _invalid(); }
    }
    public string Interpolation => LocalizationService.Shared.Get(_key.Interpolation switch
    {
        CurveInterpolation.Constant => "Cpu.RibbonWidth.Constant",
        CurveInterpolation.Linear => "Cpu.RibbonWidth.Linear",
        _ => "Cpu.RibbonWidth.Cubic"
    });
    public IRelayCommand DeleteCommand { get; }
    public IRelayCommand InterpolationCommand { get; }

    private static bool TryNumber(string text, out double value) =>
        double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out value) && double.IsFinite(value);
}
