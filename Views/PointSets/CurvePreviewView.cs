using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Views.PointSets;

// A Procedural Spline in 3D (#105): the curve Core evaluates, its knots, Bezier handles (hidden for Catmull-Rom),
// normal ticks along it, and the frame at selected knots in Curve Matrix colours (X normal red, Y binormal green,
// Z tangent blue). Drag empty
// space to orbit, the wheel to zoom; drag a knot or a handle to move it in the view plane; click to select.
public sealed class CurvePreviewView : Control
{
    // What a press grabbed: a knot's position (offset 0) or one of its handles (3 arrive, 6 leave).
    public readonly record struct Grab(int Knot, int Offset);

    private CurvePreviewTable? _curve;
    private double _yaw = .65, _pitch = .35, _zoom = 1;
    private Point? _drag, _press;
    private Grab? _grab;
    private (double X, double Y, double Z) _center;
    private double _scale = 1;
    private bool _frozen;
    private IReadOnlySet<int> _knots = new HashSet<int>(), _segments = new HashSet<int>();

    public CurvePreviewView() { ClipToBounds = true; Cursor = new Cursor(StandardCursorType.SizeAll); }

    // A click (no drag): the knot (or handle's knot) and the segment under the cursor, or -1.
    public event Action<int, int>? Picked;
    // A knot or handle dragged by (dx, dy, dz) in effect space since the press; final on release.
    public event Action<Grab, float, float, float, bool>? Moved;

    public void Show(CurvePreviewTable? curve) { _curve = curve; InvalidateVisual(); }

    public void Highlight(IReadOnlySet<int> knots, IReadOnlySet<int> segments)
    {
        _knots = knots; _segments = segments; InvalidateVisual();
    }

    private (double X, double Y) Project(double x, double y, double z)
    {
        x -= _center.X; y -= _center.Y; z -= _center.Z;
        var side = x * Math.Cos(_yaw) - z * Math.Sin(_yaw);
        var depth = x * Math.Sin(_yaw) + z * Math.Cos(_yaw);
        var up = y * Math.Cos(_pitch) - depth * Math.Sin(_pitch);
        return (Bounds.Width / 2 + side * _scale, Bounds.Height / 2 - up * _scale);
    }

