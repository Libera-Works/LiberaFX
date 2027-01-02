namespace LiberaFx.Converter.Cpu;

/// <summary>The settings of a Branches card.</summary>
public sealed record BranchRule
{
    public const int MaximumLevels = 6;
    public enum Places { Sides, Turn, Random }

    public int Levels { get; init; } = 2;
    public int Count { get; init; } = 6;
    public double From { get; init; }
    public double To { get; init; } = 1;
    public double Angle { get; init; } = 40;
    public Places Around { get; init; }
    /// <summary>Sides: the lines lie in the X and Z of the ground, not in X and Y.</summary>
    public bool Ground { get; init; }
    public double Turn { get; init; } = 137.5;
    public double Length { get; init; } = .5;
    /// <summary>Times the length, by where on its line a branch starts.</summary>
    public Func<double, double> LengthCurve { get; init; } = _ => 1;
    public double Width { get; init; } = .6;
    public int Kinks { get; init; }
    public double KinkSize { get; init; }
    public bool KinkGiven { get; init; } = true;
    public bool Smooth { get; init; }
    public (double X, double Y, double Z) Pull { get; init; }
    public double Random { get; init; }
    public int Seed { get; init; }
    public int Variants { get; init; } = 1;
}

/// <summary>
/// Lines with smaller lines on them, level by level (docs/design/branches.md). A line's random numbers depend on its seed, its variant and its
/// place in the tree alone, so a setting that adds lines leaves the others as they are.
/// </summary>
public static class BranchCurves
{
    public static IReadOnlyList<string> Names { get; } = ["Level", WidthName, "Begin", "Span", "Variant", "Random"];
    public const string WidthName = "Width";
    private const int Level = 0, Width = 1, Begin = 2, Span = 3, Variant = 4, Number = 5;
    private const int Steps = 16; // of a part between two knots, for its length

