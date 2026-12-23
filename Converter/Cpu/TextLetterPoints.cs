namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The points of one letter (#116), in 1/4096 of the size, from its base line. Only + - * / and square roots: the same bits on
/// every system.
/// </summary>
internal sealed class TextLetterPoints
{
    /// <summary>A point on an outline has the way out of the letter as its normal and a place along its curve; an inner one has neither (curve -1).</summary>
    public readonly record struct Point(double X, double Y, double OutX, double OutY, double Along, int Curve);

    private readonly record struct Side(double X0, double Y0, double X1, double Y1, double Length, bool Corner); // Corner: the outline turns where it begins

    /// <summary>Two rows, half a step aside, stand so far apart that three neighbours have equal distances: half the square root of three.</summary>
    internal const double RowStep = 0.8660254037844386;
    /// <summary>Inner points keep this part of the spacing from an outline that also has points.</summary>
    private const double Clear = 0.6;
    /// <summary>A curve is cut until the straight parts are this near to it.</summary>
    private const double Flat = 2;
    /// <summary>Which side of a line is the letter is asked this far beside it.</summary>
    private const double Beside = 1.5;

    private readonly List<Side[]> _curves = [];
    public List<Point> Points { get; } = [];
    /// <summary>Two places in <see cref="Points"/> for each straight part between neighbours on an outline.</summary>
    public List<int> Lines { get; } = [];
    public double MinX { get; private set; } = double.PositiveInfinity;
    public double MinY { get; private set; } = double.PositiveInfinity;
    public double MaxX { get; private set; } = double.NegativeInfinity;
    public double MaxY { get; private set; } = double.NegativeInfinity;
    /// <summary>The length of all curves together, and the area inside.</summary>
    public double Outline { get; }
    public double Area { get; }
    public int Curves => _curves.Count;
    public bool Empty => _curves.Count == 0;

    public TextLetterPoints(TextCurves.Letter letter)
    {
        var area = 0.0;
        foreach (var knots in letter.Curves)
        {
            var sides = new List<Side>();
            var (x, y) = ((double)knots[0].X, (double)knots[0].Y);
            var corner = false;
            void To(double toX, double toY)
            {
                var length = Math.Sqrt((toX - x) * (toX - x) + (toY - y) * (toY - y));
                if (length == 0) return;
                sides.Add(new(x, y, toX, toY, length, corner));
                corner = false;
                area += x * toY - toX * y;
                (x, y) = (toX, toY);
            }
            for (var i = 0; i < knots.Count; i++)
            {
                var (from, to) = (knots[i], knots[(i + 1) % knots.Count]);
                corner |= Turns(knots[(i + knots.Count - 1) % knots.Count], from, to);
                if (from is { LeaveX: 0, LeaveY: 0 } && to is { ArriveX: 0, ArriveY: 0 }) { To(to.X, to.Y); continue; }
                double x0 = from.X, y0 = from.Y, x1 = x0 + from.LeaveX, y1 = y0 + from.LeaveY, x3 = to.X, y3 = to.Y, x2 = x3 + to.ArriveX, y2 = y3 + to.ArriveY;
                var bend = Math.Max(Bend(x0, y0, x1, y1, x2, y2), Bend(x1, y1, x2, y2, x3, y3));
                var cuts = (int)Math.Clamp(Math.Ceiling(Math.Sqrt(3 * bend / (4 * Flat))), 1, 64);
                for (var cut = 1; cut < cuts; cut++)
                {
                    var t = (double)cut / cuts;
                    var u = 1 - t;
                    To(u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3,
                        u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3);
                }
                To(x3, y3);
            }
            if (sides.Count < 2) continue; // all knots in one place
            _curves.Add([.. sides]);
            foreach (var side in sides)
            {
                Outline += side.Length;
                (MinX, MaxX) = (Math.Min(MinX, side.X0), Math.Max(MaxX, side.X0));
                (MinY, MaxY) = (Math.Min(MinY, side.Y0), Math.Max(MaxY, side.Y0));
            }
        }
        Area = Math.Abs(area) / 2;
    }

    // More than 15 degrees at once in the knot `at`; less is a round line that was rounded.
    private static bool Turns(TextCurves.Knot before, TextCurves.Knot at, TextCurves.Knot after)
    {
        var (inX, inY) = at is { ArriveX: 0, ArriveY: 0 } ? (at.X - before.X - before.LeaveX, at.Y - before.Y - before.LeaveY) : (-at.ArriveX, -at.ArriveY);
        var (outX, outY) = at is { LeaveX: 0, LeaveY: 0 } ? (after.X + after.ArriveX - at.X, after.Y + after.ArriveY - at.Y) : (at.LeaveX, at.LeaveY);
        double one = Math.Sqrt((double)inX * inX + (double)inY * inY), two = Math.Sqrt((double)outX * outX + (double)outY * outY);
        return (double)inX * outX + (double)inY * outY < 0.9659258262890683 * one * two;
    }

    private static double Bend(double x0, double y0, double x1, double y1, double x2, double y2)
    {
        var (x, y) = (x0 - 2 * x1 + x2, y0 - 2 * y1 + y2);
        return Math.Sqrt(x * x + y * y);
    }

    /// <summary>Inside by the winding number, the rule of fonts: parts of a letter may lie on each other.</summary>
    private bool Inside(double x, double y)
    {
        var turns = 0;
        foreach (var curve in _curves)
            foreach (var side in curve)
            {
                if (side.Y0 <= y == side.Y1 <= y) continue;
                var left = (side.X1 - side.X0) * (y - side.Y0) - (x - side.X0) * (side.Y1 - side.Y0);
                if (side.Y0 <= y) { if (left > 0) turns++; }
                else if (left < 0) turns--;
            }
        return turns != 0;
    }

    /// <summary>The way out of the letter at a place on a side, or null where the line lies inside another part of the letter.</summary>
    private (double X, double Y)? Out(in Side side, double along)
    {
        var edge = Math.Min(4, side.Length / 2); // right at a corner the next side would answer
        var at = Math.Clamp(along, edge, side.Length - edge) / side.Length;
        var (x, y) = (side.X0 + (side.X1 - side.X0) * at, side.Y0 + (side.Y1 - side.Y0) * at);
        var (nx, ny) = ((side.Y0 - side.Y1) / side.Length, (side.X1 - side.X0) / side.Length);
        var (left, right) = (Inside(x + nx * Beside, y + ny * Beside), Inside(x - nx * Beside, y - ny * Beside));
        return left && right ? null : left ? (-nx, -ny) : (nx, ny);
    }

    /// <summary>
    /// Points round each curve, as many as fit at this distance: one in every corner, and between two corners at equal distances,
    /// the next one always where the distance is longest. A curve without corners has all at equal distances from its first knot on.
    /// </summary>
    public void AddOutline(double spacing)
    {
        for (var number = 0; number < _curves.Count; number++)
        {
            var corner = Array.FindIndex(_curves[number], side => side.Corner);
            Side[] curve = corner > 0 ? [.. _curves[number][corner..], .. _curves[number][..corner]] : _curves[number];
            var length = 0.0;
            foreach (var side in curve) length += side.Length;
            var count = (int)Math.Max(3, Math.Floor(length / spacing + 0.5));
            var places = Places(curve, length, count);
            count = places.Length;
            var (index, passed, first, before) = (0, 0.0, -1, -1);
            for (var i = 0; i < count; i++)
            {
                var place = places[i];
                while (index < curve.Length - 1 && passed + curve[index].Length <= place) passed += curve[index++].Length;
                var side = curve[index];
                var along = Math.Min(place - passed, side.Length);
                var now = -1;
                if (Out(side, along) is { } way)
                {
                    now = Points.Count;
                    var at = along / side.Length;
                    Points.Add(new(side.X0 + (side.X1 - side.X0) * at, side.Y0 + (side.Y1 - side.Y0) * at, way.X, way.Y, place / length, number));
                    if (before >= 0) Lines.AddRange([before, now]);
                }
                if (i == 0) first = now;
                before = now;
            }
            if (first >= 0 && before >= 0) Lines.AddRange([before, first]);
        }
    }

    private static double[] Places(Side[] curve, double length, int count)
    {
        var starts = new List<double>();
        var passed = 0.0;
        foreach (var side in curve)
        {
            if (side.Corner) starts.Add(passed);
            passed += side.Length;
        }
        if (starts.Count == 0) return [.. Enumerable.Range(0, count).Select(i => length * i / count)];
        double Part(int i) => (i + 1 < starts.Count ? starts[i + 1] : length) - starts[i];
        var points = new int[starts.Count];
        var longest = new PriorityQueue<int, (double Gap, int Part)>();
        for (var i = 0; i < points.Length; i++)
        {
            points[i] = 1;
            longest.Enqueue(i, (-Part(i), i));
        }
        for (var left = count - points.Length; left > 0; left--)
        {
            var i = longest.Dequeue();
            points[i]++;
            longest.Enqueue(i, (-Part(i) / points[i], i));
        }
        return [.. points.SelectMany((of, i) => Enumerable.Range(0, of).Select(k => starts[i] + Part(i) * k / of))];
    }

    /// <summary>Rows of points from top to bottom, every second one half a step aside, in the middle of the letter's box.</summary>
    public void AddFill(double spacing, bool clearOfOutline)
    {
        var step = spacing * RowStep;
        var (width, height) = (MaxX - MinX, MaxY - MinY);
        var rows = (int)Math.Max(1, Math.Floor(height / step));
        var columns = (int)Math.Max(1, Math.Floor(width / spacing));
        var (top, left) = (MaxY - (height - (rows - 1) * step) / 2, MinX + (width - (columns - 1) * spacing) / 2);
        for (var row = 0; row < rows; row++)
            for (var column = 0; column <= columns; column++)
            {
                var (x, y) = (left + (column - (row % 2) * 0.5) * spacing, top - row * step);
                if (Inside(x, y) && (!clearOfOutline || IsClear(x, y, spacing * Clear))) Points.Add(new(x, y, 0, 0, 0, -1));
            }
    }

    private bool IsClear(double x, double y, double distance)
    {
        foreach (var curve in _curves)
            foreach (var side in curve)
            {
                var (dx, dy) = (side.X1 - side.X0, side.Y1 - side.Y0);
                var at = Math.Clamp(((x - side.X0) * dx + (y - side.Y0) * dy) / (side.Length * side.Length), 0, 1);
                var (offX, offY) = (side.X0 + dx * at - x, side.Y0 + dy * at - y);
                if (offX * offX + offY * offY < distance * distance && Out(side, at * side.Length) is not null) return false;
            }
        return true;
    }
}
