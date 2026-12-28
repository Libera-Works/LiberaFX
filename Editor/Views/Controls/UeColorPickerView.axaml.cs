using LiberaFx.ViewModels.Graph;
using System.Globalization;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using LiberaFx.Models.Graph;

namespace LiberaFx.Views.Controls;

public partial class UeColorPickerView : UserControl
{
    private RgbaColor _color = new(1, 1, 1, 1);
    private RgbaColor _initialColor = new(1, 1, 1, 1);
    private double _hue;
    private double _saturation;
    private double _value = 1;
    private bool _updating;

    public RgbaColor SelectedColor
    {
        get => _color;
        set
        {
            _color = value;
            SyncHsvFromColor();
            RefreshUi();
        }
    }

    public Color SelectedPreviewColor
    {
        get => _color.Preview;
        set => SelectedColor = RgbaColor.FromColor(value);
    }

    public event EventHandler<RgbaColor>? ColorChanged;

    public UeColorPickerView()
    {
        InitializeComponent();

        ColorWheel.HueSaturationChanged += (h, s) =>
        {
            if (_updating) return;
            _hue = h;
            _saturation = s;
            ApplyHsvToColor();
        };

        ValueVerticalBar.ColorAt = t =>
        {
            var (r, g, b) = UeColorWheel.HsvToRgb(_hue, _saturation, t);
            return ToDisplayColor(r, g, b, 1);
        };
        ValueVerticalBar.ValueChanged += t =>
        {
            if (_updating) return;
            _value = t * Math.Max(1.0, _value);
            if (_value <= 1e-6 && t > 0) _value = t;
            else if (_color.Intensity <= 1.0) _value = t;
            ApplyHsvToColor();
        };

        AlphaVerticalBar.ColorAt = t => ToDisplayColor(_color.R, _color.G, _color.B, t);
        AlphaVerticalBar.ValueChanged += t =>
        {
            if (_updating) return;
            _color = _color with { A = Math.Clamp(t, 0, 1) };
            RefreshUi();
            ColorChanged?.Invoke(this, _color);
        };

        RedBar.ColorAt = t => ToDisplayColor(t, _color.G, _color.B, 1);
        RedBar.ValueChanged += t => UpdateChannel(r: t);

        GreenBar.ColorAt = t => ToDisplayColor(_color.R, t, _color.B, 1);
        GreenBar.ValueChanged += t => UpdateChannel(g: t);

        BlueBar.ColorAt = t => ToDisplayColor(_color.R, _color.G, t, 1);
        BlueBar.ValueChanged += t => UpdateChannel(b: t);

        AlphaBar.ColorAt = t => ToDisplayColor(_color.R, _color.G, _color.B, t);
        AlphaBar.ValueChanged += t =>
        {
            if (_updating) return;
            _color = _color with { A = Math.Clamp(t, 0, 1) };
            RefreshUi();
            ColorChanged?.Invoke(this, _color);
        };

        HueBar.ColorAt = t =>
        {
            var (r, g, b) = UeColorWheel.HsvToRgb(t * 360.0, 1.0, 1.0);
            return ToDisplayColor(r, g, b, 1);
        };
        HueBar.ValueChanged += t =>
        {
            if (_updating) return;
            _hue = t * 360.0;
            ApplyHsvToColor();
        };

        SatBar.ColorAt = t =>
        {
            var (r, g, b) = UeColorWheel.HsvToRgb(_hue, t, Math.Clamp(_value, 0, 1) > 0 ? Math.Clamp(_value, 0, 1) : 1.0);
            return ToDisplayColor(r, g, b, 1);
        };
        SatBar.ValueChanged += t =>
        {
            if (_updating) return;
            _saturation = t;
            ApplyHsvToColor();
        };

        ValBar.ColorAt = t =>
        {
            var (r, g, b) = UeColorWheel.HsvToRgb(_hue, _saturation, t);
            return ToDisplayColor(r, g, b, 1);
        };
        ValBar.ValueChanged += t =>
        {
            if (_updating) return;
            _value = t;
            ApplyHsvToColor();
        };

        RefreshUi();
    }

    public void SetInitialColor(RgbaColor color)
    {
        _initialColor = color;
        _color = color;
        OldSwatch.Color = ToDisplayColor(_initialColor.R, _initialColor.G, _initialColor.B, _initialColor.A);
        SyncHsvFromColor();
        RefreshUi();
    }

    private void OnOldSwatchPressed(object? sender, PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        _color = _initialColor;
        SyncHsvFromColor();
        RefreshUi();
        ColorChanged?.Invoke(this, _color);
        e.Handled = true;
    }

    private void OnSrgbChanged(object? sender, RoutedEventArgs e) => RefreshUi();

    private void OnRgbBoxEdited(object? sender, RoutedEventArgs e)
    {
        if (_updating) return;
        if (!TryParse(RedBox.Text, out var r) || r < 0 ||
            !TryParse(GreenBox.Text, out var g) || g < 0 ||
            !TryParse(BlueBox.Text, out var b) || b < 0 ||
            !TryParse(AlphaBox.Text, out var a) || a is < 0 or > 1)
        {
            RefreshUi();
            return;
        }
        _color = new RgbaColor(r, g, b, a);
        SyncHsvFromColor();
        RefreshUi();
        ColorChanged?.Invoke(this, _color);
    }

