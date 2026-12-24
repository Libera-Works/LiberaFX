using Avalonia;
using Avalonia.Media;
using LiberaFx.Services.PointSets;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

/// <summary>The small picture of a Point Set (#106, #363): its points as dots, those of a spline joined by a line, and the edges of a shape with a few points.</summary>
internal static class PointPicture
{
    private const double Margin = 4, Dot = 1;
    private static readonly IBrush Colour = new Avalonia.Media.Immutable.ImmutableSolidColorBrush(Color.FromRgb(120, 200, 255));

    /// <summary>The background that the colour of the points is made for.</summary>
    public static IBrush Background { get; } = new Avalonia.Media.Immutable.ImmutableSolidColorBrush(Color.FromRgb(16, 18, 24));

    /// <summary>Icons and words in the place of a picture.</summary>
    public static IBrush Quiet { get; } = new Avalonia.Media.Immutable.ImmutableSolidColorBrush(Color.FromRgb(200, 205, 216));

    /// <summary>The points fitted into a picture of this size, or null without points.</summary>
    public static IImage? Create(PointSetStats stats, double width, double height)
    {
        if (Places(stats, width, height) is not { Length: > 0 } places) return null;
        var geometry = new StreamGeometry();
        using (var draw = geometry.Open())
        {
            if (stats.IsPath)
            {
                var starts = stats.Starts.ToHashSet();
                draw.BeginFigure(places[0], isFilled: false);
                for (var point = 1; point < places.Length; point++)
                    if (starts.Contains(point))
                    {
                        draw.EndFigure(false);
                        draw.BeginFigure(places[point], isFilled: false);
                    }
                    else draw.LineTo(places[point]);
                draw.EndFigure(false);
            }
            else
                foreach (var place in places)
                {
                    draw.BeginFigure(place + new Vector(-Dot, 0), isFilled: true);
                    draw.ArcTo(place + new Vector(Dot, 0), new(Dot, Dot), 0, false, SweepDirection.Clockwise);
                    draw.ArcTo(place + new Vector(-Dot, 0), new(Dot, Dot), 0, false, SweepDirection.Clockwise);
                    draw.EndFigure(true);
                }
        }
        var edges = new StreamGeometry();
        using (var draw = edges.Open())
            foreach (var (from, to) in places.Length == stats.Sample.Length / 3 ? stats.Edges : []) // else a point was no number
            {
                draw.BeginFigure(places[from], isFilled: false);
                draw.LineTo(places[to]);
                draw.EndFigure(false);
            }
        return new DrawingImage(new DrawingGroup
        {
            Children =
            {
                // The empty border belongs to the picture: without it a flat shape would be stretched to its full height.
                new GeometryDrawing { Geometry = new RectangleGeometry(new Rect(0, 0, width, height)), Brush = Brushes.Transparent },
                new GeometryDrawing { Geometry = edges, Pen = new Pen(Colour, .75) },
                stats.IsPath ? new GeometryDrawing { Geometry = geometry, Pen = new Pen(Colour, 1.5, lineJoin: PenLineJoin.Round) }
                    : new GeometryDrawing { Geometry = geometry, Brush = Colour }
            }
        });
    }

    /// <summary>Where the points are in the picture: a shape that is flat towards the viewer is seen from the front, every other one
    /// turned by 30 degrees and from 20 degrees above, so that a box is a box and a circle on the ground is no line.</summary>
    internal static Point[] Places(PointSetStats stats, double width, double height)
    {
        var orbit = PointSetCardStats.IsFlat(stats.Sample, 3, 2) ? new EffectOrbit(turn: 0, pitch: 0) : new EffectOrbit(turn: Math.PI / 6, pitch: Math.PI / 9);
        var points = Enumerable.Range(0, stats.Sample.Length / 3)
            .Select(point => Seen(stats.Sample[point * 3], stats.Sample[point * 3 + 1], stats.Sample[point * 3 + 2]))
            .Where(point => double.IsFinite(point.X) && double.IsFinite(point.Y)).ToArray();
        if (points.Length == 0) return [];
        var (left, right) = (points.Min(point => point.X), points.Max(point => point.X));
        var (bottom, top) = (points.Min(point => point.Y), points.Max(point => point.Y));
        var scale = Math.Min((width - 2 * Margin) / Math.Max(right - left, 1e-6), (height - 2 * Margin) / Math.Max(top - bottom, 1e-6));
        Point Seen(double x, double y, double z)
        {
            var (right, up, _) = orbit.Project(x, y, z);
            return new(right, up);
        }
        return [.. points.Select(point => new Point(width / 2 + (point.X - (left + right) / 2) * scale, height / 2 - (point.Y - (bottom + top) / 2) * scale))];
    }
}
