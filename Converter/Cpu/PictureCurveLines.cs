using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Native;

namespace LiberaFx.Converter.Cpu;

/// <summary>#467: the curves of a Point Set as the strips of a Distance to Lines node. Core evaluates the curves; this file only fits and thins the lines.</summary>
internal static class PictureCurveLines
{
    /// <summary>A line of the picture is no farther than this from the curve's points, in pictures: a quarter of a pixel at 1,024.</summary>
    public const double Tolerance = 1.0 / 4096;
    // A sample of libera_point_set_curve_preview: the position is its first three numbers. 33 for each part of a curve.
    private const int SampleFloats = 14;

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Preview(float[] knots, uint count, uint type, uint closed, float[]? samples, uint capacity, out uint floats);

    /// <summary>The strips, fitted into the picture with <paramref name="margin"/> on each side; none when nothing of the curves has a length seen from there.</summary>
    public static PictureLineStrip[] Strips(ProceduralCurve curve, PictureLineSource source)
    {
        var lines = new List<((double X, double Y)[] Points, bool Closed, float Width)>();
        var (first, strip) = (0, 0);
        // #657: the lines of a Branches card get thinner from level to level.
        var wide = curve.Parts?.Columns.FirstOrDefault(column => column is { Name: BranchCurves.WidthName, InPart: false })?.Values;
        var partOf = wide is null ? [] : curve.Parts!.Strips.SelectMany((strips, part) => Enumerable.Repeat(part, strips)).ToArray();
        foreach (var (knots, closed) in curve.Strips ?? [(curve.KnotCount, curve.Closed)])
        {
            if (knots > 1) lines.Add((Seen(curve.Knots.AsSpan(first * ProceduralCurve.KnotFloats, knots * ProceduralCurve.KnotFloats).ToArray(), curve.Type, closed, source.SeenFrom), closed,
                source.Width * (wide is null ? 1 : Math.Max(wide[partOf[strip] * 4], 0))));
            first += knots;
            strip++;
        }
        lines.RemoveAll(line => line.Points.Length < 2);
        if (lines.Count == 0) return [];
        var all = lines.SelectMany(line => line.Points).ToArray();
        var (left, right, top, bottom) = (all.Min(at => at.X), all.Max(at => at.X), all.Min(at => at.Y), all.Max(at => at.Y));
        var size = Math.Max(right - left, bottom - top);
        var scale = (1 - 2 * source.Margin) / size;
        PictureLinePoint Placed((double X, double Y) at, float width) =>
            new((float)(.5 + (at.X - (left + right) / 2) * scale), (float)(.5 + (at.Y - (top + bottom) / 2) * scale), width);
        return [.. lines.Select(line => (Points: Thin(line.Points, line.Closed, Tolerance / scale).Select(at => Placed(at, line.Width)).ToArray(), line.Closed))
            // A closed curve seen from its side is a line there and back.
            .Select(line => new PictureLineStrip(line.Points, line.Closed && line.Points.Select(at => (at.X, at.Y)).Distinct().Count() > 2))
            .Where(line => line.Points.Select(at => (at.X, at.Y)).Distinct().Count() > 1)];
    }

    // The effect is left-handed with Y upwards, and v goes down. From the front: against the Z axis' way, as a Text is read.
    private static (double X, double Y)[] Seen(float[] knots, byte type, bool closed, int from)
    {
        var preview = CoreLibrary.Function<Preview>("libera_point_set_curve_preview");
        var count = (uint)(knots.Length / ProceduralCurve.KnotFloats);
        // The first call only tells the size.
        _ = preview(knots, count, type, closed ? 1u : 0u, null, 0, out var floats);
        var samples = new float[floats];
        if (floats == 0 || preview(knots, count, type, closed ? 1u : 0u, samples, floats, out _) is not 0) throw new InvalidDataException("A curve of the Point Set cannot be evaluated.");
        var points = new List<(double X, double Y)>();
        for (var at = 0; at < samples.Length; at += SampleFloats)
        {
            var (x, y, z) = ((double)samples[at], (double)samples[at + 1], (double)samples[at + 2]);
            var point = from switch { PictureLineSource.Side => (z, -y), PictureLineSource.Top => (x, -z), _ => (x, -y) };
            if (points.Count == 0 || points[^1] != point) points.Add(point);
        }
        if (closed && points.Count > 1 && points[^1] == points[0]) points.RemoveAt(points.Count - 1);
        return [.. points];
    }

    /// <summary>The points that the line needs: every point left out is within <paramref name="tolerance"/> of the line that is left (Douglas-Peucker).</summary>
    private static (double X, double Y)[] Thin((double X, double Y)[] points, bool closed, double tolerance)
    {
        var line = closed ? [.. points, points[0]] : points;
        var kept = new bool[line.Length];
        kept[0] = kept[^1] = true;
        var parts = new Stack<(int From, int To)>();
        parts.Push((0, line.Length - 1));
        while (parts.TryPop(out var part))
        {
            var (farthest, at) = (tolerance, -1);
            for (var index = part.From + 1; index < part.To; ++index)
                if (Away(line[index], line[part.From], line[part.To]) is var away && away > farthest) (farthest, at) = (away, index);
            if (at < 0) continue;
            kept[at] = true;
            parts.Push((part.From, at));
            parts.Push((at, part.To));
        }
        return [.. line.Where((_, index) => kept[index] && (!closed || index < points.Length))];
    }

    private static double Away((double X, double Y) point, (double X, double Y) from, (double X, double Y) to)
    {
        var (x, y) = (to.X - from.X, to.Y - from.Y);
        var length = x * x + y * y;
        var along = length > 0 ? Math.Clamp(((point.X - from.X) * x + (point.Y - from.Y) * y) / length, 0, 1) : 0;
        return Math.Sqrt(Math.Pow(point.X - from.X - x * along, 2) + Math.Pow(point.Y - from.Y - y * along, 2));
    }
}
