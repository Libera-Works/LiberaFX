using LiberaFx.Models.Graph;
using Piece = LiberaFx.Converter.Cpu.PictureLineTable.Piece;
using Point = LiberaFx.Converter.Cpu.PictureLineTable.Point;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The pieces of a strip with sharp corners. Two pieces share the line that halves the angle of their corner. Where a piece is too short for that,
/// its sides would cross and leave a hole (#535). Such a corner is tight: on its inner side each piece goes straight to its own end, so the two lie on
/// each other, and only what no other piece of the turn covers is an edge.
/// </summary>
internal static class PictureLineOutline
{
    /// <summary>A sharp corner reaches this many half widths at most: corners of less than 29 degrees are cut.</summary>
    private const double LongestCorner = 4;
    private const double Same = 1e-9; // a place on an edge is not inside
    private const double Shortest = 1e-7; // an edge, in pictures

    /// <summary>Shared: left and right on the halving line. Into, OutOf: straight across the piece that ends here and the one that starts here.</summary>
    private sealed record Corner((Point Left, Point Right) Shared, (Point Left, Point Right) Into, (Point Left, Point Right) OutOf, bool TurnsLeft, bool Back, bool End)
    {
        public bool Tight { get; set; }

        public (Point Left, Point Right) Of((Point Left, Point Right) own) =>
            !Tight ? Shared : Back ? own : TurnsLeft ? (own.Left, Shared.Right) : (Shared.Left, own.Right);
    }

    public static IEnumerable<Piece> Pieces(Point[] at, PictureLinePoint[] points, PictureLineStrip strip, int index)
    {
        var count = at.Length - (strip.Closed ? 0 : 1);
        int Next(int piece) => (piece + 1) % at.Length;
        var corners = at.Select((place, here) => Turn(here > 0 || strip.Closed ? at[(here + at.Length - 1) % at.Length] : null, place,
            here < at.Length - 1 || strip.Closed ? at[Next(here)] : null, points[here].Width * .5)).ToArray();
        Piece Whole(int piece)
        {
            var (from, to) = (corners[piece].Of(corners[piece].OutOf), corners[Next(piece)].Of(corners[Next(piece)].Into));
            var ends = strip.Closed ? 0 : (piece == 0 ? 1 : 0) + (piece == count - 1 ? 2 : 0);
            return new(from.Left, to.Left, from.Right, to.Right, points[piece].Width * .5, points[Next(piece)].Width * .5, points[piece].Fall, points[Next(piece)].Fall, ends, index, strip.Set);
        }
        // Two corners that fit one by one can be too much for the piece between them: then a side runs backwards. A tight corner makes sides longer only.
        for (var again = true; again;)
        {
            again = false;
            for (var piece = 0; piece < count; ++piece)
            {
                var (whole, along) = (Whole(piece), at[Next(piece)] - at[piece]);
                foreach (var (left, side) in new[] { (true, whole.B - whole.A), (false, whole.D - whole.C) })
                    if (side.Dot(along) <= 0)
                        foreach (var corner in new[] { corners[piece], corners[Next(piece)] })
                            if (!corner.End && !corner.Tight && corner.TurnsLeft == left) corner.Tight = again = true;
            }
        }
        var bodies = Enumerable.Range(0, count).Select(Whole).ToArray();
        var turns = Turns(corners, bodies);
        for (var piece = 0; piece < count; ++piece)
        {
            var (body, turn) = (bodies[piece], turns[piece]);
            if (turn.Count == 1) { yield return body; continue; }
            yield return body with { Ends = 4 };
            (Point From, Point To, double FallFrom, double FallTo)[] edges = [(body.A, body.B, body.FallA, body.FallB), (body.C, body.D, body.FallA, body.FallB)];
            // The end at a tight corner is an edge where the next piece is too short to cover it.
            if ((body.Ends & 1) != 0 || corners[piece].Tight) edges = [.. edges, (body.A, body.C, body.FallA, body.FallA)];
            if ((body.Ends & 2) != 0 || corners[Next(piece)].Tight) edges = [.. edges, (body.B, body.D, body.FallB, body.FallB)];
            foreach (var edge in edges)
                foreach (var (from, to) in Uncovered(edge.From, edge.To, turn, body))
                {
                    var (start, end) = (edge.From + (edge.To - edge.From) * from, edge.From + (edge.To - edge.From) * to);
                    double Fall(double part) => edge.FallFrom + (edge.FallTo - edge.FallFrom) * part;
                    // Both sides are the same line, so nothing is inside.
                    yield return new(start, end, start, end, 0, 0, Fall(from), Fall(to), 0, index, strip.Set);
                }
        }
    }

