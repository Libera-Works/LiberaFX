using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Views.Procedural;

/// <summary>
/// The picture of a colour ramp with its keys below. Pointer: drag a key, double-click to add, right-click to remove.
/// Keys: Left and Right move the key (Shift: ten times as far), Page Up and Page Down select, Insert adds, Delete
/// removes, Enter edits the colour, Escape takes a drag back.
/// </summary>
internal sealed class ColorRampStrip : Control
{
    private const int Samples = 512;
    private const double Side = 9, KeyHeight = 18, KeyHalf = 6;
    private static readonly IBrush Dark = new SolidColorBrush(Color.FromRgb(42, 45, 54)).ToImmutable();
    private static readonly IBrush Light = new SolidColorBrush(Color.FromRgb(64, 68, 82)).ToImmutable();
    private static readonly IPen Edge = new Pen(new SolidColorBrush(Color.FromRgb(80, 86, 104))).ToImmutable();
    private static readonly IPen KeyEdge = new Pen(new SolidColorBrush(Color.FromRgb(150, 158, 176)), 1.25).ToImmutable();
    private static readonly IPen KeyShadow = new Pen(Brushes.Black, 3).ToImmutable();
    private static readonly IPen SelectedShadow = new Pen(Brushes.White, 5).ToImmutable();
    private static readonly IPen SelectedEdge = new Pen(new SolidColorBrush(Color.Parse("#F59E0B")), 2.25).ToImmutable();

    private readonly ColorRampViewModel _model;
    private WriteableBitmap? _gradient;
    private ColorRampData? _drawn;
    private Point _press;
    private double _grab;
    private bool _pressed, _moving;

