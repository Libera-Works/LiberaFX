using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Views.Procedural;

/// <summary>
/// #467: the strips of a Distance to Lines node with their widths. A point is dragged to its place and holds to the points of other strips;
/// a double click puts a point into a line, or beside the lines lets the selected strip go on; Delete or a right click removes one.
/// </summary>
public sealed class LineStripsCanvas : Control
{
    private const double PointReach = 11, LineReach = 7, Largest = 320;
    private static readonly IBrush Ground = new SolidColorBrush(Color.Parse("#141821")), Picture = new SolidColorBrush(Color.Parse("#1B2130"));
    private static readonly Pen Edge = new(new SolidColorBrush(Color.Parse("#364154"))), Grid = new(new SolidColorBrush(Color.Parse("#222836")));
    private static readonly IBrush Line = new SolidColorBrush(Color.Parse("#4438BDF8")), SelectedLine = new SolidColorBrush(Color.Parse("#8838BDF8"));
    private static readonly Pen Middle = new(new SolidColorBrush(Color.Parse("#7738BDF8"))), SelectedMiddle = new(new SolidColorBrush(Color.Parse("#38BDF8")), 1.5);
    private static readonly IBrush PointFill = new SolidColorBrush(Color.Parse("#60A5FA")), SelectedFill = new SolidColorBrush(Color.Parse("#F59E0B"));
    private static readonly Pen PointStroke = new(new SolidColorBrush(Color.Parse("#0F172A")), 1.5), SelectedStroke = new(Brushes.White, 1.5);

    private readonly LineStripsViewModel _model;
    private Rect? _held; // the part of the plane that is shown stays while a point is dragged
    private bool _dragging;

    public LineStripsCanvas(LineStripsViewModel model)
    {
        _model = model;
        Focusable = true;
        ClipToBounds = true;
        MinHeight = 120;
        AttachedToVisualTree += (_, _) => _model.Changed += InvalidateVisual;
        DetachedFromVisualTree += (_, _) => _model.Changed -= InvalidateVisual;
    }

    protected override Size MeasureOverride(Size available)
    {
        var side = Math.Min(Largest, double.IsFinite(available.Width) ? available.Width : Largest);
        return new(side, side);
    }

    // The picture with a free edge, and every point outside it.
    private Rect Shown()
    {
        if (_held is { } held) return held;
        double left = 0, top = 0, right = 1, bottom = 1;
        foreach (var point in _model.Strips.SelectMany(strip => strip.Points))
            (left, top, right, bottom) = (Math.Min(left, point.X), Math.Min(top, point.Y), Math.Max(right, point.X), Math.Max(bottom, point.Y));
        var side = Math.Max(right - left, bottom - top) * 1.1;
        return new((left + right - side) / 2, (top + bottom - side) / 2, side, side);
    }

    private double Scale => Math.Max(1, Math.Min(Bounds.Width, Bounds.Height)) / Shown().Width;

    internal Point ToScreen(double x, double y)
    {
        var shown = Shown();
        return new((x - shown.X) * Scale, (y - shown.Y) * Scale);
    }

    private (float X, float Y) FromScreen(Point place)
    {
        var shown = Shown();
        return ((float)(place.X / Scale + shown.X), (float)(place.Y / Scale + shown.Y));
    }

    public override void Render(DrawingContext context)
    {
        context.DrawRectangle(Ground, Edge, new Rect(Bounds.Size), 4, 4);
        context.DrawRectangle(Picture, Edge, new Rect(ToScreen(0, 0), ToScreen(1, 1)));
        for (var step = 1; step < 4; ++step)
        {
            context.DrawLine(Grid, ToScreen(step * .25, 0), ToScreen(step * .25, 1));
            context.DrawLine(Grid, ToScreen(0, step * .25), ToScreen(1, step * .25));
        }
        var strips = _model.Strips;
        for (var index = 0; index < strips.Length; ++index)
        {
            var points = strips[index].Points;
            var selected = index == _model.Strip;
            for (var piece = 0; piece < points.Length - (strips[index].Closed ? 0 : 1); ++piece)
                Piece(context, points[piece], points[(piece + 1) % points.Length], selected);
        }
        for (var index = 0; index < strips.Length; ++index)
            for (var point = 0; point < strips[index].Points.Length; ++point)
                if (index != _model.Strip || point != _model.Point) Dot(context, strips[index].Points[point], false, index == _model.Strip ? 4.5 : 3);
        if (_model.SelectedPoint is { } chosen) Dot(context, chosen, true, 5.5);
    }

