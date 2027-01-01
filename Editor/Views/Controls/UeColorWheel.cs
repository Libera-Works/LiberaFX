using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Media.Immutable;
using Avalonia.Platform;
using LiberaFx.Models.Graph;

namespace LiberaFx.Views.Controls;

/// <summary>Circular Hue/Saturation color wheel matching Unreal Engine's Color Picker.</summary>
public sealed class UeColorWheel : Control
{
    private WriteableBitmap? _wheelBitmap;
    private int _bitmapSize;
    private double _hue;
    private double _saturation;
    private bool _dragging;

    public double Hue
    {
        get => _hue;
        set { _hue = ((value % 360) + 360) % 360; InvalidateVisual(); }
    }

    public double Saturation
    {
        get => _saturation;
        set { _saturation = Math.Clamp(value, 0, 1); InvalidateVisual(); }
    }

    public event Action<double, double>? HueSaturationChanged;

    public UeColorWheel()
    {
        ClipToBounds = false;
        Cursor = new Cursor(StandardCursorType.Cross);
    }

    private void EnsureWheelBitmap(int size)
    {
        if (_wheelBitmap is not null && _bitmapSize == size) return;
        _wheelBitmap?.Dispose();
        _bitmapSize = size;
        _wheelBitmap = new WriteableBitmap(new PixelSize(size, size), new Vector(96, 96),
            PixelFormat.Bgra8888, AlphaFormat.Premul);
        using var fb = _wheelBitmap.Lock();
        var pixels = new byte[size * size * 4];
        var center = (size - 1) * 0.5;
        var radius = size * 0.5 - 1.5;
        for (var y = 0; y < size; y++)
        {
            for (var x = 0; x < size; x++)
            {
                var dx = x - center;
                var dy = y - center;
                var dist = Math.Sqrt(dx * dx + dy * dy);
                var offset = (y * size + x) * 4;
                if (dist > radius + 1.0)
                {
                    pixels[offset] = 0;
                    pixels[offset + 1] = 0;
                    pixels[offset + 2] = 0;
                    pixels[offset + 3] = 0;
                    continue;
                }
                var alpha = dist <= radius ? 1.0 : Math.Clamp(1.0 - (dist - radius), 0, 1);
                var sat = Math.Clamp(dist / radius, 0, 1);
                // UE wheel: red on the right-ish / standard angle atan2(-dy, dx) or atan2(dy, dx)
                var angleDeg = Math.Atan2(dy, dx) * (180.0 / Math.PI);
                if (angleDeg < 0) angleDeg += 360.0;
                var (r, g, b) = HsvToRgb(angleDeg, sat, 1.0);
                var aByte = (byte)Math.Round(alpha * 255);
                (r, g, b) = (RgbaColor.ToScreen(r), RgbaColor.ToScreen(g), RgbaColor.ToScreen(b));
                pixels[offset] = (byte)Math.Round(b * 255 * alpha);
                pixels[offset + 1] = (byte)Math.Round(g * 255 * alpha);
                pixels[offset + 2] = (byte)Math.Round(r * 255 * alpha);
                pixels[offset + 3] = aByte;
            }
        }
        Marshal.Copy(pixels, 0, fb.Address, pixels.Length);
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        var side = Math.Min(Bounds.Width, Bounds.Height);
        if (side < 8) return;
        var size = Math.Clamp((int)Math.Ceiling(side), 32, 512);
        EnsureWheelBitmap(size);
        var ox = (Bounds.Width - side) * 0.5;
        var oy = (Bounds.Height - side) * 0.5;
        var dest = new Rect(ox, oy, side, side);
        if (_wheelBitmap is not null)
        {
            context.DrawImage(_wheelBitmap, new Rect(0, 0, size, size), dest);
        }

        // Subtle outer border
        var radius = side * 0.5 - 1.5;
        var cx = Bounds.Width * 0.5;
        var cy = Bounds.Height * 0.5;
        context.DrawEllipse(null, new Pen(new ImmutableSolidColorBrush(Color.FromRgb(45, 48, 58)), 1),
            new Point(cx, cy), radius, radius);

        // Selection ring
        var rad = _hue * (Math.PI / 180.0);
        var sx = cx + Math.Cos(rad) * (_saturation * radius);
        var sy = cy + Math.Sin(rad) * (_saturation * radius);
        context.DrawEllipse(null, new Pen(Brushes.Black, 2.5), new Point(sx, sy), 5, 5);
        context.DrawEllipse(null, new Pen(Brushes.White, 1.5), new Point(sx, sy), 5, 5);
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        _dragging = true;
        e.Pointer.Capture(this);
        UpdateFromPointer(e.GetPosition(this));
        e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (!_dragging) return;
        UpdateFromPointer(e.GetPosition(this));
        e.Handled = true;
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (!_dragging) return;
        _dragging = false;
        e.Pointer.Capture(null);
        e.Handled = true;
    }

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        base.OnPointerCaptureLost(e);
        _dragging = false;
    }

    private void UpdateFromPointer(Point pos)
    {
        var side = Math.Min(Bounds.Width, Bounds.Height);
        if (side <= 4) return;
        var radius = side * 0.5 - 1.5;
        var dx = pos.X - Bounds.Width * 0.5;
        var dy = pos.Y - Bounds.Height * 0.5;
        var sat = Math.Clamp(Math.Sqrt(dx * dx + dy * dy) / radius, 0, 1);
        var hue = Math.Atan2(dy, dx) * (180.0 / Math.PI);
        if (hue < 0) hue += 360.0;
        _hue = hue;
        _saturation = sat;
        InvalidateVisual();
        HueSaturationChanged?.Invoke(_hue, _saturation);
    }

    internal static (double R, double G, double B) HsvToRgb(double h, double s, double v)
    {
        h = ((h % 360) + 360) % 360;
        s = Math.Clamp(s, 0, 1);
        var c = v * s;
        var x = c * (1 - Math.Abs((h / 60.0) % 2 - 1));
        var m = v - c;
        var (r1, g1, b1) = h switch
        {
            < 60 => (c, x, 0.0),
            < 120 => (x, c, 0.0),
            < 180 => (0.0, c, x),
            < 240 => (0.0, x, c),
            < 300 => (x, 0.0, c),
            _ => (c, 0.0, x)
        };
        return (r1 + m, g1 + m, b1 + m);
    }

    internal static (double H, double S, double V) RgbToHsv(double r, double g, double b,
        double fallbackH = 0, double fallbackS = 0)
    {
        var max = Math.Max(r, Math.Max(g, b));
        var min = Math.Min(r, Math.Min(g, b));
        var delta = max - min;
        var v = max;
        if (max <= 1e-9) return (fallbackH, fallbackS, 0);
        var s = delta / max;
        if (delta <= 1e-9) return (fallbackH, 0, v);
        double h;
        if (Math.Abs(max - r) <= 1e-12) h = 60.0 * (((g - b) / delta) % 6.0);
        else if (Math.Abs(max - g) <= 1e-12) h = 60.0 * ((b - r) / delta + 2.0);
        else h = 60.0 * ((r - g) / delta + 4.0);
        if (h < 0) h += 360.0;
        return (h, s, v);
    }
}

