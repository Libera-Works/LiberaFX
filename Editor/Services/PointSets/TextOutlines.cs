using LiberaFx.Converter.Cpu;
using SkiaSharp;

namespace LiberaFx.Services.PointSets;

/// <summary>
/// The outlines of a letter as knots (#116, docs/design/text-points.md §4). Many fonts draw a letter from parts that lie on each
/// other. Filled, nobody sees it; a line along the outline would run through the letter. So the parts are joined here.
/// </summary>
internal static class TextOutlines
{
    /// <summary>In 1/4096 of the size: outlines that get shorter by less than this do not lie on each other.</summary>
    private const double Same = 4;
    private const int Pieces = 64;

    private sealed record Contour(IReadOnlyList<TextCurves.Knot> Knots, (double X, double Y)[] Line, double Length, double Area);

    /// <summary>
    /// The curves of a path in the units of <see cref="TextCurves"/>. Parts that lie on each other become one outline, and a hole
    /// stays a hole. A path without such parts gives its curves as they are.
    /// </summary>
    public static IReadOnlyList<IReadOnlyList<TextCurves.Knot>> Read(SKPath path)
    {
        var given = Curves(path);
        if (given.Count == 0) return given;
        path.FillType = SKPathFillType.Winding; // the rule of fonts
        using var simple = path.Simplify();
        if (simple is null) return given;
        var before = given.Select(Measure).ToArray();
        // What a cut leaves over is no part of the letter: narrower than one unit.
        var after = Curves(simple).Select(Measure).Where(contour => Math.Abs(contour.Area) * 2 > contour.Length).ToArray();
        // The outline of the whole is made of pieces of the given ones. A piece is missing exactly where parts lie on each other.
        if (after.Length == 0 || before.Sum(contour => contour.Length) - after.Sum(contour => contour.Length) < Same || !SameBox(before, after)) return given;

        // In the order and the direction of the font, and from its first knot that is still there: the numbers and Along depend on it.
        var places = new Dictionary<(int, int), (int Contour, int Knot)>();
        for (var contour = 0; contour < given.Count; contour++)
            for (var knot = 0; knot < given[contour].Count; knot++) places.TryAdd((given[contour][knot].X, given[contour][knot].Y), (contour, knot));
        var turn = before.Sum(contour => contour.Area) < 0 ? -1 : 1;
        return [.. after.Select(contour =>
        {
            var middle = ((contour.Line[0].X + contour.Line[1].X) / 2, (contour.Line[0].Y + contour.Line[1].Y) / 2);
            var hole = after.Count(other => other != contour && Inside(other.Line, middle)) % 2;
            var knots = contour.Area < 0 == (turn < 0 == (hole == 0)) ? contour.Knots
                : [.. contour.Knots.Reverse().Select(knot => new TextCurves.Knot(knot.X, knot.Y, knot.LeaveX, knot.LeaveY, knot.ArriveX, knot.ArriveY))];
            var ranks = knots.Select(knot => places.GetValueOrDefault((knot.X, knot.Y), (int.MaxValue, 0))).ToArray();
            var first = Array.IndexOf(ranks, ranks.Min());
            return (Rank: ranks[first], Hole: hole, Knots: (IReadOnlyList<TextCurves.Knot>)[.. knots.Skip(first), .. knots.Take(first)]);
        }).OrderBy(item => item.Rank.Item1).ThenBy(item => item.Hole).ThenBy(item => item.Rank.Item2).Select(item => item.Knots)];
    }

    private static Contour Measure(IReadOnlyList<TextCurves.Knot> knots)
    {
        var line = new List<(double X, double Y)>();
        for (var i = 0; i < knots.Count; i++)
        {
            var (from, to) = (knots[i], knots[(i + 1) % knots.Count]);
            line.Add((from.X, from.Y));
            if (from is { LeaveX: 0, LeaveY: 0 } && to is { ArriveX: 0, ArriveY: 0 }) continue;
            for (var piece = 1; piece < Pieces; piece++)
            {
                var t = (double)piece / Pieces;
                var u = 1 - t;
                var (a, b, c, d) = (u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t);
                line.Add((a * from.X + b * (from.X + from.LeaveX) + c * (to.X + to.ArriveX) + d * to.X,
                    a * from.Y + b * (from.Y + from.LeaveY) + c * (to.Y + to.ArriveY) + d * to.Y));
            }
        }
        var (length, area) = (0.0, 0.0);
        for (var i = 0; i < line.Count; i++)
        {
            var (from, to) = (line[i], line[(i + 1) % line.Count]);
            length += Math.Sqrt((to.X - from.X) * (to.X - from.X) + (to.Y - from.Y) * (to.Y - from.Y));
            area += (from.X * to.Y - to.X * from.Y) / 2;
        }
        return new(knots, [.. line], length, area);
    }