    /// <summary>For each piece its turn: the pieces that tight corners join, itself among them.</summary>
    private static List<Piece>[] Turns(Corner[] corners, Piece[] bodies)
    {
        // In a closed strip a turn can go on past the last point.
        var first = Math.Max(Array.FindIndex(corners, corner => !corner.Tight), 0);
        var turns = new List<Piece>[bodies.Length];
        List<Piece>? turn = null;
        for (var step = 0; step < bodies.Length; ++step)
        {
            var piece = (first + step) % bodies.Length;
            if (turn is null || !corners[piece].Tight) turn = [];
            turn.Add(bodies[piece]);
            turns[piece] = turn;
        }
        return turns;
    }

    /// <summary>The corner at a point: straight across the line at an end, on the line that halves the angle elsewhere.</summary>
    private static Corner Turn(Point? before, Point at, Point? after, double half)
    {
        var (into, outOf) = (before is { } from ? at - from : (Point?)null, after is { } to ? to - at : (Point?)null);
        var first = into ?? outOf!.Value;
        var second = outOf ?? first;
        var (a, b) = (first.Side * (1 / first.Length), second.Side * (1 / second.Length));
        var (across, next) = ((at + a * half, at - a * half), (at + b * half, at - b * half));
        if (into is null || outOf is null) return new(across, across, across, false, false, true);
        var middle = a + b;
        // Straight back: no line halves the angle.
        if (middle.Length < 1e-6) return new(across, across, next, false, true, false) { Tight = true };
        middle *= 1 / middle.Length;
        var stretch = 1 / Math.Max(middle.Dot(a), 1e-6);
        var reach = middle * (Math.Min(stretch, LongestCorner) * half);
        // How far the corner goes back on both pieces: to the shared place on the inner side, and to where the other piece's straight end would stand.
        var back = half * Math.Max(Math.Sqrt(Math.Max(stretch * stretch - 1, 0)), (b - a * a.Dot(b)).Length);
        var fits = back <= Math.Min(first.Length, second.Length);
        return new((at + reach, at - reach), across, next, first.X * second.Y - first.Y * second.X < 0, false, false) { Tight = !fits };
    }

    /// <summary>The parts of a line, each from 0 to 1 along it, that lie inside none of the pieces but its own.</summary>
    private static List<(double From, double To)> Uncovered(Point from, Point to, List<Piece> pieces, Piece own)
    {
        var parts = new List<(double From, double To)> { (0, 1) };
        var length = (to - from).Length;
        foreach (var piece in pieces)
        {
            if (parts.Count == 0) break;
            if (ReferenceEquals(piece, own)) continue;
            var (low, high) = Inside(from, to, piece);
            if (high - low <= Same) continue;
            var left = new List<(double, double)>();
            foreach (var part in parts)
            {
                if (high <= part.From || low >= part.To) { left.Add(part); continue; }
                if (low > part.From) left.Add((part.From, low));
                if (high < part.To) left.Add((high, part.To));
            }
            parts = left;
        }
        parts.RemoveAll(part => (part.To - part.From) * length <= Shortest);
        return parts;
    }

    // Where the line is on the inner side of all four edges of a piece.
    private static (double Low, double High) Inside(Point from, Point to, Piece piece)
    {
        ReadOnlySpan<Point> ring = [piece.A, piece.B, piece.D, piece.C];
        var (left, right) = (Math.Min(from.X, to.X), Math.Max(from.X, to.X));
        if (Math.Max(Math.Max(ring[0].X, ring[1].X), Math.Max(ring[2].X, ring[3].X)) <= left || Math.Min(Math.Min(ring[0].X, ring[1].X), Math.Min(ring[2].X, ring[3].X)) >= right && right > left)
            return (1, 0);
        static double Cross(Point a, Point b) => a.X * b.Y - a.Y * b.X;
        var area = 0.0;
        for (var at = 0; at < 4; ++at) area += Cross(ring[at], ring[(at + 1) % 4]);
        if (Math.Abs(area) < 1e-14) return (1, 0);
        var (low, high) = (0.0, 1.0);
        for (var at = 0; at < 4; ++at)
        {
            var edge = ring[(at + 1) % 4] - ring[at];
            if (edge.Length < 1e-12) continue;
            edge *= Math.Sign(area) / edge.Length;
            var (start, end) = (Cross(edge, from - ring[at]) - Same, Cross(edge, to - ring[at]) - Same);
            if (start <= 0 && end <= 0) return (1, 0);
            if (start < 0) low = Math.Max(low, start / (start - end));
            else if (end < 0) high = Math.Min(high, start / (start - end));
        }
        return (low, high);
    }
}
