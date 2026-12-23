using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The table of a Distance to Lines step (PixelOperation::Lines in LbPixelProgram.h): the strips as pieces with their corners
/// worked out, and a grid of cells, each with the pieces that can decide a distance in it. A piece left out of a cell changes
/// no pixel there: the picture is the one without a grid, only sooner.
/// </summary>
internal static class PictureLineTable
{
    /// <summary>A sharp corner reaches this many half widths at most: corners of less than 29 degrees are cut.</summary>
    private const double LongestCorner = 4;
    // More than the rounding of the shader's 32-bit numbers.
    private const double Margin = 1e-5;

    private readonly record struct Point(double X, double Y)
    {
        public static Point operator +(Point a, Point b) => new(a.X + b.X, a.Y + b.Y);
        public static Point operator -(Point a, Point b) => new(a.X - b.X, a.Y - b.Y);
        public static Point operator *(Point a, double by) => new(a.X * by, a.Y * by);
        public double Dot(Point b) => X * b.X + Y * b.Y;
        public double Length => Math.Sqrt(Dot(this));
        public Point Side => new(Y, -X);
    }

    /// <summary>
    /// Sharp: the left side from A to B and the right one from C to D. Round: the middle line from A to B, and the radii.
    /// Ends: 1 the start is open, 2 the end is.
    /// </summary>
    private sealed record Piece(Point A, Point B, Point C, Point D, double RadiusA, double RadiusB, double FallA, double FallB, int Ends, int Strip, int Set);

    /// <summary>Cells a side. Measured (#405, docs/design/procedural-textures-2.md): with these a pixel tests 24 pieces or fewer in a tree of 1,300.</summary>
    public static int Cells(int pieces) => pieces <= 16 ? 8 : pieces <= 100 ? 16 : pieces <= 1500 ? 32 : 64;

    public static PixelRow[] Rows(IReadOnlyList<PictureLineStrip> strips, bool round, float reach, int cells = 0)
    {
        if (LineStripsParameter.Problem(strips) is { } problem) throw new InvalidDataException(problem);
        var pieces = Pieces(strips, round);
        if (pieces.Count == 0) throw new InvalidDataException("A Distance to Lines node has no strips.");
        if (cells == 0) cells = Cells(pieces.Count);
        var lists = Lists(pieces, round, reach, cells);
        var entries = new List<float>();
        var numbers = new List<float> { cells, reach, pieces.Count, lists.Sum(list => list.Length) };
        foreach (var list in lists)
        {
            numbers.Add(entries.Count);
            numbers.Add(list.Length);
            // The pieces of a strip stand together, so the last one closes it.
            for (var at = 0; at < list.Length; ++at)
                entries.Add(list[at] * 2 + (at + 1 == list.Length || pieces[list[at + 1]].Strip != pieces[list[at]].Strip ? 1 : 0));
        }
        void Fill() { while (numbers.Count % 4 != 0) numbers.Add(0); }
        Fill();
        numbers.AddRange(entries);
        Fill();
        foreach (var piece in pieces)
        {
            numbers.AddRange([(float)piece.A.X, (float)piece.A.Y, (float)piece.B.X, (float)piece.B.Y]);
            numbers.AddRange(round ? [(float)piece.RadiusA, (float)piece.RadiusB, 0, 0] : [(float)piece.C.X, (float)piece.C.Y, (float)piece.D.X, (float)piece.D.Y]);
            numbers.AddRange([(float)piece.FallA, (float)piece.FallB, piece.Ends, piece.Set]);
        }
        return [.. numbers.Chunk(4).Select(row => new PixelRow(row[0], row[1], row[2], row[3]))];
    }

