namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// Cuts the faces with more than three corners into triangles, for every reader. A reader writes such a face as a fan from its first
/// corner and notes where it stands. When all points are known, a fan that is wrong (a hollow face) is replaced by ears: corners whose
/// triangle lies inside the face and holds no other corner. Both ways give the same number of triangles, so nothing moves.
/// Triangles that all turn the way of their face, and together have its corners around them, cover it once and nothing else: that is what
/// both ways check, so a face that is not reported is right.
/// </summary>
public static class FaceCut
{
    /// <summary>The fan of a face: its first triangle in the list, counted in indices, and its corners.</summary>
    public readonly record struct Fan(int Start, int Corners);

    // How many corners all faces of a file together may be compared with. A face of a damaged file can have millions of corners.
    private const long MostSteps = 100_000_000;

    /// <summary>
    /// Replaces the fans that leave their face. Returns the faces that could not be cut for sure, because they cross themselves or have
    /// far too many corners: they keep their fan.
    /// </summary>
    public static int Repair(List<int> triangles, List<Fan> fans, double[] positions)
    {
        var (unsure, steps) = (0, MostSteps);
        foreach (var fan in fans)
        {
            var corners = new int[fan.Corners];
            (corners[0], corners[1]) = (triangles[fan.Start], triangles[fan.Start + 1]);
            for (var i = 2; i < corners.Length; i++) corners[i] = triangles[fan.Start + (i - 2) * 3 + 2];
            var (x, y, least) = Flat(corners, positions);
            if (IsWhole(x, y, least)) continue;
            if (Ears(x, y, least, ref steps) is not { } cut) { unsure++; continue; }
            for (var i = 0; i < cut.Count; i++) triangles[fan.Start + i] = corners[cut[i]];
        }
        return unsure;
    }

    // The face as seen from its outside, from the side where it is largest, and the area below which a triangle counts as nothing.
    private static (double[] X, double[] Y, double Least) Flat(int[] corners, double[] positions)
    {
        double At(int corner, int lane) => positions[corners[corner] * 3 + lane] - positions[corners[0] * 3 + lane];
        var normal = new double[3];
        for (var i = 0; i < corners.Length; i++)
        {
            var next = (i + 1) % corners.Length;
            for (var lane = 0; lane < 3; lane++)
            {
                var (a, b) = ((lane + 1) % 3, (lane + 2) % 3);
                normal[lane] += At(i, a) * At(next, b) - At(i, b) * At(next, a);
            }
        }
        var (size, area) = (0d, 0d);
        for (var i = 1; i < corners.Length; i++)
            for (var lane = 0; lane < 3; lane++)
            {
                size = Math.Max(size, Math.Abs(At(i, lane)));
                var (a, b) = ((lane + 1) % 3, (lane + 2) % 3);
                if (i > 1) area = Math.Max(area, Math.Abs(At(i - 1, a) * At(i, b) - At(i - 1, b) * At(i, a)));
            }
        var least = size * size * 1e-12;
        var axis = 0;
        for (var lane = 1; lane < 3; lane++) if (Math.Abs(normal[lane]) > Math.Abs(normal[axis])) axis = lane;
        var (right, up) = normal[axis] < 0 ? ((axis + 2) % 3, (axis + 1) % 3) : ((axis + 1) % 3, (axis + 2) % 3);
        double[] x = new double[corners.Length], y = new double[corners.Length];
        for (var i = 0; i < corners.Length; i++) (x[i], y[i]) = (At(i, right), At(i, up));
        // A face whose two halves take each other away has no outside; nothing compares with a number that is none.
        return (x, y, Math.Abs(normal[axis]) <= least && area > least ? double.NaN : least);
    }

    // Twice the area of a triangle; above zero when it turns to the left.
    private static double Area(double[] x, double[] y, int a, int b, int c) => (x[b] - x[a]) * (y[c] - y[a]) - (y[b] - y[a]) * (x[c] - x[a]);

    // A fan is right when none of its triangles is turned over, and it does not go around its first corner more than once.
    private static bool IsWhole(double[] x, double[] y, double least)
    {
        var angle = 0d;
        for (var i = 2; i < x.Length; i++)
        {
            var area = Area(x, y, 0, i - 1, i);
            if (!(area >= -least)) return false;
            if (area > least) angle += Math.Atan2(area, x[i - 1] * x[i] + y[i - 1] * y[i]); // corner 0 is the zero
        }
        return angle < 2 * Math.PI + 1e-6;
    }

    private static List<int>? Ears(double[] x, double[] y, double least, ref long steps)
    {
        var count = x.Length;
        int[] next = new int[count], before = new int[count];
        for (var i = 0; i < count; i++) (next[i], before[i]) = ((i + 1) % count, (i + count - 1) % count);
        var cut = new List<int>((count - 2) * 3);
        var (corner, left, failed) = (0, count, 0);
        while (left > 3)
        {
            var (a, c) = (before[corner], next[corner]);
            var area = Area(x, y, a, corner, c);
            // A corner on the line between its neighbours takes nothing away. It goes first, so that no ear ends on it.
            var ear = Math.Abs(area) <= least || area > least && IsFree(x, y, least, next, a, corner, c, ref steps);
            if (--steps < 0) return null;
            if (!ear)
            {
                if (++failed >= left) return null;
                corner = c;
                continue;
            }
            cut.AddRange([a, corner, c]);
            (next[a], before[c]) = (c, a);
            // Not the next corner but the one after it: ears all around make better triangles than a fan from one corner.
            (corner, left, failed) = (next[c], left - 1, 0);
        }
        if (!(Area(x, y, before[corner], corner, next[corner]) >= -least)) return null;
        cut.AddRange([before[corner], corner, next[corner]]);
        return cut;
    }

    // Whether the triangle a b c can be taken away: no other corner lies in it or on its new side a c, and no side crosses that one.
    // Corners at the same place as a, b or c do not count: a face with a hole goes to the hole and back through the same two points.
    private static bool IsFree(double[] x, double[] y, double least, int[] next, int a, int b, int c, ref long steps)
    {
        for (var p = c; p != a; p = next[p])
        {
            if (--steps < 0) return false;
            var side = p == c ? 0 : Area(x, y, a, c, p);
            var q = next[p];
            var nextSide = q == a ? 0 : Area(x, y, a, c, q);
            // Inside is to the left of a b, of b c and of c a; a c looks the other way.
            if (side <= least && !Same(p, a) && !Same(p, b) && !Same(p, c) && Area(x, y, a, b, p) > least && Area(x, y, b, c, p) > least) return false;
            if ((side > least && nextSide < -least || side < -least && nextSide > least) &&
                Area(x, y, p, q, a) * Area(x, y, p, q, c) < 0) return false;
        }
        return true;

        bool Same(int p, int q) => x[p] == x[q] && y[p] == y[q];
    }
}