    private void OnHsvBoxEdited(object? sender, RoutedEventArgs e)
    {
        if (_updating) return;
        if (!TryParse(HueBox.Text, out var h) ||
            !TryParse(SatBox.Text, out var s) ||
            !TryParse(ValBox.Text, out var v) || v < 0)
        {
            RefreshUi();
            return;
        }
        _hue = ((h % 360) + 360) % 360;
        _saturation = Math.Clamp(s, 0, 1);
        _value = v;
        ApplyHsvToColor();
    }

    private void OnHexBoxEdited(object? sender, RoutedEventArgs e)
    {
        if (_updating) return;
        var text = (HexBox.Text ?? string.Empty).Trim().TrimStart('#');
        if (text.Length == 6) text += "FF";
        if (text.Length != 8 || !uint.TryParse(text, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out var rgba))
        {
            RefreshUi();
            return;
        }
        var r = ((rgba >> 24) & 0xFF) / 255.0;
        var g = ((rgba >> 16) & 0xFF) / 255.0;
        var b = ((rgba >> 8) & 0xFF) / 255.0;
        var a = (rgba & 0xFF) / 255.0;
        _color = new RgbaColor(r, g, b, a);
        SyncHsvFromColor();
        RefreshUi();
        ColorChanged?.Invoke(this, _color);
    }

    private void UpdateChannel(double? r = null, double? g = null, double? b = null)
    {
        if (_updating) return;
        _color = new RgbaColor(r ?? _color.R, g ?? _color.G, b ?? _color.B, _color.A);
        SyncHsvFromColor();
        RefreshUi();
        ColorChanged?.Invoke(this, _color);
    }

    private void ApplyHsvToColor()
    {
        var (r, g, b) = UeColorWheel.HsvToRgb(_hue, _saturation, _value);
        _color = new RgbaColor(r, g, b, _color.A);
        RefreshUi();
        ColorChanged?.Invoke(this, _color);
    }

    private void SyncHsvFromColor()
    {
        var (h, s, v) = UeColorWheel.RgbToHsv(_color.R, _color.G, _color.B, _hue, _saturation);
        _hue = h;
        _saturation = s;
        _value = v;
    }

    private Color ToDisplayColor(double r, double g, double b, double a)
    {
        var intensity = Math.Max(1.0, Math.Max(r, Math.Max(g, b)));
        var nr = Math.Clamp(r / intensity, 0, 1);
        var ng = Math.Clamp(g / intensity, 0, 1);
        var nb = Math.Clamp(b / intensity, 0, 1);
        if (SrgbCheckBox?.IsChecked == false)
        {
            nr = LinearToSrgb(nr);
            ng = LinearToSrgb(ng);
            nb = LinearToSrgb(nb);
        }
        return Color.FromArgb(
            (byte)Math.Round(Math.Clamp(a, 0, 1) * 255),
            (byte)Math.Round(nr * 255),
            (byte)Math.Round(ng * 255),
            (byte)Math.Round(nb * 255));
    }

    private static double LinearToSrgb(double c) =>
        c <= 0.0031308 ? 12.92 * c : 1.055 * Math.Pow(c, 1.0 / 2.4) - 0.055;

    private static bool TryParse(string? text, out double value) =>
        double.TryParse(text, NumberStyles.Float, CultureInfo.CurrentCulture, out value) && double.IsFinite(value);

    private void RefreshUi()
    {
        _updating = true;
        ColorWheel.Hue = _hue;
        ColorWheel.Saturation = _saturation;

        var clampedV = Math.Clamp(_value, 0, 1);
        ValueVerticalBar.NormalizedValue = clampedV;
        AlphaVerticalBar.NormalizedValue = _color.A;
        ValueVerticalBar.InvalidateVisual();
        AlphaVerticalBar.InvalidateVisual();

        RedBar.NormalizedValue = Math.Clamp(_color.R, 0, 1);
        GreenBar.NormalizedValue = Math.Clamp(_color.G, 0, 1);
        BlueBar.NormalizedValue = Math.Clamp(_color.B, 0, 1);
        AlphaBar.NormalizedValue = _color.A;
        RedBar.InvalidateVisual();
        GreenBar.InvalidateVisual();
        BlueBar.InvalidateVisual();
        AlphaBar.InvalidateVisual();

        HueBar.NormalizedValue = _hue / 360.0;
        SatBar.NormalizedValue = _saturation;
        ValBar.NormalizedValue = clampedV;
        HueBar.InvalidateVisual();
        SatBar.InvalidateVisual();
        ValBar.InvalidateVisual();

        OldSwatch.Color = ToDisplayColor(_initialColor.R, _initialColor.G, _initialColor.B, _initialColor.A);
        NewSwatch.Color = ToDisplayColor(_color.R, _color.G, _color.B, _color.A);

        RedBox.Text = Format(_color.R);
        GreenBox.Text = Format(_color.G);
        BlueBox.Text = Format(_color.B);
        AlphaBox.Text = Format(_color.A);
        HueBox.Text = Format(_hue);
        SatBox.Text = Format(_saturation);
        ValBox.Text = Format(_value);

        var p = _color.Preview;
        HexBox.Text = $"{p.R:X2}{p.G:X2}{p.B:X2}{p.A:X2}";
        _updating = false;
    }

    private static string Format(double value) =>
        NumberText.Show(value, 4, CultureInfo.CurrentCulture);
}