    private static List<Piece> Pieces(IReadOnlyList<PictureLineStrip> strips, bool round)
    {
        var result = new List<Piece>();
        for (var index = 0; index < strips.Count; ++index)
        {
            var strip = strips[index];
            // A point at the place of the one before has no direction. With round corners it is a disc of its own width.
            var points = strip.Points.Where((point, at) => round || at == 0 || (point.X, point.Y) != (strip.Points[at - 1].X, strip.Points[at - 1].Y)).ToArray();
            if (!round && strip.Closed && (points[0].X, points[0].Y) == (points[^1].X, points[^1].Y)) points = points[..^1];
            var count = points.Length - (strip.Closed ? 0 : 1);
            Point At(int at) => new(points[at % points.Length].X, points[at % points.Length].Y);
            var corners = round ? [] : Enumerable.Range(0, points.Length).Select(at => Corner(
                at > 0 || strip.Closed ? At(at + points.Length - 1) : null, At(at), at < points.Length - 1 || strip.Closed ? At(at + 1) : null, points[at].Width * .5)).ToArray();
            for (var at = 0; at < count; ++at)
            {
                var next = (at + 1) % points.Length;
                var ends = strip.Closed ? 0 : (at == 0 ? 1 : 0) + (at == count - 1 ? 2 : 0);
                var (from, to) = round ? ((At(at), default), (At(next), default)) : (corners[at], corners[next]);
                result.Add(new(from.Item1, to.Item1, from.Item2, to.Item2, points[at].Width * .5, points[next].Width * .5, points[at].Fall, points[next].Fall, ends, index, strip.Set));
            }
        }
        return result;
    }

    /// <summary>The left and the right edge of a strip at a point: across the line at an end, on the line that halves the angle at a corner.</summary>
    private static (Point Left, Point Right) Corner(Point? before, Point at, Point? after, double half)
    {
        var (into, outOf) = (before is { } from ? at - from : (Point?)null, after is { } to ? to - at : (Point?)null);
        var first = into ?? outOf!.Value;
        var second = outOf ?? first;
        var (a, b) = (first.Side * (1 / first.Length), second.Side * (1 / second.Length));
        var middle = a + b;
        // Straight back: no line halves the angle.
        if (middle.Length < 1e-6) return (at + a * half, at - a * half);
        middle *= 1 / middle.Length;
        var stretch = 1 / Math.Max(middle.Dot(a), 1e-6);
        var outer = Math.Min(stretch, LongestCorner) * half;
        // The inner edge of a short piece does not go past its other end.
        var inner = Math.Min(stretch * half, Math.Sqrt(half * half + Math.Pow(Math.Min(first.Length, second.Length), 2)));
        inner = Math.Min(inner, LongestCorner * half);
        var turnsLeft = first.X * second.Y - first.Y * second.X < 0;
        return (at + middle * (turnsLeft ? inner : outer), at - middle * (turnsLeft ? outer : inner));
    }

    private static double ToLine(Point p, Point a, Point b)
    {
        var along = b - a;
        var t = Math.Clamp((p - a).Dot(along) / Math.Max(along.Dot(along), 1e-18), 0, 1);
        return (p - a - along * t).Length;
    }

    private static bool Crosses(Point p, Point a, Point b) => (a.Y > p.Y) != (b.Y > p.Y) && p.X < a.X + (p.Y - a.Y) * (b.X - a.X) / (b.Y - a.Y);

    // As PixelRoundPiece of PixelInterpreter.lsl, without the place on the piece.
    private static double ToRound(Point p, Piece piece)
    {
        var along = piece.B - piece.A;
        var (size, narrower) = (along.Length, piece.RadiusA - piece.RadiusB);
        var (atA, atB) = (piece.RadiusA - (p - piece.A).Length, piece.RadiusB - (p - piece.B).Length);
        if (size <= Math.Abs(narrower)) return narrower >= 0 ? atA : atB;
        along *= 1 / size;
        var from = p - piece.A;
        var (side, forward, lean) = (Math.Abs(from.X * along.Y - from.Y * along.X), from.Dot(along), narrower / size);
        var straight = Math.Sqrt(1 - lean * lean);
        var place = (forward * straight - side * lean) / (straight * size);
        return place <= 0 ? atA : place >= 1 ? atB : piece.RadiusA - side * straight - forward * lean;
    }