    private void Piece(DrawingContext context, PictureLinePoint from, PictureLinePoint to, bool selected)
    {
        Point a = ToScreen(from.X, from.Y), b = ToScreen(to.X, to.Y);
        var along = b - a;
        var length = Math.Sqrt(along.X * along.X + along.Y * along.Y);
        if (length > 0)
        {
            var side = new Vector(-along.Y, along.X) / length * Scale / 2;
            var body = new StreamGeometry();
            using (var draw = body.Open())
            {
                draw.BeginFigure(a + side * from.Width, true);
                draw.LineTo(b + side * to.Width);
                draw.LineTo(b - side * to.Width);
                draw.LineTo(a - side * from.Width);
                draw.EndFigure(true);
            }
            context.DrawGeometry(selected ? SelectedLine : Line, null, body);
        }
        context.DrawLine(selected ? SelectedMiddle : Middle, a, b);
    }

    private void Dot(DrawingContext context, PictureLinePoint point, bool selected, double radius) =>
        context.DrawEllipse(selected ? SelectedFill : PointFill, selected ? SelectedStroke : PointStroke, ToScreen(point.X, point.Y), radius, radius);

    // The selected strip comes first: a branch begins at a point of another strip.
    private (int Strip, int Point)? PointAt(Point place, bool others = false)
    {
        (int, int)? found = null;
        var nearest = PointReach;
        foreach (var index in Enumerable.Range(0, _model.Strips.Length).OrderBy(index => index != _model.Strip))
        {
            if (others && index == _model.Strip) continue;
            var points = _model.Strips[index].Points;
            for (var point = 0; point < points.Length; ++point)
            {
                var away = ToScreen(points[point].X, points[point].Y) - place;
                var distance = Math.Sqrt(away.X * away.X + away.Y * away.Y);
                if (distance < nearest) (nearest, found) = (distance, (index, point));
            }
        }
        return found;
    }

    private (int Strip, int Piece)? PieceAt(Point place)
    {
        (int, int)? found = null;
        var (x, y) = FromScreen(place);
        var nearest = double.PositiveInfinity;
        for (var index = 0; index < _model.Strips.Length; ++index)
        {
            var (points, closed, _) = _model.Strips[index];
            for (var piece = 0; piece < points.Length - (closed ? 0 : 1); ++piece)
            {
                PictureLinePoint from = points[piece], to = points[(piece + 1) % points.Length];
                var (distance, along) = LineStripsViewModel.Nearest(from, to, x, y);
                var outside = Math.Max(0, distance - (from.Width + (to.Width - from.Width) * along) / 2) * Scale;
                if (outside <= LineReach && distance < nearest) (nearest, found) = (distance, (index, piece));
            }
        }
        return found;
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        Focus();
        var place = e.GetPosition(this);
        var pressed = e.GetCurrentPoint(this).Properties;
        e.Handled = true;
        if (PointAt(place) is { } hit)
        {
            _model.Select(hit.Strip, hit.Point);
            if (pressed.IsRightButtonPressed) _model.RemovePoint();
            else if (pressed.IsLeftButtonPressed) Hold(e);
        }
        else if (pressed.IsLeftButtonPressed)
        {
            var piece = PieceAt(place);
            var (x, y) = FromScreen(place);
            if (e.ClickCount != 2)
            {
                if (piece is { } line && line.Strip != _model.Strip) _model.Select(line.Strip, line.Piece);
            }
            else if (piece is { } into ? _model.Insert(into.Strip, into.Piece, x, y) : _model.Continue(x, y)) Hold(e);
        }
    }

    private void Hold(PointerPressedEventArgs e)
    {
        _held = Shown();
        _dragging = true;
        e.Pointer.Capture(this);
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (!_dragging) return;
        var place = e.GetPosition(this);
        var (x, y) = PointAt(place, others: true) is { } at && _model.Strips[at.Strip].Points[at.Point] is var point ? (point.X, point.Y) : FromScreen(place);
        _model.Drag(x, y);
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (!_dragging) return;
        e.Pointer.Capture(null);
        e.Handled = true;
        Release();
    }

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        base.OnPointerCaptureLost(e);
        Release();
    }

    private void Release()
    {
        if (!_dragging) return;
        _dragging = false;
        _held = null;
        _model.Commit();
        InvalidateVisual();
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        var step = e.KeyModifiers.HasFlag(KeyModifiers.Shift) ? .05f : .005f;
        (float X, float Y)? move = e.Key switch { Key.Left => (-step, 0), Key.Right => (step, 0), Key.Up => (0, -step), Key.Down => (0, step), _ => null };
        // Delete stays here also when nothing can go: the graph would remove the node.
        if (e.Key is Key.Delete or Key.Back) _model.RemovePoint();
        else if (move is { } by && _model.SelectedPoint is { } point)
        {
            _model.Drag(point.X + by.X, point.Y + by.Y);
            _model.Commit();
        }
        else return;
        e.Handled = true;
    }
}