    public ColorRampStrip(ColorRampViewModel model)
    {
        _model = model;
        Focusable = true;
        Height = 24 + KeyHeight;
        Cursor = new Cursor(StandardCursorType.Hand);
        PictureNodeText.Follow(this, Describe);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) =>
        {
            _model.PropertyChanged -= OnModelChanged;
            Release();
            _gradient?.Dispose();
            (_gradient, _drawn) = (null, null);
        };
    }

    /// <summary>The user asked for the colour of the selected key.</summary>
    public event Action? ColorRequested;

    private Rect Bar => new(Side, 0, Math.Max(1, Bounds.Width - 2 * Side), Math.Max(1, Bounds.Height - KeyHeight));
    internal Point KeyPoint(int index) => new(Bar.X + _model.Value.Keys[index].Position * Bar.Width, Bar.Bottom + KeyHeight / 2 + 1);
    private double PositionAt(double x) => (x - Bar.X) / Bar.Width;

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        InvalidateVisual();
        Describe();
    }

    private void Describe()
    {
        var key = _model.SelectedKey;
        AutomationProperties.SetName(this, PictureNodeText.Get("Ramp.StripName", _model.SelectedIndex + 1, _model.Value.Keys.Count,
            key.Position.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture)));
        var help = PictureNodeText.Get("Ramp.StripHelp");
        AutomationProperties.SetHelpText(this, help);
        ToolTip.SetTip(this, help);
    }

    // One bitmap for the whole bar: rectangles side by side would show lines where a colour is see-through.
    private WriteableBitmap Gradient()
    {
        if (_gradient is not null && _model.Value.Equals(_drawn)) return _gradient;
        _drawn = _model.Value;
        _gradient ??= new WriteableBitmap(new PixelSize(Samples, 1), new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Unpremul);
        var pixels = new byte[Samples * 4];
        for (var i = 0; i < Samples; i++)
        {
            var color = _drawn.Evaluate((i + .5) / Samples).Preview;
            (pixels[i * 4], pixels[i * 4 + 1], pixels[i * 4 + 2], pixels[i * 4 + 3]) = (color.B, color.G, color.R, color.A);
        }
        using var buffer = _gradient.Lock();
        Marshal.Copy(pixels, 0, buffer.Address, pixels.Length);
        return _gradient;
    }

    public override void Render(DrawingContext context)
    {
        context.FillRectangle(Brushes.Transparent, new Rect(Bounds.Size)); // the whole strip takes the pointer
        var bar = Bar;
        using (context.PushClip(bar))
        {
            const double cell = 6;
            context.FillRectangle(Dark, bar);
            for (var row = 0; row * cell < bar.Height; row++)
                for (var x = row % 2 * cell; x < bar.Width; x += cell * 2)
                    context.FillRectangle(Light, new Rect(bar.X + x, row * cell, cell, cell));
            context.DrawImage(Gradient(), new Rect(0, 0, Samples, 1), bar);
        }
        context.DrawRectangle(null, Edge, bar);
        for (var i = 0; i < _model.Value.Keys.Count; i++)
            if (i != _model.SelectedIndex) DrawKey(context, i, KeyEdge);
        DrawKey(context, _model.SelectedIndex, SelectedEdge);
        if (IsFocused) context.DrawRectangle(null, SelectedEdge, new Rect(Bounds.Size).Deflate(1), 3, 3);
    }

    private void DrawKey(DrawingContext context, int index, IPen edge)
    {
        var x = KeyPoint(index).X;
        var top = Bar.Bottom + 1;
        var shape = new StreamGeometry();
        using (var draw = shape.Open())
        {
            draw.BeginFigure(new Point(x, top), true);
            draw.LineTo(new Point(x + KeyHalf, top + 5));
            draw.LineTo(new Point(x + KeyHalf, top + 15));
            draw.LineTo(new Point(x - KeyHalf, top + 15));
            draw.LineTo(new Point(x - KeyHalf, top + 5));
            draw.EndFigure(true);
        }
        var color = _model.Value.Keys[index].Color.Preview;
        // White around orange: one of them stands out from any key colour and any theme.
        context.DrawGeometry(null, ReferenceEquals(edge, SelectedEdge) ? SelectedShadow : KeyShadow, shape);
        context.DrawGeometry(new SolidColorBrush(Color.FromRgb(color.R, color.G, color.B)), edge, shape);
    }

    private int KeyAt(Point point)
    {
        if (point.Y < Bar.Bottom - 2) return -1;
        var (best, distance) = (-1, KeyHalf + 3);
        for (var i = 0; i < _model.Value.Keys.Count; i++)
        {
            var away = Math.Abs(KeyPoint(i).X - point.X);
            // The selected key is drawn on top of the others.
            if (away < distance || away == distance && i == _model.SelectedIndex) (best, distance) = (i, away);
        }
        return best;
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        Focus();
        _model.EndDrag();
        var point = e.GetPosition(this);
        var button = e.GetCurrentPoint(this).Properties;
        var hit = KeyAt(point);
        if (button.IsRightButtonPressed && hit >= 0)
        {
            _model.SelectedIndex = hit;
            _model.RemoveSelected();
        }
        else if (button.IsLeftButtonPressed && hit >= 0)
        {
            _model.SelectedIndex = hit;
            if (e.ClickCount == 2) { ColorRequested?.Invoke(); e.Handled = true; return; }
            (_press, _grab, _pressed, _moving) = (point, point.X - KeyPoint(hit).X, true, false);
            e.Pointer.Capture(this);
        }
        else if (button.IsLeftButtonPressed && e.ClickCount == 2) _model.Add(PositionAt(point.X));
        else return;
        e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (!_pressed) return;
        var x = e.GetPosition(this).X;
        if (!_moving)
        {
            if (Math.Abs(x - _press.X) < 2) return;
            _moving = true;
            _model.BeginDrag();
        }
        if (_model.IsDragging) _model.DragTo(PositionAt(x - _grab)); // not after Escape or an undo
        e.Handled = true;
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (!_pressed) return;
        Release();
        e.Pointer.Capture(null);
        e.Handled = true;
    }

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        base.OnPointerCaptureLost(e);
        Release();
    }

    private void Release()
    {
        _pressed = _moving = false;
        _model.EndDrag();
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.Handled || (e.KeyModifiers & ~KeyModifiers.Shift) != 0) return;
        var step = e.KeyModifiers == KeyModifiers.Shift ? .1 : .01;
        switch (e.Key)
        {
            case Key.Left or Key.Right:
                // A key held down is one edit: it ends when the key is let go.
                _model.BeginDrag();
                _model.DragTo(_model.SelectedKey.Position + (e.Key == Key.Left ? -step : step));
                break;
            case Key.PageUp: _model.EndDrag(); _model.SelectedIndex--; break;
            case Key.PageDown: _model.EndDrag(); _model.SelectedIndex++; break;
            case Key.Insert: _model.AddNextToSelected(); break;
            // Also with one key left: the workspace would take Delete as "remove the card".
            case Key.Delete or Key.Back: _model.RemoveSelected(); break;
            case Key.Enter: _model.EndDrag(); ColorRequested?.Invoke(); break;
            case Key.Escape when _model.IsDragging: _model.CancelDrag(); break;
            default: return;
        }
        e.Handled = true;
    }

    protected override void OnKeyUp(KeyEventArgs e)
    {
        base.OnKeyUp(e);
        if (e.Key is Key.Left or Key.Right && !_pressed) _model.EndDrag();
    }

    protected override void OnGotFocus(FocusChangedEventArgs e) { base.OnGotFocus(e); InvalidateVisual(); }

    protected override void OnLostFocus(FocusChangedEventArgs e)
    {
        base.OnLostFocus(e);
        if (!_pressed) _model.EndDrag();
        InvalidateVisual();
    }
}
