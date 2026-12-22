using Avalonia.Controls;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Views.Procedural;

/// <summary>
/// The control of an image node whose values are more than numbers: the colour ramp of Color Ramp, the curve of Curve. Cards
/// and the Inspector of Nodes both use it. Each finished edit calls the owner once, which makes one undo step of it.
/// </summary>
public sealed class PictureNodeEditor : ContentControl
{
    private readonly ColorRampViewModel? _ramp;
    private readonly UnitCurveViewModel? _curve;

    public static bool Has(uint kind) => kind is ProceduralResourceSchema.ColorRampKind or ProceduralResourceSchema.CurveKind;

    public PictureNodeEditor(ProceduralPixelOperation op, Action<Func<ProceduralPixelOperation, ProceduralPixelOperation>> edit)
    {
        HorizontalContentAlignment = HorizontalAlignment.Stretch;
        if (op.Kind == ProceduralResourceSchema.ColorRampKind)
        {
            // The first and the last key are values of the node, so two keys always stay.
            _ramp = new(Ramp(op), minimumKeys: 2);
            _ramp.Committed += ramp => edit(now => PictureColorRamp.Write(now, ramp.Keys.Select(Key), Mode(ramp.Interpolation)));
            Content = new ColorRampView(_ramp);
        }
        else
        {
            _curve = new(Curve(op));
            _curve.Committed += curve => edit(now => now with { Curve = curve.Curve, Mode = curve.Repeat ? 1 : 0 });
            Content = new UnitCurveView(_curve);
        }
    }

    protected override Type StyleKeyOverride => typeof(ContentControl);

    /// <summary>The selected key of a ramp; an owner that builds the control again keeps it.</summary>
    public int SelectedKey
    {
        get => _ramp?.SelectedIndex ?? 0;
        set { if (_ramp is not null) _ramp.SelectedIndex = value; }
    }

    /// <summary>The node after a change from outside, such as undo.</summary>
    public void Show(ProceduralPixelOperation op)
    {
        if (_ramp is not null) _ramp.Value = Ramp(op);
        if (_curve is not null) _curve.Value = Curve(op);
    }

    // The node's list starts with Smooth, its usual look; the control's starts with Linear.
    private static int Mode(ColorRampInterpolation interpolation) => interpolation switch { ColorRampInterpolation.Smooth => 0, ColorRampInterpolation.Linear => 1, _ => 2 };

    internal static ColorRampData Ramp(ProceduralPixelOperation op) => new(
        PictureColorRamp.Read(op).Select(key => new ColorRampKey(Number(key.Position), new(Number(key.Red), Number(key.Green), Number(key.Blue), Number(key.Alpha)))),
        op.Mode switch { 0 => ColorRampInterpolation.Smooth, 1 => ColorRampInterpolation.Linear, _ => ColorRampInterpolation.Step });

    private static UnitCurveData Curve(ProceduralPixelOperation op) => new(op.Curve!, op.Mode == 1);

    private static PictureColorKey Key(ColorRampKey key) => new((float)key.Position, (float)key.Color.R, (float)key.Color.G, (float)key.Color.B, (float)key.Color.A);

    // 0.3f is 0.3 for the user, not 0.30000001192.
    private static double Number(float value) => (double)(decimal)value;
}