    // The framing follows the curve, except while something is dragged (so the view does not jump).
    private void Frame(CurvePreviewTable curve)
    {
        if (_frozen) return;
        double[] min = [double.MaxValue, double.MaxValue, double.MaxValue], max = [double.MinValue, double.MinValue, double.MinValue];
        void Add(double x, double y, double z)
        {
            min[0] = Math.Min(min[0], x); min[1] = Math.Min(min[1], y); min[2] = Math.Min(min[2], z);
            max[0] = Math.Max(max[0], x); max[1] = Math.Max(max[1], y); max[2] = Math.Max(max[2], z);
        }
        for (var segment = 0; segment < curve.SegmentCount; segment++)
            for (var step = 0; step <= CurvePreviewTable.Steps; step += 4)
            {
                var s = curve.Sample(segment, step);
                Add(s[0], s[1], s[2]);
            }
        for (var knot = 0; knot < curve.KnotCount; knot++)
        {
            var (x, y, z) = curve.Knot(knot);
            Add(x, y, z);
        }
        _center = ((min[0] + max[0]) / 2, (min[1] + max[1]) / 2, (min[2] + max[2]) / 2);
        var radius = Math.Max(.001, Math.Sqrt(min.Zip(max, (a, b) => (b - a) * (b - a)).Sum()) / 2);
        _scale = Math.Min(Bounds.Width, Bounds.Height) * .42 / radius * _zoom;
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        context.FillRectangle(Brushes.Transparent, new Rect(Bounds.Size));
        if (_curve is not { } curve) return;
        Frame(curve);
        var radius = Math.Min(Bounds.Width, Bounds.Height) * .42 / _scale;
        Point P(double x, double y, double z) { var (sx, sy) = Project(x, y, z); return new Point(sx, sy); }
        var line = new Pen(new SolidColorBrush(Color.FromRgb(214, 220, 232)), 2);
        var selected = new Pen(new SolidColorBrush(Color.FromRgb(255, 176, 32)), 3.5);
        var tick = new Pen(new SolidColorBrush(Color.FromArgb(150, 240, 110, 110)), 1.2);
        for (var segment = 0; segment < curve.SegmentCount; segment++)
        {
            var geometry = new StreamGeometry();
            using (var stream = geometry.Open())
            {
                var first = curve.Sample(segment, 0);
                stream.BeginFigure(P(first[0], first[1], first[2]), false);
                for (var step = 1; step <= CurvePreviewTable.Steps; step++)
                {
                    var s = curve.Sample(segment, step);
                    stream.LineTo(P(s[0], s[1], s[2]));
                }
                stream.EndFigure(false);
            }
            context.DrawGeometry(null, _segments.Contains(segment) ? selected : line, geometry);
            // Normal ticks show the frame's twist along the curve.
            for (var step = 0; step < CurvePreviewTable.Steps; step += 8)
            {
                var s = curve.Sample(segment, step);
                var length = radius * .08;
                context.DrawLine(tick, P(s[0], s[1], s[2]), P(s[0] + s[3] * length, s[1] + s[4] * length, s[2] + s[5] * length));
            }
        }
        if (curve.Bezier)
        {
            var arm = new Pen(new SolidColorBrush(Color.FromArgb(160, 190, 196, 210)), 1);
            var handle = new SolidColorBrush(Color.FromRgb(190, 196, 210));
            for (var knot = 0; knot < curve.KnotCount; knot++)
            {
                var (x, y, z) = curve.Knot(knot);
                foreach (var offset in new[] { 3, 6 })
                {
                    var (hx, hy, hz) = curve.Knot(knot, offset);
                    if (hx == 0 && hy == 0 && hz == 0) continue;
                    var end = P(x + hx, y + hy, z + hz);
                    context.DrawLine(arm, P(x, y, z), end);
                    context.FillRectangle(handle, new Rect(end.X - 3, end.Y - 3, 6, 6));
                }
            }
        }
        var accent = new SolidColorBrush(Color.FromRgb(255, 176, 32));
        var dot = new SolidColorBrush(Color.FromRgb(235, 240, 250));
        for (var knot = 0; knot < curve.KnotCount; knot++)
        {
            var (x, y, z) = curve.Knot(knot);
            var highlighted = _knots.Contains(knot);
            if (highlighted)
            {
                // The frame at the knot, as the Curve Matrix: X normal (red), Y binormal (green), Z tangent (blue).
                var s = curve.KnotSample(knot).ToArray();
                var length = radius * .3;
                void Axis(int lane, Color color) => context.DrawLine(new Pen(new SolidColorBrush(color), 2.5), P(x, y, z),
                    P(x + s[lane] * length, y + s[lane + 1] * length, z + s[lane + 2] * length));
                Axis(3, Color.FromRgb(240, 90, 90));
                Axis(9, Color.FromRgb(90, 220, 110));
                Axis(6, Color.FromRgb(80, 150, 255));
            }
            context.DrawEllipse(highlighted ? accent : dot, new Pen(Brushes.Black, 1), P(x, y, z), highlighted ? 5.5 : 4, highlighted ? 5.5 : 4);
        }
        var font = new Typeface("Arial");
        context.DrawText(new FormattedText("Y ↑", System.Globalization.CultureInfo.InvariantCulture,
            FlowDirection.LeftToRight, font, 11, Brushes.LightGreen), new Point(6, 6));
    }

    // The knot or handle nearest to a screen point (within 9 pixels); handles only on Bezier curves.
    public Grab? GrabAt(Point position)
    {
        if (_curve is not { } curve) return null;
        Frame(curve);
        Grab? best = null;
        var bestDistance = 81.0;
        for (var knot = 0; knot < curve.KnotCount; knot++)
        {
            var (x, y, z) = curve.Knot(knot);
            foreach (var offset in curve.Bezier ? new[] { 0, 3, 6 } : [0])
            {
                var (hx, hy, hz) = offset == 0 ? (0f, 0f, 0f) : curve.Knot(knot, offset);
                if (offset != 0 && hx == 0 && hy == 0 && hz == 0) continue;
                var (sx, sy) = Project(x + hx, y + hy, z + hz);
                var distance = Math.Pow(sx - position.X, 2) + Math.Pow(sy - position.Y, 2);
                // A knot wins over a handle at the same place.
                if (distance < bestDistance - (offset == 0 ? 1e-6 : 0)) { bestDistance = distance; best = new Grab(knot, offset); }
            }
        }
        return best;
    }