    private static bool Inside((double X, double Y)[] line, (double X, double Y) at)
    {
        var inside = false;
        for (var i = 0; i < line.Length; i++)
        {
            var (from, to) = (line[i], line[(i + 1) % line.Length]);
            if (from.Y <= at.Y != to.Y <= at.Y && at.X < from.X + (to.X - from.X) * (at.Y - from.Y) / (to.Y - from.Y)) inside = !inside;
        }
        return inside;
    }

    // Joining takes nothing away from the letter's box. If it does, the path was too much for it, and the font's own curves are better.
    private static bool SameBox(Contour[] before, Contour[] after)
    {
        static double[] Box(Contour[] contours)
        {
            var points = contours.SelectMany(contour => contour.Line).ToArray();
            return [points.Min(point => point.X), points.Min(point => point.Y), points.Max(point => point.X), points.Max(point => point.Y)];
        }
        return Box(before).Zip(Box(after)).All(pair => Math.Abs(pair.First - pair.Second) <= Same);
    }

    public static int Whole(float value) => (int)Math.Clamp(Math.Round((double)value), -(1 << 19), 1 << 19);

    // The parts of a path as knots with handles. A curve with one control point is the cubic one whose handles go two thirds of the way.
    private static List<IReadOnlyList<TextCurves.Knot>> Curves(SKPath path)
    {
        var curves = new List<IReadOnlyList<TextCurves.Knot>>();
        var knots = new List<TextCurves.Knot>();
        var at = default(SKPoint);
        (int X, int Y) Place(SKPoint point) => (Whole(point.X), Whole(-point.Y)); // Y goes down in a picture
        void Start(SKPoint point) { End(); at = point; var (x, y) = Place(point); knots.Add(new(x, y)); }
        void To(SKPoint? leave, SKPoint? arrive, SKPoint end)
        {
            var (x, y) = Place(end);
            var last = knots[^1];
            if (leave is { } l) { var (lx, ly) = Place(l); knots[^1] = last with { LeaveX = lx - last.X, LeaveY = ly - last.Y }; }
            var (ax, ay) = arrive is { } a ? Place(a) : (x, y);
            if (leave is not null || x != last.X || y != last.Y) knots.Add(new(x, y, ax - x, ay - y));
            at = end;
        }
        void Bend(SKPoint control, SKPoint end) => To(new(at.X + (control.X - at.X) * 2 / 3, at.Y + (control.Y - at.Y) * 2 / 3),
            new(end.X + (control.X - end.X) * 2 / 3, end.Y + (control.Y - end.Y) * 2 / 3), end);
        void End()
        {
            // The way back to the start is a part of its own; a curve that ends there arrives at the first knot.
            if (knots.Count > 1 && knots[^1] is var last && last.X == knots[0].X && last.Y == knots[0].Y)
            {
                knots[0] = knots[0] with { ArriveX = last.ArriveX, ArriveY = last.ArriveY };
                knots.RemoveAt(knots.Count - 1);
            }
            if (knots.Count > 1) curves.Add([.. knots]);
            knots.Clear();
        }
        using var parts = path.CreateRawIterator();
        var points = new SKPoint[4];
        for (var part = parts.Next(points); part != SKPathVerb.Done; part = parts.Next(points))
            switch (part)
            {
                case SKPathVerb.Move: Start(points[0]); break;
                case SKPathVerb.Line: To(null, null, points[1]); break;
                case SKPathVerb.Quad: Bend(points[1], points[2]); break;
                case SKPathVerb.Cubic: To(points[1], points[2], points[3]); break;
                case SKPathVerb.Conic:
                    var bends = SKPath.ConvertConicToQuads(points[0], points[1], points[2], parts.ConicWeight(), 1);
                    for (var i = 1; i + 1 < bends.Length; i += 2) Bend(bends[i], bends[i + 1]);
                    break;
                case SKPathVerb.Close: End(); break;
            }
        End();
        return curves;
    }
}