    /// <summary>For each cell the numbers of its pieces, in order. A square of cells is cut into four again and again, and each part asks only the pieces of the whole.</summary>
    private static int[][] Lists(List<Piece> pieces, bool round, double reach, int cells)
    {
        var result = new int[cells * cells][];
        void Cut(int x, int y, int size, int[] of)
        {
            var kept = Kept(pieces, of, round, reach, new((x + size * .5) / cells, (y + size * .5) / cells), size * Math.Sqrt(.5) / cells + Margin);
            if (size == 1) { result[y * cells + x] = kept; return; }
            for (var part = 0; part < 4; ++part) Cut(x + part % 2 * size / 2, y + part / 2 * size / 2, size / 2, kept);
        }
        Cut(0, 0, cells, [.. Enumerable.Range(0, pieces.Count)]);
        return result;
    }

    // The pieces that can decide a distance within `around` of `middle`. A distance changes by no more than the way.
    private static int[] Kept(List<Piece> pieces, int[] of, bool round, double reach, Point middle, double around)
    {
        double Fallen(double distance, double fall) => distance < 0 ? distance * fall : distance;
        // The distance that each set surely has.
        var sure = new double[LineStripsParameter.Sets];
        Array.Fill(sure, -reach);
        if (round)
        {
            var most = new double[of.Length];
            for (var at = 0; at < of.Length; ++at)
            {
                var piece = pieces[of[at]];
                var distance = ToRound(middle, piece);
                most[at] = Fallen(distance + around, Math.Min(piece.FallA, piece.FallB));
                sure[piece.Set] = Math.Max(sure[piece.Set], Fallen(distance - around, Math.Max(piece.FallA, piece.FallB)));
            }
            return [.. of.Where((number, at) => most[at] >= sure[pieces[number].Set] - Margin && most[at] > -reach)];
        }
        // Of each strip here: the largest that its distance to the edge can be, with and without the light fall, and whether it reaches in.
        var strips = new Dictionary<int, (double Outside, double Inside, bool Covers, int Set)>();
        var near = new (double Way, bool Covers)[of.Length];
        for (var at = 0; at < of.Length; ++at)
        {
            var piece = pieces[of[at]];
            var (start, end) = (ToLine(middle, piece.A, piece.C), ToLine(middle, piece.B, piece.D));
            var way = Math.Min(ToLine(middle, piece.A, piece.B), ToLine(middle, piece.C, piece.D));
            if ((piece.Ends & 1) != 0) way = Math.Min(way, start);
            if ((piece.Ends & 2) != 0) way = Math.Min(way, end);
            var covers = Math.Min(way, Math.Min(start, end)) <= around ||
                Crosses(middle, piece.A, piece.B) ^ Crosses(middle, piece.C, piece.D) ^ Crosses(middle, piece.A, piece.C) ^ Crosses(middle, piece.B, piece.D);
            near[at] = (Math.Max(way - around, 0), covers);
            var known = strips.GetValueOrDefault(piece.Strip, (double.MaxValue, double.MaxValue, false, 0));
            strips[piece.Strip] = (Math.Min(known.Item1, (way + around) * Math.Max(piece.FallA, piece.FallB)), Math.Min(known.Item2, way + around), known.Item3 || covers, piece.Set);
        }
        foreach (var strip in strips.Values) sure[strip.Set] = Math.Max(sure[strip.Set], -strip.Outside);
        return [.. of.Where((number, at) =>
        {
            var piece = pieces[number];
            var strip = strips[piece.Strip];
            var outside = near[at].Way * Math.Min(piece.FallA, piece.FallB);
            return near[at].Covers || strip.Covers && near[at].Way <= strip.Inside + Margin || outside <= Math.Min(strip.Outside, -sure[piece.Set]) + Margin && outside < reach;
        })];
    }
}