    // The segment whose drawn curve passes within 6 pixels, or -1.
    public int SegmentAt(Point position)
    {
        if (_curve is not { } curve) return -1;
        Frame(curve);
        var best = -1;
        var bestDistance = 36.0;
        for (var segment = 0; segment < curve.SegmentCount; segment++)
            for (var step = 0; step <= CurvePreviewTable.Steps; step++)
            {
                var s = curve.Sample(segment, step);
                var (sx, sy) = Project(s[0], s[1], s[2]);
                var distance = Math.Pow(sx - position.X, 2) + Math.Pow(sy - position.Y, 2);
                if (distance < bestDistance) { bestDistance = distance; best = segment; }
            }
        return best;
    }

    // A screen movement as a movement in effect space, in the plane facing the camera.
    public (float X, float Y, float Z) ToWorld(Vector screen)
    {
        var right = (X: Math.Cos(_yaw), Z: -Math.Sin(_yaw));
        var up = (X: -Math.Sin(_yaw) * Math.Sin(_pitch), Y: Math.Cos(_pitch), Z: -Math.Cos(_yaw) * Math.Sin(_pitch));
        var dx = screen.X / _scale;
        var dy = -screen.Y / _scale;
        return ((float)(right.X * dx + up.X * dy), (float)(up.Y * dy), (float)(right.Z * dx + up.Z * dy));
    }

    // The screen position of a knot or handle (tests drive drags with it).
    public Point ScreenOf(Grab grab)
    {
        if (_curve is not { } curve) return default;
        Frame(curve);
        var (x, y, z) = curve.Knot(grab.Knot);
        var (hx, hy, hz) = grab.Offset == 0 ? (0f, 0f, 0f) : curve.Knot(grab.Knot, grab.Offset);
        var (sx, sy) = Project(x + hx, y + hy, z + hz);
        return new Point(sx, sy);
    }

    // Pointer handling, also called by tests: press, move, release in view coordinates.
    internal void Press(Point position)
    {
        _drag = _press = position;
        _grab = GrabAt(position);
        _frozen = _grab is not null;
    }

    internal void Drag(Point position)
    {
        if (_drag is not { } last || _press is not { } press) return;
        _drag = position;
        if (_grab is { } grab)
        {
            var (x, y, z) = ToWorld(position - press);
            Moved?.Invoke(grab, x, y, z, false);
            return;
        }
        var delta = position - last;
        _yaw += delta.X * .012; _pitch = Math.Clamp(_pitch + delta.Y * .012, -1.5, 1.5); InvalidateVisual();
    }

    internal void Release(Point position)
    {
        if (_press is not { } press) return;
        var click = Math.Abs(position.X - press.X) + Math.Abs(position.Y - press.Y) < 4;
        if (_grab is { } grab && !click)
        {
            var (x, y, z) = ToWorld(position - press);
            Moved?.Invoke(grab, x, y, z, true);
        }
        else if (click) Picked?.Invoke(_grab?.Knot ?? -1, _grab is null ? SegmentAt(position) : -1);
        _drag = _press = null; _grab = null; _frozen = false;
        InvalidateVisual();
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        Press(e.GetPosition(this)); e.Pointer.Capture(this); e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (_drag is null) return;
        Drag(e.GetPosition(this));
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (_press is null) return;
        Release(e.GetPosition(this)); e.Pointer.Capture(null); e.Handled = true;
    }

    protected override void OnPointerWheelChanged(PointerWheelEventArgs e)
    {
        base.OnPointerWheelChanged(e);
        _zoom = Math.Clamp(_zoom * Math.Pow(1.12, e.Delta.Y), .2, 8); InvalidateVisual(); e.Handled = true;
    }
}