    private readonly record struct V(double X, double Y, double Z)
    {
        public static V operator +(V a, V b) => new(a.X + b.X, a.Y + b.Y, a.Z + b.Z);
        public static V operator -(V a, V b) => new(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
        public static V operator *(V a, double by) => new(a.X * by, a.Y * by, a.Z * by);
        public double Dot(V b) => X * b.X + Y * b.Y + Z * b.Z;
        public V Cross(V b) => new(Y * b.Z - Z * b.Y, Z * b.X - X * b.Z, X * b.Y - Y * b.X);
        public double Size => Math.Sqrt(Dot(this));
        public V Unit(V other) => Size is > 1e-12 and var size ? this * (1 / size) : other;
    }

    /// <summary>One line as it goes into the set, with its values in metres until all are known.</summary>
    private sealed class Line(float[] knots, bool closed)
    {
        public readonly float[] Knots = knots;
        public readonly bool Closed = closed;
        public double Wide = 1, From;
        public int Depth, Kind;
        public ulong Key;
        public int Part = -1; // of the given curves, whose other attributes it keeps
        private (V At, double Along)[]? _places;

        // The line as many short pieces, with how far each is from its start.
        private (V At, double Along)[] Places => _places ??= Measure();
        public double Length => Places[^1].Along;

        /// <summary>The place and the direction at a part of its length.</summary>
        public (V At, V Along) At(double part)
        {
            var along = part * Length;
            var index = Array.BinarySearch(Places, (default, along), Comparer<(V, double Along)>.Create((a, b) => a.Along.CompareTo(b.Along)));
            index = Math.Clamp(index < 0 ? ~index : index, 1, Places.Length - 1);
            var (from, to) = (Places[index - 1], Places[index]);
            var size = to.Along - from.Along;
            return (from.At + (to.At - from.At) * (size > 0 ? Math.Clamp((along - from.Along) / size, 0, 1) : 0), (to.At - from.At).Unit(new(0, 1, 0)));
        }

        private (V, double)[] Measure()
        {
            V Of(int knot, int offset) => new(Knots[knot * ProceduralCurve.KnotFloats + offset], Knots[knot * ProceduralCurve.KnotFloats + offset + 1], Knots[knot * ProceduralCurve.KnotFloats + offset + 2]);
            var count = Knots.Length / ProceduralCurve.KnotFloats;
            var places = new List<(V, double)> { (Of(0, 0), 0) };
            for (var part = 0; part < (Closed ? count : count - 1); part++)
            {
                var (a, b) = (Of(part, 0), Of((part + 1) % count, 0));
                var (one, two) = (a + Of(part, 6), b + Of((part + 1) % count, 3));
                for (var step = 1; step <= Steps; step++)
                {
                    var (t, s) = (step / (double)Steps, 1 - step / (double)Steps);
                    var at = a * (s * s * s) + one * (3 * s * s * t) + two * (3 * s * t * t) + b * (t * t * t);
                    var size = (at - places[^1].Item1).Size;
                    if (size > 0) places.Add((at, places[^1].Item2 + size));
                }
            }
            if (places.Count == 1) places.Add(places[0]);
            return [.. places];
        }
    }

    public static ProceduralCurve Grow(ProceduralCurve given, BranchRule rule, string set)
    {
        var starts = (given.Strips ?? [(given.KnotCount, given.Closed)]).Count(strip => strip.Knots > 1);
        var points = Math.Max(rule.Kinks, rule.Pull == default ? 0 : 6) + 2;
        var lines = (double)starts * rule.Variants;
        var knots = rule.Variants * (rule.KinkGiven ? Math.Max((double)starts * points, given.KnotCount) : given.KnotCount);
        for (var level = 1; level <= rule.Levels; level++) knots += (lines *= rule.Count) * points;
        if (knots > ProceduralCurve.MaxKnots)
            throw new InvalidDataException(FormattableString.Invariant($"Point Set '{set}': its Branches make {knots} knots, and a Point Set has {ProceduralCurve.MaxKnots} at most. Use fewer Levels, Branches, Kinks or Variants."));

        var all = new List<Line>();
        var farthest = new Dictionary<int, double>();
        for (var variant = 0; variant < rule.Variants; variant++)
        {
            var level = Given(given, rule, variant);
            for (var depth = 0; ; depth++)
            {
                all.AddRange(level);
                if (depth == rule.Levels) break;
                level = [.. level.SelectMany(line => Enumerable.Range(0, rule.Count).Select(number => Child(line, rule, number))).OfType<Line>()];
            }
        }
        if (all.Count == 0) throw new InvalidDataException($"Point Set '{set}': the lines that its Branches start from have no length.");
        foreach (var line in all) farthest[line.Kind] = Math.Max(farthest.GetValueOrDefault(line.Kind), line.From + line.Length);

        var values = Names.Select(_ => new float[all.Count * 4]).ToArray();
        for (var index = 0; index < all.Count; index++)
        {
            var (line, far) = (all[index], farthest[all[index].Kind]);
            values[Level][index * 4] = line.Depth;
            values[Width][index * 4] = (float)line.Wide;
            values[Begin][index * 4] = (float)(line.From / far);
            values[Span][index * 4] = (float)(line.Length / far);
            values[Variant][index * 4] = line.Kind;
            values[Number][index * 4] = (float)Unit(line.Key, 0);
        }
        var columns = Names.Select((name, index) => new CurveParts.Column(name, 1, false, values[index]))
            .Concat((given.Parts?.Columns ?? []).Where(column => !Names.Contains(column.Name))
                .Select(column => column with { Values = [.. all.SelectMany(line => column.Values.Skip(line.Part * 4).Take(4))] })).ToArray();
        return new(ProceduralCurve.Bezier, all[0].Closed, [.. all.SelectMany(line => line.Knots)])
        {
            Strips = [.. all.Select(line => (line.Knots.Length / ProceduralCurve.KnotFloats, line.Closed))],
            Parts = new([.. all.Select(_ => 1)], columns)
        };
    }

    // The lines that are there already. Those of another Branches card keep their place in the tree.
    private static List<Line> Given(ProceduralCurve curve, BranchRule rule, int variant)
    {
        var lines = new List<Line>();
        var (first, strip) = (0, 0);
        var partOf = (curve.Parts?.Strips ?? []).SelectMany((strips, part) => Enumerable.Repeat(part, strips)).ToArray();
        float[]? Known(int column) => curve.Parts?.Columns.FirstOrDefault(item => item.Name == Names[column] && !item.InPart)?.Values;
        var (levels, widths, begins, spans, variants) = (Known(Level), Known(Width), Known(Begin), Known(Span), Known(Variant));
        foreach (var (count, closed) in curve.Strips ?? [(curve.KnotCount, curve.Closed)])
        {
            var knots = curve.Knots.AsSpan(first * ProceduralCurve.KnotFloats, count * ProceduralCurve.KnotFloats).ToArray();
            first += count;
            var number = strip++;
            if (count < 2) continue;
            if (curve.Type == ProceduralCurve.CatmullRom) Smooth(knots, closed);
            var line = new Line(knots, closed);
            if (!(line.Length > 1e-9)) continue;
            var part = number < partOf.Length ? partOf[number] : -1;
            var key = Mix(Mix((ulong)rule.Seed, variant), number);
            if (rule.KinkGiven && rule.Kinks > 0) line = Kinked(line, rule, key);
            (line.Key, line.Part, line.Kind) = (key, part, variant);
            if (part >= 0)
            {
                line.Depth = (int)(levels?[part * 4] ?? 0);
                line.Wide = widths?[part * 4] ?? 1;
                line.From = begins is not null && spans?[part * 4] is > 0 and var span ? begins[part * 4] * line.Length / span : 0;
                line.Kind = (int)(variants?[part * 4] ?? 0) * rule.Variants + variant;
            }
            lines.Add(line);
        }
        return lines;
    }

    private static Line? Child(Line parent, BranchRule rule, int number)
    {
        var key = Mix(parent.Key, number + 1);
        double Spread(int value) => (Unit(key, value) * 2 - 1) * rule.Random; // -1 to 1 at most
        var part = Math.Clamp(rule.From + (rule.To - rule.From) * (number + .5 + Spread(1) / 2) / rule.Count, 0, 1);
        var (at, along) = parent.At(part);
        var scale = Math.Max(rule.LengthCurve(part), 0);
        var length = parent.Length * rule.Length * scale * (1 + Spread(2) / 2);
        if (!(length > 1e-9)) return null;
        var (side, up) = Beside(along, rule);
        var around = rule.Around switch
        {
            BranchRule.Places.Sides => number % 2 == 0 ? 0 : Math.PI,
            BranchRule.Places.Turn => (number * rule.Turn + Spread(3) * 45) * Math.PI / 180,
            _ => Unit(key, 3) * 2 * Math.PI
        };
        var (sine, cosine) = Math.SinCos(rule.Angle * (1 + Spread(4) / 2) * Math.PI / 180);
        var way = along * cosine + (side * Math.Cos(around) + up * Math.Sin(around)) * sine;
        var pull = new V(rule.Pull.X, rule.Pull.Y, rule.Pull.Z);
        var count = Math.Max(rule.Kinks, rule.Pull == default ? 0 : 6) + 2;
        var line = Placed([.. Enumerable.Range(0, count).Select(index => index / (count - 1.0)).Select(t => at + (way * t + pull * (t * t / 2)) * length)], false, rule, key, length);
        (line.Key, line.Part, line.Kind, line.Depth) = (key, parent.Part, parent.Kind, parent.Depth + 1);
        (line.Wide, line.From) = (parent.Wide * rule.Width * Math.Min(scale, 1), parent.From + part * parent.Length);
        return line;
    }

    // Two directions at right angles to a line; for branches on two sides the first one lies in their plane.
    private static (V Side, V Up) Beside(V along, BranchRule rule)
    {
        var front = rule.Around == BranchRule.Places.Sides ? Front(rule) : Math.Abs(along.Y) < .9 ? new(0, 1, 0) : new V(0, 0, 1);
        var side = front.Cross(along).Unit(along.Cross(new(.577, .577, .577)).Unit(new(1, 0, 0)));
        return (side, along.Cross(side));
    }

    private static V Front(BranchRule rule) => rule.Ground ? new(0, 1, 0) : new(0, 0, -1);

    private static Line Kinked(Line line, BranchRule rule, ulong key)
    {
        var parts = rule.Kinks + 1;
        return Placed([.. Enumerable.Range(0, line.Closed ? parts : parts + 1).Select(index => line.At(index / (double)parts).At)], line.Closed, rule, key, line.Length);
    }

    /// <summary>The points as knots, each moved to the side: the middle first, then the middle of each half by half as much, and so on.</summary>
    private static Line Placed(V[] points, bool closed, BranchRule rule, ulong key, double length)
    {
        var last = closed ? points.Length : points.Length - 1;
        var moves = new (double Side, double Up)[last + 1];
        void Halve(int from, int to, double size)
        {
            if (to - from < 2) return;
            var middle = (from + to) / 2;
            double Between(double a, double b, int value) => a + (b - a) * (middle - from) / (to - from) + (Unit(key, 16 + middle * 2 + value) * 2 - 1) * size;
            moves[middle] = (Between(moves[from].Side, moves[to].Side, 0), rule.Around == BranchRule.Places.Sides ? 0 : Between(moves[from].Up, moves[to].Up, 1));
            Halve(from, middle, size / 2);
            Halve(middle, to, size / 2);
        }
        if (rule.Kinks > 0) Halve(0, last, rule.KinkSize * length);
        var knots = new float[points.Length * ProceduralCurve.KnotFloats];
        var front = rule.Around == BranchRule.Places.Sides ? Front(rule) : default; // a Strip then lies in the plane
        var side = default(V);
        for (var index = 0; index < points.Length; index++)
        {
            var along = ((closed || index < last ? points[(index + 1) % points.Length] : points[index]) -
                (closed || index > 0 ? points[(index + points.Length - 1) % points.Length] : points[index])).Unit(new(0, 1, 0));
            // The side of the last point, turned as little as the line needs.
            side = index == 0 ? Beside(along, rule).Side : (side - along * side.Dot(along)).Unit(Beside(along, rule).Side);
            var at = points[index] + side * moves[index].Side + along.Cross(side) * moves[index].Up;
            Put(knots, index, 0, at);
            Put(knots, index, 9, front);
            knots.AsSpan(index * ProceduralCurve.KnotFloats + 13, 3).Fill(1);
        }
        if (rule.Smooth) Smooth(knots, closed);
        return new(knots, closed);
    }

    private static void Put(float[] knots, int knot, int offset, V value)
    {
        var at = knot * ProceduralCurve.KnotFloats + offset;
        (knots[at], knots[at + 1], knots[at + 2]) = ((float)value.X, (float)value.Y, (float)value.Z);
    }

    /// <summary>The handles that make a Bezier curve of a centripetal Catmull-Rom one, as PointSet::configureCurve finds them (LbPointSetCurve.cpp).</summary>
    private static void Smooth(float[] knots, bool closed)
    {
        var count = knots.Length / ProceduralCurve.KnotFloats;
        V At(int knot) => new(knots[knot * ProceduralCurve.KnotFloats], knots[knot * ProceduralCurve.KnotFloats + 1], knots[knot * ProceduralCurve.KnotFloats + 2]);
        for (var part = 0; part < (closed ? count : count - 1); part++)
        {
            var (a, b) = (At(part), At((part + 1) % count));
            var before = closed || part > 0 ? At((part + count - 1) % count) : a * 2 - b;
            var after = closed || part + 2 < count ? At((part + 2) % count) : b * 2 - a;
            var (d01, d12, d23) = (Math.Sqrt((a - before).Size), Math.Sqrt((b - a).Size), Math.Sqrt((after - b).Size));
            var (leave, arrive) = (default(V), default(V));
            if (d12 >= 1e-9)
            {
                if (d01 < 1e-9) d01 = d12;
                if (d23 < 1e-9) d23 = d12;
                leave = ((a - before) * (1 / d01) - (b - before) * (1 / (d01 + d12)) + (b - a) * (1 / d12)) * (d12 / 3);
                arrive = ((b - a) * (1 / d12) - (after - a) * (1 / (d12 + d23)) + (after - b) * (1 / d23)) * (-d12 / 3);
            }
            Put(knots, part, 6, leave);
            Put(knots, (part + 1) % count, 3, arrive);
        }
    }

    // A number of a place in the tree, and random numbers from it (SplitMix64).
    private static ulong Mix(ulong key, long number)
    {
        var value = key + 0x9e3779b97f4a7c15UL * ((ulong)number + 1);
        value = (value ^ value >> 30) * 0xbf58476d1ce4e5b9UL;
        value = (value ^ value >> 27) * 0x94d049bb133111ebUL;
        return value ^ value >> 31;
    }

    private static double Unit(ulong key, int value) => (Mix(key, 1000003L + value) >> 11) * (1.0 / (1UL << 53));
}
