using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Media.Immutable;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Timeline;

/// <summary>
/// #179 the motion pad: a top view of the preview (X right, Z up) where the user drags the effect's owner by hand,
/// like moving an actor with a manipulator in an engine viewport. It also shows a Path's points and the owner's
/// current place. Dragging calls <see cref="EditorPlayback.DragTo"/> (live, not a document edit).
/// </summary>
public sealed class PreviewMotionPad : Control
{
    public static readonly StyledProperty<double> ExtentProperty =
        AvaloniaProperty.Register<PreviewMotionPad, double>(nameof(Extent), 5);

    private EditorPlayback? _playback;
    private bool _dragging;

    static PreviewMotionPad()
    {
        AffectsRender<PreviewMotionPad>(ExtentProperty);
        FocusableProperty.OverrideDefaultValue<PreviewMotionPad>(true);
    }

    public PreviewMotionPad()
    {
        Width = 180;
        Height = 180;
        Cursor = new Cursor(StandardCursorType.Hand);
        AutomationProperties.SetName(this, LiberaFx.Services.Settings.LocalizationService.Shared.Get("Timeline.Motion"));
    }

    /// <summary>The pad shows ±Extent metres around the origin.</summary>
    public double Extent
    {
        get => GetValue(ExtentProperty);
        set => SetValue(ExtentProperty, value);
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        if (_playback is not null) _playback.StateChanged -= OnPlaybackChanged;
        _playback = DataContext as EditorPlayback;
        if (_playback is not null) _playback.StateChanged += OnPlaybackChanged;
        InvalidateVisual();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnDetachedFromVisualTree(e);
        if (_playback is not null) _playback.StateChanged -= OnPlaybackChanged;
        _playback = null;
    }

    private void OnPlaybackChanged(object? sender, EventArgs e) => InvalidateVisual();

    /// <summary>Effect-space X and Z (metres) at a place on the pad.</summary>
    public (double X, double Z) ToWorld(Point point)
    {
        var size = Math.Max(1, Math.Min(Bounds.Width, Bounds.Height));
        var extent = SafeExtent;
        return ((point.X / size * 2 - 1) * extent, (1 - point.Y / size * 2) * extent);
    }

    public Point ToPad(double x, double z)
    {
        var size = Math.Max(1, Math.Min(Bounds.Width, Bounds.Height));
        var extent = SafeExtent;
        return new((x / extent + 1) * .5 * size, (1 - z / extent) * .5 * size);
    }

    private double SafeExtent => double.IsFinite(Extent) && Extent > 0 ? Extent : 5;

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (_playback is null || !e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        _dragging = true;
        e.Pointer.Capture(this);
        Drag(e.GetPosition(this));
        e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (!_dragging) return;
        Drag(e.GetPosition(this));
        e.Handled = true;
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (!_dragging) return;
        _dragging = false;
        e.Pointer.Capture(null);
        _playback?.EndDrag();
        e.Handled = true;
    }

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        base.OnPointerCaptureLost(e);
        if (!_dragging) return;
        _dragging = false;
        _playback?.EndDrag();
    }

    private void Drag(Point point)
    {
        if (_playback is null) return;
        var (x, z) = ToWorld(point);
        var extent = SafeExtent;
        _playback.DragTo(new(Math.Clamp(x, -extent, extent), _playback.DragPosition?.Y ?? 0, Math.Clamp(z, -extent, extent)));
    }

    public override void Render(DrawingContext context)
    {
        var size = Math.Min(Bounds.Width, Bounds.Height);
        if (size <= 0) return;
        var background = ThemeSettingsService.EditorRenderBrush("CurveBackground");
        var grid = new Pen(ThemeSettingsService.EditorRenderBrush("CurveGrid"));
        var line = ThemeSettingsService.EditorRenderBrush("CurveLine");
        var selected = ThemeSettingsService.EditorRenderBrush("CurveSelected");
        var handle = ThemeSettingsService.EditorRenderBrush("CurveHandle");
        context.DrawRectangle(background, grid, new Rect(0, 0, size, size));
        var extent = SafeExtent;
        var step = GridStep(extent);
        for (var value = -Math.Floor(extent / step) * step; value <= extent; value += step)
        {
            var a = ToPad(value, -extent);
            var b = ToPad(value, extent);
            context.DrawLine(grid, new Point(a.X, 0), new Point(b.X, size));
            var c = ToPad(-extent, value);
            context.DrawLine(grid, new Point(0, c.Y), new Point(size, c.Y));
        }
        var axis = new Pen(handle, 1.5);
        var origin = ToPad(0, 0);
        context.DrawLine(axis, new Point(origin.X - 6, origin.Y), new Point(origin.X + 6, origin.Y));
        context.DrawLine(axis, new Point(origin.X, origin.Y - 6), new Point(origin.X, origin.Y + 6));
        if (_playback is null) return;
        var motion = _playback.MotionSettings;
        if (motion.Kind == PreviewMotionKind.Path && motion.PathPoints.Count > 0)
        {
            var pathPen = new Pen(line, 1.5);
            var length = PreviewMotionEvaluator.PathLength(motion);
            if (length > 0 && motion.PathSpeed > 0)
            {
                var duration = length / motion.PathSpeed;
                var previous = (Point?)null;
                for (var index = 0; index <= 128; index++)
                {
                    var p = PreviewMotionEvaluator.PathPosition(motion, duration * index / 128);
                    var pad = ToPad(p.X, p.Z);
                    if (previous is { } last) context.DrawLine(pathPen, last, pad);
                    previous = pad;
                }
            }
            foreach (var point in motion.PathPoints)
                context.DrawEllipse(line, null, ToPad(point.X, point.Z), 3, 3);
        }
        if (_playback.DragPosition is { } drag && motion.Kind is PreviewMotionKind.Drag or PreviewMotionKind.Path)
            context.DrawEllipse(null, new Pen(handle, 1.5), ToPad(drag.X, drag.Z), 7, 7);
        if (motion.Kind == PreviewMotionKind.Scatter)
        {
            var box = motion.ScatterSize;
            var corner = ToPad(-box.X, box.Z);
            var opposite = ToPad(box.X, -box.Z);
            context.DrawRectangle(null, new Pen(line, 1, new ImmutableDashStyle([4, 3], 0)), new Rect(corner, opposite));
        }
        // Where the owners are now (what the engines are sent), with a tick for each one's forward (+Z).
        var outline = new Pen(new ImmutableSolidColorBrush(Colors.Black, .6), 1);
        var facing = new Pen(selected, 1.5);
        foreach (var matrix in EditorPlayback.PreviewInstances(_playback.Snapshot))
        {
            var place = ToPad(matrix[3], matrix[11]);
            context.DrawEllipse(selected, outline, place, 5, 5);
            var length = Math.Sqrt(matrix[2] * matrix[2] + matrix[10] * matrix[10]);
            if (length > 1e-6)
                context.DrawLine(facing, place, new Point(place.X + matrix[2] / length * 11, place.Y - matrix[10] / length * 11));
        }
    }

    private static double GridStep(double extent)
    {
        var raw = extent / 5;
        var magnitude = Math.Pow(10, Math.Floor(Math.Log10(raw)));
        foreach (var factor in new[] { 1.0, 2.0, 5.0, 10.0 })
            if (raw <= factor * magnitude) return factor * magnitude;
        return 10 * magnitude;
    }
}
