using LiberaFx.Converter.Gpu;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>#356: a curve over an input from 0 to 1. Outside the range the end values hold, or the curve repeats.</summary>
public sealed class UnitCurveData(GpuCurveData curve, bool repeat = false) : IEquatable<UnitCurveData>
{
    public GpuCurveData Curve { get; } = curve;
    public bool Repeat { get; } = repeat;

    public bool Equals(UnitCurveData? other) => other is not null && Repeat == other.Repeat && Curve.Keys.SequenceEqual(other.Curve.Keys);
    public override bool Equals(object? obj) => Equals(obj as UnitCurveData);
    public override int GetHashCode() => Curve.Keys.Aggregate(HashCode.Combine(Repeat), HashCode.Combine);
}

/// <summary>Edits a <see cref="UnitCurveData"/>. <see cref="Committed"/> comes once for each edit; the owner makes the undo step.</summary>
public sealed class UnitCurveViewModel(UnitCurveData value) : ViewModelBase
{
    private UnitCurveData _value = value;

    /// <summary>The curve from outside, for example after undo.</summary>
    public UnitCurveData Value
    {
        get => _value;
        set { if (!_value.Equals(value)) SetProperty(ref _value, value); }
    }

    public event Action<UnitCurveData>? Committed;

    public void SetCurve(GpuCurveData curve) => Edit(new(curve, _value.Repeat));
    public void SetRepeat(bool repeat) => Edit(new(_value.Curve, repeat));

    // The curve editor also reports a click on a key that moved nothing.
    private void Edit(UnitCurveData edited)
    {
        if (_value.Equals(edited)) return;
        Value = edited;
        Committed?.Invoke(edited);
    }
}
