using System.Globalization;
using System.Security.Cryptography;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The Text card (#116, docs/design/text-points.md): the curves of its letters and its settings become points. The text stands
/// upright in X and Y around the origin and is read by somebody who looks along +Z.
/// </summary>
public sealed class TextPointSource : IBakedPointSource
{
    public const string TextKind = "PointSetText";
    public const string TextParameter = "text", FontParameter = "font", SecondFontParameter = "secondFont", WeightParameter = "weight",
        CurvesParameter = "curves";
    public const int MaximumLetters = 256;
    public const int MaximumPoints = 65536;

    public static TextPointSource Instance { get; } = new();

    /// <summary>The attributes of each point, in this order (section 3 of the design).</summary>
    public static IReadOnlyList<PointAttributeColumns.Column> Columns { get; } =
        [new("Letter", 1), new("Line", 1), new("LetterPlace", 2), new("LetterCenter", 3), new("Outline", 1), new("Along", 1)];

    // A compile runs after every edit of the effect; the text is mostly the same.
    private const int Kept = 8, KeptCounts = 256;
    private static readonly Lock Gate = new();
    private static readonly Dictionary<string, byte[]> Made = new(StringComparer.Ordinal);
    private static readonly Dictionary<string, int?> PointCounts = new(StringComparer.Ordinal);
    private static int _bakedBuilds;

    internal static int BakedBuilds => Volatile.Read(ref _bakedBuilds);

    public string Kind => TextKind;

    public ShapeAbility Ability(GraphNodeSnapshot node) => Choice(node, "points") == "fill" ? ShapeAbility.Points : ShapeAbility.Lines;

    public BakedPoints Points(GraphNodeSnapshot node, string set) => IsCurves(node)
        ? new([], () => throw new InvalidDataException($"Point Set '{set}': its Text gives curves and has no points of its own."))
        : new(Columns, () => Bytes(node, set));

    public static bool IsText(GraphNodeSnapshot node) => node.Kind.Value == TextKind;

    /// <summary>Whether the card gives its letters as curves: a set of several closed curves, for Sample Curve and what draws along one.</summary>
    public static bool IsCurves(GraphNodeSnapshot node) => Choice(node, "points") == "curves";

    /// <summary>
    /// All curves of the letters in reading order, one after the other; the curves of a letter are a part with the attributes that its points have. Up leads to the reader, so the Normal of every curve
    /// does too, and the Binormal lies in the plane of the text.
    /// </summary>
    public ProceduralCurve? Curve(GraphNodeSnapshot node, string set)
    {
        if (!IsCurves(node)) return null;
        var settings = Read(node, set);
        var knots = new List<float>();
        var strips = new List<(int Knots, bool Closed)>();
        var parts = new List<int>();
        List<float> numbers = [], lines = [], centers = [], places = [];
        var scale = settings.Size / TextCurves.Em;
        var shapes = new Dictionary<int, TextLetterPoints>();
        foreach (var (index, x, y, line) in settings.Layout())
        {
            if (settings.Curves.Letters[index].Curves.Count == 0) continue;
            foreach (var curve in settings.Curves.Letters[index].Curves)
            {
                var made = TextCurves.Curve(curve, settings.Size, x, y);
                for (var up = 11; up < made.Knots.Length; up += ProceduralCurve.KnotFloats) made.Knots[up] = -1;
                knots.AddRange(made.Knots);
                strips.Add((made.KnotCount, made.Closed));
            }
            if (!shapes.TryGetValue(index, out var shape)) shapes.Add(index, shape = new(settings.Curves.Letters[index]));
            numbers.AddRange([parts.Count, 0, 0, 0]);
            lines.AddRange([line, 0, 0, 0]);
            centers.AddRange([(float)(x + (shape.MinX + shape.MaxX) / 2 * scale), (float)(y + (shape.MinY + shape.MaxY) / 2 * scale), 0, 0]);
            places.AddRange([(float)(x + shape.MinX * scale), (float)(y + shape.MinY * scale), Each(shape.MaxX - shape.MinX), Each(shape.MaxY - shape.MinY)]);
            parts.Add(settings.Curves.Letters[index].Curves.Count);
        }
        if (strips.Count == 0) throw new InvalidDataException($"Point Set '{set}': the letters of its Text have no curves.");
        var count = knots.Count / ProceduralCurve.KnotFloats;
        if (count > ProceduralCurve.MaxKnots)
            throw new InvalidDataException($"Point Set '{set}': the curves of its Text have {count} knots. The most is {ProceduralCurve.MaxKnots}; use fewer letters or a simpler font.");
        return new(ProceduralCurve.Bezier, true, [.. knots])
        {
            Strips = strips,
            Parts = new(parts, [new("Letter", 1, false, [.. numbers]), new("Line", 1, false, [.. lines]), new("LetterPlace", 2, true, [.. places]), new("LetterCenter", 3, false, [.. centers])])
        };

        float Each(double size) => size > 0 ? (float)(1 / (size * scale)) : 0;
    }

    /// <summary>The letters that the card holds, or null when there are none or they are broken.</summary>
    public static TextCurves? Curves(GraphNodeSnapshot node)
    {
        try { return TextCurves.Decode(Convert.FromBase64String(Choice(node, CurvesParameter))); }
        catch (FormatException) { return null; }
    }

    public static string Choice(GraphNodeSnapshot node, string id) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    /// <summary>What an author reads about a letter that cannot be drawn, or null for a good one.</summary>
    public static string? Problem(TextCurves.Letter letter) => letter.State switch
    {
        TextLetterState.Drawn => null,
        TextLetterState.Joined => $"the letter '{letter.Name}' of its Text is from a script whose letters join. Such scripts are not possible yet.",
        TextLetterState.Picture => $"'{letter.Name}' in its Text is a picture in this font and has no outline.",
        TextLetterState.NoFont => $"the letter '{letter.Name}' of its Text is new, and the font was not on the PC where it was typed.",
        _ => $"the font of its Text has no letter '{letter.Name}'. Choose a Second font that has it."
    };

    private static double Number(GraphNodeSnapshot node, string id, double low, double high, string set, string name)
    {
        var value = PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : double.NaN;
        return value >= low && value <= high ? value
            : throw new InvalidDataException($"Point Set '{set}': {name} of its Text is a number from {Say(low)} to {Say(high)}.");
    }

    private static string Say(double value) => value.ToString("0.#####", CultureInfo.InvariantCulture);

    /// <summary>Cached number of points a Text card makes, or null when the points cannot be known (curves, empty, invalid or too many).</summary>
    public static int? PointCount(GraphNodeSnapshot node)
    {
        if (!IsText(node) || IsCurves(node)) return null;
        var key = ParametersKey(node);
        lock (Gate)
        {
            if (PointCounts.TryGetValue(key, out var known)) return known;
            if (Made.TryGetValue(key, out var cached))
            {
                var counted = CountOf(cached);
                CacheCount(key, counted);
                return counted;
            }
        }
        int? count;
        try { count = CountOf(Bytes(node, node.Name)); }
        catch (InvalidDataException) { count = null; }
        lock (Gate) CacheCount(key, count);
        return count;
    }

    private static string ParametersKey(GraphNodeSnapshot node) =>
        Convert.ToHexString(SHA256.HashData(JsonSerializer.SerializeToUtf8Bytes(
            (node.Parameters ?? []).Where(p => p.Id != "$pointSetLibrary").OrderBy(p => p.Id, StringComparer.Ordinal).ToArray())));

    private static int CountOf(byte[] bytes) => BakeFile.Read(bytes).Values.Length / BakeFile.PointChannels;

    private static void CacheCount(string key, int? count)
    {
        if (PointCounts.Count >= KeptCounts) PointCounts.Clear();
        PointCounts[key] = count;
    }

    private static byte[] Bytes(GraphNodeSnapshot node, string set)
    {
        var key = ParametersKey(node);
        lock (Gate)
            if (Made.TryGetValue(key, out var known)) return known;
        var bytes = Make(node, set);
        lock (Gate)
        {
            if (Made.Count >= Kept) Made.Clear();
            Made[key] = bytes;
        }
        return bytes;
    }

    /// <summary>The settings of a card, all of them checked.</summary>
    private sealed record Settings(TextCurves Curves, double Size, double LetterSpacing, double LineSpacing, double Align)
    {
        /// <summary>The letters in reading order, with the left end of each on its base line, in metres. Spaces are among them.</summary>
        public List<(int Letter, double X, double Y, int Line)> Layout()
        {
            var scale = Size / TextCurves.Em;
            var placed = new List<(int, double, double, int)>();
            // The middle between the top of the capitals of the first line and the base of the last one.
            var up = ((Curves.Lines.Count - 1) * LineSpacing * Size - Curves.CapHeight * scale) / 2;
            for (var line = 0; line < Curves.Lines.Count; line++)
            {
                var indices = Curves.Lines[line];
                var width = Math.Max(0, indices.Count - 1) * LetterSpacing * Size;
                foreach (var index in indices) width += Curves.Letters[index].Advance * scale;
                var pen = -width * Align;
                foreach (var index in indices)
                {
                    placed.Add((index, pen, up - line * LineSpacing * Size, line));
                    pen += Curves.Letters[index].Advance * scale + LetterSpacing * Size;
                }
            }
            return placed;
        }
    }

    private static byte[] Make(GraphNodeSnapshot node, string set)
    {
        Interlocked.Increment(ref _bakedBuilds);
        var settings = Read(node, set);
        var spacing = Number(node, "spacing", 0.00001, 1000, set, "Spacing");
        var (outline, fill) = Choice(node, "points") switch
        {
            "outline" => (true, false),
            "fill" => (false, true),
            "both" => (true, true),
            var other => throw new InvalidDataException($"Point Set '{set}': Points of its Text cannot be '{other}'.")
        };
        return Place(settings, set, spacing, outline, fill);
    }

    private static Settings Read(GraphNodeSnapshot node, string set)
    {
        var size = Number(node, "size", 0.001, 1000, set, "Size");
        var letterSpacing = Number(node, "letterSpacing", -1, 10, set, "Letter spacing");
        var lineSpacing = Number(node, "lineSpacing", 0, 10, set, "Line spacing");
        var weight = (int)Number(node, WeightParameter, 1, 1000, set, "Weight");
        var align = Choice(node, "align") switch
        {
            "left" => 0.0,
            "center" => 0.5,
            "right" => 1.0,
            var other => throw new InvalidDataException($"Point Set '{set}': Align of its Text cannot be '{other}'.")
        };
        var text = Choice(node, TextParameter);
        if (string.IsNullOrWhiteSpace(text)) throw new InvalidDataException($"Point Set '{set}': its Text is empty. Type at least one letter.");
        if (Curves(node) is not { } curves || !curves.IsOf(text, Choice(node, FontParameter), Choice(node, SecondFontParameter), weight))
            throw new InvalidDataException($"Point Set '{set}': the letters that its Text holds are not those of its text and font. Open Edit text and press OK.");
        var letters = curves.Lines.Sum(line => line.Count(index => !string.IsNullOrWhiteSpace(curves.Letters[index].Name)));
        if (letters > MaximumLetters) throw new InvalidDataException($"Point Set '{set}': its Text has {letters} letters. The most is {MaximumLetters}.");
        foreach (var letter in curves.Letters)
            if (Problem(letter) is { } problem) throw new InvalidDataException($"Point Set '{set}': {problem}");
        return new(curves, size, letterSpacing, lineSpacing, align);
    }

    private static byte[] Place(Settings settings, string set, double spacing, bool outline, bool fill)
    {
        var curves = settings.Curves;
        var scale = settings.Size / TextCurves.Em;
        var step = spacing / scale;
        var shapes = curves.Letters.Select(letter => new TextLetterPoints(letter)).ToArray();
        var shown = curves.Lines.SelectMany(line => line).Select(index => shapes[index]).Where(shape => !shape.Empty).ToArray();
        // Before anything is made: a very small Spacing would ask for billions of points.
        var expected = shown.Sum(shape => (outline ? shape.Outline / step : 0) + (fill ? shape.Area / (step * step * TextLetterPoints.RowStep) : 0));
        if (expected > MaximumPoints * 4.0) throw TooMany(expected);
        foreach (var shape in shapes)
        {
            if (shape.Empty) continue;
            if (outline) shape.AddOutline(step);
            if (fill) shape.AddFill(step, outline);
        }
        var total = shown.Sum(shape => (long)shape.Points.Count);
        if (total > MaximumPoints) throw TooMany(total);
        if (total == 0) throw new InvalidDataException($"Point Set '{set}': no point fits into the letters of its Text. Use a smaller Spacing.");
        var count = (int)total;

        var placed = settings.Layout().Where(item => !shapes[item.Letter].Empty)
            .Select(item => (Shape: shapes[item.Letter], item.X, item.Y, item.Line)).ToList();
        var (left, right) = (placed.Min(item => item.X + item.Shape.MinX * scale), placed.Max(item => item.X + item.Shape.MaxX * scale));
        var (low, high) = (placed.Min(item => item.Y + item.Shape.MinY * scale), placed.Max(item => item.Y + item.Shape.MaxY * scale));

        var points = new float[count * BakeFile.PointChannels];
        var columns = Columns.Select(column => new BakeFile.PointColumn(column.Name, column.Width, new float[count * column.Width])).ToArray();
        var lines = new List<uint>();
        var (at, before) = (0, 0);
        for (var letter = 0; letter < placed.Count; letter++)
        {
            var (shape, x, y, line) = placed[letter];
            foreach (var index in shape.Lines) lines.Add((uint)(at + index));
            var (wide, tall) = (shape.MaxX - shape.MinX, shape.MaxY - shape.MinY);
            foreach (var point in shape.Points)
            {
                var (px, py) = (x + point.X * scale, y + point.Y * scale);
                ReadOnlySpan<float> values = [(float)px, (float)py, 0, (float)point.OutX, (float)point.OutY, point.Curve < 0 ? -1 : 0, 1, 1, 1, 1,
                    (float)Part(px - left, right - left), (float)Part(high - py, high - low)];
                values.CopyTo(points.AsSpan(at * BakeFile.PointChannels));
                columns[0].Values[at] = letter;
                columns[1].Values[at] = line;
                columns[2].Values[at * 2] = (float)Part(point.X - shape.MinX, wide);
                columns[2].Values[at * 2 + 1] = (float)Part(point.Y - shape.MinY, tall);
                columns[3].Values[at * 3] = (float)(x + (shape.MinX + shape.MaxX) / 2 * scale);
                columns[3].Values[at * 3 + 1] = (float)(y + (shape.MinY + shape.MaxY) / 2 * scale);
                columns[4].Values[at] = point.Curve < 0 ? -1 : before + point.Curve;
                columns[5].Values[at] = (float)point.Along;
                at++;
            }
            before += shape.Curves;
        }
        double[] least = [points[0], points[1]], most = [points[0], points[1]];
        for (var i = 0; i < count; i++)
            for (var lane = 0; lane < 2; lane++)
            {
                double value = points[i * BakeFile.PointChannels + lane];
                (least[lane], most[lane]) = (Math.Min(least[lane], value), Math.Max(most[lane], value));
            }
        return BakeFile.WritePoints([least[0], least[1], 0], [most[0] - least[0], most[1] - least[1], 0], new byte[32], points,
            lines.Count > 0 ? BakeFile.Primitive.Lines : BakeFile.Primitive.Points, [.. lines], columns);

        static double Part(double value, double whole) => whole > 0 ? Math.Clamp(value / whole, 0, 1) : 0;

        InvalidDataException TooMany(double number)
        {
            // Points ≈ length / spacing + area / (spacing² × row step), solved for the spacing; a little more, because the count is a guess.
            var a = outline ? shown.Sum(shape => shape.Outline) * scale : 0;
            var b = fill ? shown.Sum(shape => shape.Area) * scale * scale / TextLetterPoints.RowStep : 0;
            var enough = (a + Math.Sqrt(a * a + 4.0 * MaximumPoints * b)) / (2.0 * MaximumPoints) * 1.05;
            return new($"Point Set '{set}': its Text would have about {number.ToString("0", CultureInfo.InvariantCulture)} points. The most is {MaximumPoints}; " +
                $"a Spacing of {Say(Math.Ceiling(enough * 100000) / 100000)} m fits.");
        }
    }
}
