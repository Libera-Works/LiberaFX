using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>#467: edits the strips of a Distance to Lines node. <see cref="Committed"/> comes once for each edit; the owner makes the undo step.</summary>
public sealed class LineStripsViewModel : ViewModelBase
{
    private PictureLineStrip[] _strips;
    private PictureLineStrip[] _committed;

    public LineStripsViewModel(PictureLineStrip[] strips)
    {
        _strips = _committed = strips;
        Point = Math.Max(0, (SelectedStrip?.Points.Length ?? 1) - 1); // a line is drawn on from its end
    }

    public event Action<PictureLineStrip[]>? Committed;
    /// <summary>The strips or the selection are other ones, also in the middle of a drag.</summary>
    public event Action? Changed;

    /// <summary>The strips. Set from outside, for example after undo, they keep the selection where it still exists.</summary>
    public PictureLineStrip[] Strips
    {
        get => _strips;
        set
        {
            if (Same(value, _committed) && Same(value, _strips)) return;
            _strips = _committed = value;
            Select(Strip, Point);
        }
    }

    public int Strip { get; private set; }
    public int Point { get; private set; }
    public PictureLineStrip? SelectedStrip => Strip < _strips.Length ? _strips[Strip] : null;
    public PictureLinePoint? SelectedPoint => SelectedStrip is { } strip && Point < strip.Points.Length ? strip.Points[Point] : null;

    public void Select(int strip, int point)
    {
        Strip = Math.Clamp(strip, 0, Math.Max(0, _strips.Length - 1));
        Point = Math.Clamp(point, 0, Math.Max(0, (SelectedStrip?.Points.Length ?? 1) - 1));
        Changed?.Invoke();
    }

    /// <summary>Moves the selected point and keeps the edit open, until <see cref="Commit"/>.</summary>
    public void Drag(float x, float y)
    {
        if (SelectedPoint is not { } point) return;
        Put(point with { X = Place(x), Y = Place(y) });
        Changed?.Invoke();
    }

    /// <summary>Ends an edit. Strips that cannot be drawn go back to what they were.</summary>
    public bool Commit()
    {
        if (Same(_strips, _committed)) return false;
        if (LineStripsParameter.Problem(_strips) is not null)
        {
            _strips = _committed;
            Select(Strip, Point);
            return false;
        }
        _committed = _strips;
        Changed?.Invoke();
        Committed?.Invoke(_strips);
        return true;
    }

    public bool SetPoint(PictureLinePoint point)
    {
        if (SelectedPoint is null) return false;
        Put(point);
        return Commit();
    }

    public bool SetClosed(bool closed) => SelectedStrip is { } strip && Apply(Replaced(strip with { Closed = closed }), Strip, Point);
    public bool SetSet(int set) => SelectedStrip is { } strip && Apply(Replaced(strip with { Set = set }), Strip, Point);

    /// <summary>A point in the piece that begins at point <paramref name="piece"/>, with the width that the strip has there.</summary>
    public bool Insert(int strip, int piece, float x, float y)
    {
        var points = _strips[strip].Points;
        PictureLinePoint from = points[piece], to = points[(piece + 1) % points.Length];
        var (_, along) = Nearest(from, to, x, y);
        return Apply(With(strip, [.. points[..(piece + 1)],
            new(Place(x), Place(y), Place(from.Width + (to.Width - from.Width) * along), Place(from.Fall + (to.Fall - from.Fall) * along)), .. points[(piece + 1)..]]), strip, piece + 1);
    }

    /// <summary>The selected strip goes on to this place: from its first point if that one is selected, else from its last. A closed strip gets the point in its nearest piece.</summary>
    public bool Continue(float x, float y)
    {
        if (SelectedStrip is not { } strip) return false;
        var points = strip.Points;
        if (strip.Closed)
            return Insert(Strip, Enumerable.Range(0, points.Length).MinBy(piece => Nearest(points[piece], points[(piece + 1) % points.Length], x, y).Distance), x, y);
        var first = Point == 0;
        var point = (first ? points[0] : points[^1]) with { X = Place(x), Y = Place(y) };
        return Apply(With(Strip, first ? [point, .. points] : [.. points, point]), Strip, first ? 0 : points.Length);
    }

    /// <summary>A new strip that begins at the selected point, as a branch does, and goes towards the middle of the picture.</summary>
    public bool AddStrip()
    {
        var start = SelectedPoint ?? new PictureLinePoint(.5f, .3f, .04f);
        var set = SelectedStrip?.Set ?? 0;
        var width = start.Width > 0 ? start.Width : .02f;
        float dx = .5f - start.X, dy = .5f - start.Y;
        var length = MathF.Sqrt(dx * dx + dy * dy);
        (dx, dy) = length < .05f ? (.2f, .1f) : (dx / length * .2f, dy / length * .2f);
        return Apply([.. _strips, new([start with { Width = width }, new(Place(start.X + dx), Place(start.Y + dy), 0, start.Fall)], false, set)], _strips.Length, 1);
    }

    /// <summary>The last strip stays: a node without lines cannot be drawn.</summary>
    public bool CanRemoveStrip => _strips.Length > 1;
    public bool RemoveStrip() => CanRemoveStrip && Apply([.. _strips.Where((_, index) => index != Strip)], Math.Max(0, Strip - 1), 0);

    /// <summary>Without enough points for a line, the strip goes.</summary>
    public bool RemovePoint()
    {
        if (SelectedStrip is not { } strip) return false;
        PictureLinePoint[] left = [.. strip.Points.Where((_, index) => index != Point)];
        var after = With(Strip, left);
        return LineStripsParameter.Problem(after) is null ? Apply(after, Strip, Math.Max(0, Point - 1)) : RemoveStrip();
    }

    /// <summary>How far a place is from a piece, and where along the piece (0 to 1) it is nearest.</summary>
    internal static (float Distance, float Along) Nearest(PictureLinePoint from, PictureLinePoint to, float x, float y)
    {
        float dx = to.X - from.X, dy = to.Y - from.Y, square = dx * dx + dy * dy;
        var along = square > 0 ? Math.Clamp(((x - from.X) * dx + (y - from.Y) * dy) / square, 0, 1) : 0;
        float ex = x - from.X - dx * along, ey = y - from.Y - dy * along;
        return (MathF.Sqrt(ex * ex + ey * ey), along);
    }

    private bool Apply(PictureLineStrip[] strips, int strip, int point)
    {
        var before = (_strips, Strip, Point);
        _strips = strips;
        (Strip, Point) = (strip, point);
        if (Commit()) return true;
        _strips = before._strips;
        Select(before.Strip, before.Point);
        return false;
    }

    private void Put(PictureLinePoint point) => _strips = With(Strip, [.. SelectedStrip!.Points.Select((item, index) => index == Point ? point : item)]);
    private PictureLineStrip[] Replaced(PictureLineStrip strip) => [.. _strips.Select((item, index) => index == Strip ? strip : item)];
    private PictureLineStrip[] With(int strip, PictureLinePoint[] points) => [.. _strips.Select((item, index) => index == strip ? item with { Points = points } : item)];

    private static float Place(float value) => MathF.Round(value, 3);

    private static bool Same(PictureLineStrip[] a, PictureLineStrip[] b) => ReferenceEquals(a, b) || a.Length == b.Length &&
        a.Zip(b).All(pair => pair.First.Closed == pair.Second.Closed && pair.First.Set == pair.Second.Set && pair.First.Points.AsSpan().SequenceEqual(pair.Second.Points));
}