/// <summary>Horizontal or vertical gradient slider bar for RGB, HSV, and Alpha channels.</summary>
public sealed class UeGradientBar : Control
{
    private double _normalizedValue;
    private bool _dragging;

    public bool IsVertical { get; set; }
    public bool ShowCheckerboard { get; set; }
    public Func<double, Color>? ColorAt { get; set; }

    public double NormalizedValue
    {
        get => _normalizedValue;
        set { _normalizedValue = Math.Clamp(value, 0, 1); InvalidateVisual(); }
    }

    public event Action<double>? ValueChanged;

    public UeGradientBar()
    {
        ClipToBounds = true;
        Cursor = new Cursor(StandardCursorType.Hand);
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        if (Bounds.Width <= 0 || Bounds.Height <= 0) return;

        var rect = new Rect(0, 0, Bounds.Width, Bounds.Height);
        if (ShowCheckerboard)
        {
            const double cell = 5;
            var dark = new ImmutableSolidColorBrush(Color.FromRgb(42, 45, 54));
            var light = new ImmutableSolidColorBrush(Color.FromRgb(82, 86, 102));
            context.DrawRectangle(dark, null, rect);
            for (double y = 0; y < Bounds.Height; y += cell)
            {
                var row = (int)(y / cell);
                for (double x = (row % 2) * cell; x < Bounds.Width; x += cell * 2)
                {
                    context.DrawRectangle(light, null,
                        new Rect(x, y, Math.Min(cell, Bounds.Width - x), Math.Min(cell, Bounds.Height - y)));
                }
            }
        }

        const double step = 3;
        if (ColorAt is not null)
        {
            if (IsVertical)
            {
                for (double y = 0; y < Bounds.Height; y += step)
                {
                    var t = 1.0 - (y + step * 0.5) / Bounds.Height;
                    var color = ColorAt(Math.Clamp(t, 0, 1));
                    var h = Math.Min(step + 0.5, Bounds.Height - y);
                    context.DrawRectangle(new ImmutableSolidColorBrush(color), null, new Rect(0, y, Bounds.Width, h));
                }
            }
            else
            {
                for (double x = 0; x < Bounds.Width; x += step)
                {
                    var t = (x + step * 0.5) / Bounds.Width;
                    var color = ColorAt(Math.Clamp(t, 0, 1));
                    var w = Math.Min(step + 0.5, Bounds.Width - x);
                    context.DrawRectangle(new ImmutableSolidColorBrush(color), null, new Rect(x, 0, w, Bounds.Height));
                }
            }
        }

        context.DrawRectangle(null, new Pen(new ImmutableSolidColorBrush(Color.FromRgb(75, 80, 96)), 1), rect);

        // Thumb indicator
        if (IsVertical)
        {
            var py = Math.Clamp((1.0 - _normalizedValue) * Bounds.Height, 1.5, Bounds.Height - 1.5);
            context.DrawLine(new Pen(Brushes.Black, 3), new Point(0, py), new Point(Bounds.Width, py));
            context.DrawLine(new Pen(Brushes.White, 1.5), new Point(1, py), new Point(Bounds.Width - 1, py));
        }
        else
        {
            var px = Math.Clamp(_normalizedValue * Bounds.Width, 1.5, Bounds.Width - 1.5);
            context.DrawLine(new Pen(Brushes.Black, 3), new Point(px, 0), new Point(px, Bounds.Height));
            context.DrawLine(new Pen(Brushes.White, 1.5), new Point(px, 1), new Point(px, Bounds.Height - 1));
        }
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        _dragging = true;
        e.Pointer.Capture(this);
        UpdateFromPointer(e.GetPosition(this));
        e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (!_dragging) return;
        UpdateFromPointer(e.GetPosition(this));
        e.Handled = true;
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (!_dragging) return;
        _dragging = false;
        e.Pointer.Capture(null);
        e.Handled = true;
    }

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        base.OnPointerCaptureLost(e);
        _dragging = false;
    }

    private void UpdateFromPointer(Point pos)
    {
        var t = IsVertical
            ? 1.0 - pos.Y / Math.Max(1, Bounds.Height)
            : pos.X / Math.Max(1, Bounds.Width);
        _normalizedValue = Math.Clamp(t, 0, 1);
        InvalidateVisual();
        ValueChanged?.Invoke(_normalizedValue);
    }
}
