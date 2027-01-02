using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using LiberaFx.Views.PointSets;
using SkiaSharp;

namespace LiberaFx.Tests;

/// <summary>#116 Text (docs/design/text-points.md): the points of letters made by hand, damaged letters, the letters of a font,
/// the card's one undo step and the dialog. With a folder: pictures of the dialog and the card in both languages.</summary>
internal static class TextPointTests
{
    private const string NoFont = "No such family 116";

    public static void Run(string? pictures = null)
    {
        foreach (var part in new Action[] { SquareWithHole, CornersArePoints, AsCurves, PartsOnEachOther, JoinedParts, Layout, Placed, Damaged, Messages, Fonts, Pairs, Vertical, Installed, Card, Dialog })
        {
            try { part(); }
            catch (Exception problem) { Failed.Add($"{part.Method.Name}: {problem}"); }
        }
        if (pictures is not null) Capture(pictures);
        if (Failed.Count > 0) throw new InvalidOperationException(string.Join("\n", Failed.Take(20)));
        Console.WriteLine("Text: outlines and inner points of a square with a hole, the same letters as curves, normals, attributes, parts on each other and joined ones, lines and align, damaged letters, messages, " +
            "letters of a font and of a font file, a PC without the font, pairs, joined letters and vertical lines, the undo steps of the card, and the dialog passed.");
    }

    /// <summary>Writes the letters of the start text into the node file. Needed only when the start text or its font changes.</summary>
    public static void WriteDefault(string nodeFile)
    {
        var node = JsonNode.Parse(File.ReadAllText(nodeFile))!;
        node["parameters"]!.AsArray().Single(value => (string)value!["id"]! == TextPointSource.CurvesParameter)!["defaultValue"] = StartLetters();
        File.WriteAllText(nodeFile, node.ToJsonString(new JsonSerializerOptions { WriteIndented = true, NewLine = "\n", Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping }) + "\n");
    }

    private static string StartLetters() => Convert.ToBase64String(TextFonts.Read("LIBERA", "", "", 700, null, null).Encode());

    // ---- letters by hand

    private static TextCurves.Knot[] Square(int low, int high, bool turned = false)
    {
        TextCurves.Knot[] knots = [new(low, low), new(high, low), new(high, high), new(low, high)];
        return turned ? [.. knots.Reverse()] : knots;
    }

    private static TextCurves Letters(string text, params TextCurves.Letter[] letters) => new(text, "", "", 700)
    {
        CapHeight = 2048, Letters = letters,
        Lines = [.. text.Split('\n').Select(line => (IReadOnlyList<int>)[.. line.Select(c => Array.FindIndex(letters, letter => letter.Name[0] == c))])]
    };

    private static GraphNodeSnapshot Node(TextCurves letters, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new(TextPointSource.TextKind))!;
        (string Id, string Type, object Value)[] all = [("text", "string", letters.Text), ("curves", NodeParameter.BakedDataType, Convert.ToBase64String(letters.Encode())), .. values];
        return new(Guid.NewGuid(), definition.Kind, "Text", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. all.GroupBy(value => value.Id).Select(group => group.Last()).Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
    }

    private static BakeFile.Data Points(GraphNodeSnapshot node) => BakeFile.Read(TextPointSource.Instance.Points(node, "Word").Bytes);

    private static float[] At(BakeFile.Data file, int point) => file.Values.AsSpan(point * BakeFile.PointChannels, BakeFile.PointChannels).ToArray();
    private static float[] Column(BakeFile.Data file, string name) => file.Columns.Single(column => column.Name == name).Values;
    private static int Count(BakeFile.Data file) => file.Values.Length / BakeFile.PointChannels;

    // A square of 0.5 with a square hole of 0.25, at 1 m: 2 m and 1 m of line.
    private static readonly TextCurves.Letter Frame = new("O", TextLetterState.Drawn, 2048, [Square(0, 2048), Square(512, 1536, turned: true)]);

    private static void SquareWithHole()
    {
        var outline = Points(Node(Letters("O", Frame), ("points", "string", "outline"), ("spacing", "float", .05)));
        Require(Count(outline) == 60, $"A point every 0.05 m on 2 m and 1 m of line is 60 points, not {Count(outline)}.");
        Require(outline.PointPrimitive == BakeFile.Primitive.Lines && outline.Indices.Length == 120, "Each closed curve has as many lines as points.");
        var (curve, along) = (Column(outline, "Outline"), Column(outline, "Along"));
        for (var i = 0; i < 60; i++)
        {
            var p = At(outline, i);
            var half = i < 40 ? .25 : .125;
            Require(Near(Math.Max(Math.Abs(p[0]), Math.Abs(p[1])), half) && p[2] == 0, $"Point {i} lies on its square ({p[0]}, {p[1]}).");
            Require(curve[i] == (i < 40 ? 0 : 1) && Near(along[i], i < 40 ? i / 40d : (i - 40) / 20d), "Outline and Along number the curves and their points.");
            // Out of the letter: away from the middle on the outer square, into the hole on the inner one.
            var way = (p[0] * p[3] + p[1] * p[4]) * (i < 40 ? 1 : -1);
            Require(way > 0 && Near(p[3] * p[3] + p[4] * p[4], 1) && p[5] == 0, $"The normal of point {i} leads out of the letter.");
            var (a, b) = (At(outline, (int)outline.Indices[i * 2]), At(outline, (int)outline.Indices[i * 2 + 1]));
            Require(Math.Abs(a[0] - b[0]) + Math.Abs(a[1] - b[1]) < .0501, "A line joins two neighbours, the last one the first.");
        }
        Require(Near(At(outline, 0)[10], 0) && Near(At(outline, 0)[11], 1) && Near(At(outline, 20)[10], 1) && Near(At(outline, 20)[11], 0), "UV0 goes from left to right and from top to bottom.");

        var fill = Points(Node(Letters("O", Frame), ("points", "string", "fill"), ("spacing", "float", .02)));
        var area = (.25 - .0625) / (.02 * .02 * .8660254);
        Require(fill.PointPrimitive == BakeFile.Primitive.Points && Math.Abs(Count(fill) - area) < area * .12, $"The number of inner points follows the area ({Count(fill)} for {area:F0}).");
        for (var i = 0; i < Count(fill); i++)
        {
            var p = At(fill, i);
            var far = Math.Max(Math.Abs(p[0]), Math.Abs(p[1]));
            Require(far is >= .1249f and <= .2501f && p[3] == 0 && p[4] == 0 && p[5] == -1 && Column(fill, "Outline")[i] == -1, $"Inner point {i} lies in the letter, not in its hole, and faces the reader.");
            if (i > 0) Require(p[1] <= At(fill, i - 1)[1] + 1e-6, "Inner points go from top to bottom.");
        }

        var both = Points(Node(Letters("O", Frame), ("points", "string", "both"), ("spacing", "float", .03)));
        var all = Enumerable.Range(0, Count(both)).Select(i => At(both, i)).ToArray();
        var least = Enumerable.Range(0, all.Length).Where(i => Column(both, "Outline")[i] < 0)
            .Min(i => Enumerable.Range(0, all.Length).Where(k => k != i).Min(k => Math.Sqrt(Math.Pow(all[i][0] - all[k][0], 2) + Math.Pow(all[i][1] - all[k][1], 2))));
        Require(least >= .03 * .6 - 1e-5, $"Inner points stand off the outline ({least}).");
        var again = TextPointSource.Instance.Points(Node(Letters("O", Frame), ("points", "string", "both"), ("spacing", "float", .03), ("size", "float", 1.0)), "Word").Bytes;
        Require(again.SequenceEqual(TextPointSource.Instance.Points(Node(Letters("O", Frame), ("points", "string", "both"), ("spacing", "float", .03)), "Word").Bytes), "The same text gives the same bytes.");
    }

    // Two squares of one letter that lie on each other: the lines inside the letter get no point and no line.
    // Points set to Curves: the outlines themselves, in reading order, where the points lie too.
    private static void AsCurves()
    {
        var node = Node(Letters("O O", Frame, new TextCurves.Letter(" ", TextLetterState.Drawn, 1024, [])), ("size", "float", 2d), ("points", "string", "curves"));
        var curve = TextPointSource.Instance.Curve(node, "Word")!;
        Require(curve is { Type: ProceduralCurve.Bezier, KnotCount: 16 } && curve.Strips!.SequenceEqual(Enumerable.Repeat((4, true), 4)), "Two letters of two outlines are four closed curves; the space has none.");
        Require(TextPointSource.Instance.Points(node, "Word").Columns.Count == 0, "The curves are no points; their attributes come with them (Curve).");
        var points = Points(Node(Letters("O O", Frame, new TextCurves.Letter(" ", TextLetterState.Drawn, 1024, [])), ("size", "float", 2d), ("points", "string", "outline"), ("spacing", "float", .05)));
        for (var knot = 0; knot < curve.KnotCount; knot++)
        {
            var (x, y) = (curve.Knots[knot * 16], curve.Knots[knot * 16 + 1]);
            Require(curve.Knots[knot * 16 + 2] == 0 && curve.Knots[knot * 16 + 11] == -1 && Enumerable.Range(0, Count(points)).Any(i => Near(At(points, i)[0], x) && Near(At(points, i)[1], y)),
                $"Knot {knot} lies on the outline that the points show, and its Up looks at the reader.");
        }
        var table = CurvePreviewTable.Evaluate("Word", curve);
        Require(table is { KnotCount: 16, SegmentCount: 16, Several: true } && Near(table.TotalLength, 12) && table.Values(PointSetDomain.Primitive, 7, CurvePreviewTable.SegmentColumns[0]) is [7, 4] &&
            Near(table.KnotSample(8)[0], curve.Knots[8 * 16]) && Near(table.Values(PointSetDomain.Point, 6, CurvePreviewTable.UColumn)[0], .5) &&
            !table.IsEditable(PointSetDomain.Point, CurvePreviewTable.PositionColumn), $"The viewer shows every curve by itself ({table.TotalLength} m).");
        var dots = Node(Letters("O", Frame with { Curves = [] }), ("points", "string", "curves"));
        try { TextPointSource.Instance.Curve(dots, "Word"); Require(false, "A text without curves is refused."); }
        catch (InvalidDataException error) { Require(error.Message.Contains("no curves", StringComparison.Ordinal), error.Message); }
    }

    // #429: whatever the Spacing, every corner has its point; the others lie at equal distances between two corners, and there are as many as before.
    private static void CornersArePoints()
    {
        // 0.5 m wide, 0.25 m high, and one long side bends outwards; it begins in the middle of a straight side, which is no corner.
        TextCurves.Knot[] knots = [new(1000, 0), new(2048, 0), new(2048, 1024) { LeaveX = -400, LeaveY = 500 }, new(0, 1024) { ArriveX = 400, ArriveY = 500 }, new(0, 0)];
        (float X, float Y)[] corners = [(.25f, 0), (.25f, .25f), (-.25f, .25f), (-.25f, 0)];
        foreach (var spacing in new[] { .3, .11, .05, .013 })
        {
            var file = Points(Node(Letters("D", new TextCurves.Letter("D", TextLetterState.Drawn, 2048, [knots])), ("points", "string", "outline"), ("spacing", "float", spacing)));
            var points = Enumerable.Range(0, Count(file)).Select(i => At(file, i)).ToArray();
            var low = points.Min(p => p[1]);
            Require(corners.All(corner => points.Count(p => Near(p[0], corner.X) && Near(p[1] - low, corner.Y)) == 1), $"Spacing {spacing}: a point in each corner.");
            Require(points.Length >= 4 && Math.Abs(points.Length - Math.Max(4, 1.6 / spacing)) < 1 + .1 / spacing, $"Spacing {spacing}: {points.Length} points on about 1.6 m of line.");
            var along = Column(file, "Along");
            Require(along[0] == 0 && along.Zip(along.Skip(1)).All(pair => pair.First < pair.Second) && along[^1] < 1, "Along goes round once.");
            var gaps = points.Select((p, i) => (Low: Near(p[1], low) && Near(points[(i + 1) % points.Length][1], low), Gap: Math.Abs(p[0] - points[(i + 1) % points.Length][0]))).Where(gap => gap.Low).ToArray();
            Require(gaps.All(gap => Near(gap.Gap, .5f / gaps.Length)), "Between two corners all distances are equal.");
        }
    }

    private static void PartsOnEachOther()
    {
        var letter = new TextCurves.Letter("X", TextLetterState.Drawn, 3072, [Square(0, 2048), Square(1024, 3072)]);
        var file = Points(Node(Letters("X", letter), ("points", "string", "outline"), ("spacing", "float", .05), ("align", "string", "left")));
        var inside = 0;
        for (var i = 0; i < Count(file); i++)
        {
            var (x, y) = (At(file, i)[0], At(file, i)[1] + .25); // back to the letter's own place
            if (x is > .2501f and < .4999f && y is > .2501f and < .4999f) inside++;
        }
        Require(Count(file) is > 50 and < 70 && inside == 0, $"Lines inside a letter get no points ({inside} of {Count(file)}).");
    }

    private static void Layout()
    {
        var bar = new TextCurves.Letter("I", TextLetterState.Drawn, 1024, [[new(0, 0), new(1024, 0), new(1024, 2048), new(0, 2048)]]);
        var space = new TextCurves.Letter(" ", TextLetterState.Drawn, 1024, []);
        GraphNodeSnapshot Card(string align) => Node(Letters("I I\nI", bar, space), ("points", "string", "outline"), ("spacing", "float", .05), ("size", "float", 2.0),
            ("letterSpacing", "float", .25), ("lineSpacing", "float", 1.5), ("align", "string", align));
        var file = Points(Card("center"));
        var (letter, line, place, centre) = (Column(file, "Letter"), Column(file, "Line"), Column(file, "LetterPlace"), Column(file, "LetterCenter"));
        Require(letter.Distinct().SequenceEqual([0f, 1, 2]) && line.Distinct().SequenceEqual([0f, 1]), "Letters are counted without spaces, lines from 0.");
        // One em is 2 m: a letter is 0.5 wide, a gap 0.5; the first line is 0.5 × 5 = 2.5 wide. Lines are 3 m apart; the letters are 1 m high.
        (double X, double Y)[] middles = [(-1, 1.5), (1, 1.5), (0, -1.5)];
        for (var i = 0; i < Count(file); i++)
        {
            var (x, y) = middles[(int)letter[i]];
            Require(Near(centre[i * 3], x) && Near(centre[i * 3 + 1], y) && centre[i * 3 + 2] == 0, $"LetterCenter of letter {letter[i]} is ({centre[i * 3]}, {centre[i * 3 + 1]}).");
            Require(Near(At(file, i)[0], x + (place[i * 2] - .5) * .5) && Near(At(file, i)[1], y + place[i * 2 + 1] - .5), "LetterPlace is the place in the letter's own box.");
        }
        Require(Near(Enumerable.Range(0, Count(file)).Min(i => Points(Card("left")).Values[i * BakeFile.PointChannels]), 0) &&
            Near(Enumerable.Range(0, Count(file)).Max(i => Points(Card("right")).Values[i * BakeFile.PointChannels]), 0), "Left starts at the origin, right ends there.");
    }

    // #540: three bars and a place for each: reading order from right to left, an offset, and two that touch.
    private static TextCurves ThreePlaced(bool vertical)
    {
        var bar = new TextCurves.Letter("I", TextLetterState.Drawn, 1024, [[new(0, 0), new(1024, 0), new(1024, 2048), new(0, 2048)]]);
        return Letters("III\nI", bar, bar with { Name = "J", Form = "7 8,1,-2" }) with
        {
            Vertical = vertical, Pairs = true,
            Places = [[new(2, 0, 0, 1024), new(1, 0, 512, 1024, true), new(0, 0, 0, 512)], [new(0, 0, 0, 1024)]]
        };
    }

    private static void Placed()
    {
        var across = ThreePlaced(false).Layout(4, .5, 1, 0);
        // At size 4 a unit is 1/1024. Slots from the left: letter 2 (step 0.5), letter 1 (touches the next one), letter 0. Letter spacing is 2.
        Require(across.Select(item => item.X).SequenceEqual([3.5, 2.5, 0, 0]) && across.Select(item => item.Line).SequenceEqual([0, 0, 0, 1]), $"Letters stay in reading order and stand in their slots ({string.Join(" ", across.Select(item => item.X))}).");
        Require(Near(across[1].Y - across[0].Y, .5) && Near(across[0].Y - across[3].Y, 4), "An offset moves one letter; a line is one step below the other.");
        var down = ThreePlaced(true).Layout(4, .5, 1, 0);
        Require(down.Select(item => item.Y).SequenceEqual([-3.5, -2, 0, 0]) && down.Select(item => item.X).SequenceEqual([2.0, 2, 2, -2]), "Vertical: lines go down, the first one is at the right.");
        Require(Near(ThreePlaced(true).Layout(4, .5, 1, 1)[2].Y, 4.5) && Near(ThreePlaced(false).Layout(4, .5, 1, 1)[2].X, -4.5), "Right, or bottom: the line ends at the origin.");

        GraphNodeSnapshot Card(bool vertical) => Node(ThreePlaced(vertical), ("vertical", "bool", vertical), ("pairs", "bool", true), ("points", "string", "outline"), ("spacing", "float", .05));
        var file = Points(Card(false));
        var (letter, centre) = (Column(file, "Letter"), Column(file, "LetterCenter"));
        float Middle(float number) => centre[Array.IndexOf(letter, number) * 3];
        Require(letter.Distinct().SequenceEqual([0f, 1, 2, 3]) && Middle(0) > Middle(1) && Middle(1) > Middle(2), "Letter counts as one reads, also from right to left.");
        try { _ = Points(Node(ThreePlaced(true), ("pairs", "bool", true))); Require(false, "Places for another direction are refused."); }
        catch (InvalidDataException problem) { Require(problem.Message.Contains("are not those of its text", StringComparison.Ordinal), problem.Message); }

        var bytes = ThreePlaced(true).Encode();
        var back = TextCurves.Decode(bytes)!;
        Require(back.Encode().SequenceEqual(bytes) && back is { Vertical: true, Pairs: true } && back.Letters[1].Form == "7 8,1,-2" && back.Places[0].SequenceEqual(ThreePlaced(true).Places[0]), "Places come back as they were written.");
        for (var length = 0; length < bytes.Length; length++) Require(TextCurves.Decode(bytes.AsSpan(0, length)) is null, $"Places cut at byte {length} are refused.");
        Require(TextCurves.Decode([.. bytes, 0]) is null, "Places with something behind them are refused.");
        Require(TextCurves.Decode((ThreePlaced(true) with { Places = [[new(1, 0, 0, 1), new(1, 0, 0, 1), new(0, 0, 0, 1)], [new(0, 0, 0, 1)]] }).Encode()) is null, "Two letters in one slot are refused.");
        for (var at = 0; at < bytes.Length; at++)
            foreach (var value in new byte[] { 0, 1, 3, 127, 255 })
            {
                var damaged = bytes.ToArray();
                damaged[at] = value;
                if (TextCurves.Decode(damaged) is not { } read) continue;
                try { _ = Points(Node(read, ("vertical", "bool", read.Vertical), ("pairs", "bool", read.Pairs), ("spacing", "float", .05))); }
                catch (InvalidDataException) { }
            }
    }

    // ---- what can go wrong

    private static void Damaged()
    {
        var letters = Letters("OO", Frame) with { Fonts = [new("A", "B", "C", "D")] };
        var bytes = letters.Encode();
        var back = TextCurves.Decode(bytes)!;
        Require(back.Encode().SequenceEqual(bytes) && back.Letters[0].Curves[1].SequenceEqual(Frame.Curves[1]) && back.Fonts[0] == letters.Fonts[0] && back.CapHeight == 2048 && back.IsOf("OO", "", "", 700),
            "Letters come back as they were written.");
        for (var length = 0; length < bytes.Length; length++) Require(TextCurves.Decode(bytes.AsSpan(0, length)) is null, $"Letters cut at byte {length} are refused.");
        Require(TextCurves.Decode([.. bytes, 0]) is null, "Letters with something behind them are refused.");
        for (var at = 0; at < bytes.Length; at++)
            foreach (var value in new byte[] { 0, 1, 127, 128, 255 })
            {
                var damaged = bytes.ToArray();
                damaged[at] = value;
                if (TextCurves.Decode(damaged) is not { } read) continue;
                // What still reads as letters must also become points, or say why not.
                try { _ = Points(Node(read, ("spacing", "float", .05))); }
                catch (InvalidDataException) { }
            }
        // A curved letter in the form of a spline: the same place at the end of each part.
        var round = ProceduralCurveOf([new(0, 0, 0, 100, 0, -100), new(4096, 2048, -10, 0, 10, 0)]);
        Require(round.Knots.Length == 2 * ProceduralCurve.KnotFloats && round.Closed && round.Knots[ProceduralCurve.KnotFloats] == 2 && round.Knots[ProceduralCurve.KnotFloats + 1] == 1 &&
            Near(round.Knots[4], 200d / 4096) && Near(round.Knots[7], -200d / 4096) && round.Knots[13] == 1, "A curve of a letter is a closed Bezier spline.");

        static ProceduralCurve ProceduralCurveOf(TextCurves.Knot[] knots) => TextCurves.Curve(knots, 2);
    }

    private static void Messages()
    {
        void Says(GraphNodeSnapshot node, string words)
        {
            try { _ = Points(node); }
            catch (InvalidDataException problem) when (problem.Message.Contains(words, StringComparison.Ordinal) && problem.Message.Contains("'Word'", StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException($"Expected a message with: {words}");
        }
        Says(Node(Letters("O", Frame), ("text", "string", " \n")), "is empty");
        Says(Node(Letters("O", Frame), ("text", "string", "OO")), "are not those of its text");
        Says(Node(Letters("O", Frame), ("curves", NodeParameter.BakedDataType, "AAAA")), "are not those of its text");
        Says(Node(Letters("O", Frame), ("size", "float", 0.0)), "Size of its Text is a number from 0.001 to 1000");
        Says(Node(Letters("O", Frame with { State = TextLetterState.Missing })), "has no letter 'O'");
        Says(Node(Letters("O", Frame with { State = TextLetterState.NoFont })), "the font was not on the PC");
        Says(Node(Letters(new string('O', 257), Frame)), "257 letters. The most is 256");
        // The Spacing that the message names does fit.
        foreach (var points in new[] { "outline", "fill", "both" })
            foreach (var spacing in new[] { .00002, .0005 })
            {
                var text = new string('O', 40);
                var words = "";
                try { _ = Points(Node(Letters(text, Frame), ("points", "string", points), ("spacing", "float", spacing))); }
                catch (InvalidDataException problem) { words = problem.Message; }
                Require(words.Contains("The most is 65536; a Spacing of ", StringComparison.Ordinal), $"Too many points are refused ({points}, {spacing}): {words}");
                var fits = double.Parse(words.Split("a Spacing of ")[1].Split(' ')[0], System.Globalization.CultureInfo.InvariantCulture);
                Require(Count(Points(Node(Letters(text, Frame), ("points", "string", points), ("spacing", "float", fits)))) is > 40000 and <= TextPointSource.MaximumPoints, $"A Spacing of {fits} fits and is not far too large ({points}).");
            }
    }

    // The outlines of a font: parts that lie on each other are one outline, everything else stays bit for bit.
    private static void JoinedParts()
    {
        static SKPath Bars(params (int X0, int Y0, int X1, int Y1, bool Turned)[] bars)
        {
            var path = new SKPath();
            foreach (var (x0, y0, x1, y1, turned) in bars) path.AddRect(new(x0, -y1, x1, -y0), turned ? SKPathDirection.CounterClockwise : SKPathDirection.Clockwise);
            return path;
        }
        static double Area(IReadOnlyList<TextCurves.Knot> knots) => knots.Select((knot, i) => (double)knot.X * knots[(i + 1) % knots.Count].Y - (double)knots[(i + 1) % knots.Count].X * knot.Y).Sum() / 2;

        using (var cross = Bars((1000, 0, 2000, 3000, false), (0, 1000, 3000, 2000, false)))
        {
            var joined = TextOutlines.Read(cross);
            Require(joined is [{ Count: 12 } one] && Area(one) == -5e6 && one[0] == new TextCurves.Knot(1000, 3000) && one.Contains(new(1000, 2000)),
                "Two bars that cross are one outline, in the direction of the font and from its first knot.");
        }
        // A window: the frame has a hole, and a bar across makes two of it. A dot beside it stays the last outline.
        using (var window = Bars((0, 0, 4000, 4000, false), (1000, 1000, 3000, 3000, true), (500, 1800, 3500, 2200, false), (5000, 0, 5500, 500, false)))
            Require(TextOutlines.Read(window).Select(Area).ToArray() is [-16e6, 1.6e6, 1.6e6, -25e4], "Holes stay holes, in the other direction, after the outline they are in.");
        // Nothing lies on each other: the knots of the font, also where two parts share a corner.
        using (var apart = Bars((0, 0, 1000, 1000, false), (1000, 1000, 2000, 2000, false), (200, 200, 800, 800, true)))
            Require(TextOutlines.Read(apart) is [[{ X: 0, Y: 1000 }, _, _, _], [{ X: 1000, Y: 2000 }, _, _, _], [{ X: 200, Y: 800 }, _, _, _]], "Parts beside each other stay as they are.");

        // The bar of this font's A and the leg of its R are parts of their own. Joined, every line round an outline is closed.
        foreach (var weight in new[] { 100, 400, 700 })
        {
            var letters = TextFonts.Read("AR", "", "", weight, null, null);
            var file = Points(Node(letters, ("weight", "float", (double)weight), ("points", "string", "outline"), ("spacing", "float", .02)));
            Require(letters.Letters.All(letter => letter.Curves.Count == 2) && file.Indices.Length == 2 * Count(file), $"A and R are an outline and a hole each (weight {weight}).");
        }
    }

    // ---- fonts

    private static void Fonts()
    {
        var start = TextFonts.Read("LIBERA", "", "", 700, null, null);
        Require(start.Letters.Count == 6 && start.Lines is [[0, 1, 2, 3, 4, 5]] && start.Letters.All(letter => letter.State == TextLetterState.Drawn), "The font of the editor has the letters of LIBERA.");
        Require(start.Letters.Sum(letter => letter.Curves.Count) == 10 && start.Letters[2].Curves.Count == 3, "LIBERA has ten curves, the B three of them.");
        Require(start.CapHeight is > 2700 and < 3200 && start.Letters.All(letter => letter.Curves.SelectMany(curve => curve).All(knot => knot.Y is >= -100 and <= 3200)), "Letters stand on the base line, Y up.");
        Require(start.Fonts is [{ Maker.Length: > 0 } note] && note.Licence.Contains("SIL Open Font License", StringComparison.OrdinalIgnoreCase), "The font's own licence text is kept.");
        var definition = GraphNodeDefinition.Find(new(TextPointSource.TextKind))!;
        Require(definition.Parameters.Single(value => value.Id == TextPointSource.CurvesParameter).DefaultValue.GetString() == StartLetters(),
            "A new card holds the letters of its start text (--text-default-fixture writes them).");
        // Each letter once; a combining mark belongs to its letter; the ends of lines have one form.
        var twice = TextFonts.Read("AA\r\ne\u0301", "", "", 700, null, null);
        Require(twice.Text == "AA\ne\u0301" && twice.Lines is [[0, 0], [1]] && twice.Letters[1] is { Name: "\u00e9", State: TextLetterState.Drawn, Curves.Count: 3 }, "One letter is what a reader sees as one: e, its hole and its accent.");
        Require(TextFonts.Read("\u3042", "", "", 700, null, null).Letters[0].State == TextLetterState.Missing && TextFonts.Read("\u0628", "", "", 700, null, null).Letters[0].State == TextLetterState.Missing,
            "A letter that the font lacks is named, also one of a joined script.");

        // Without the font: what is stored stays, a new letter is marked, another font starts again.
        var stored = start with { Font = NoFont };
        var less = TextFonts.Read("BAR", NoFont, "", 700, stored, null);
        Require(!TextFonts.IsHere(NoFont, null) && less.Letters.All(letter => letter.State == TextLetterState.Drawn) && less.Letters[0] == stored.Letters[2] && less.Fonts == stored.Fonts && less.CapHeight == stored.CapHeight,
            "Stored letters need no font.");
        Require(TextFonts.Read("BAX", NoFont, "", 700, stored, null).Letters.Select(letter => letter.State).SequenceEqual([TextLetterState.Drawn, TextLetterState.Drawn, TextLetterState.NoFont]), "A new letter needs its font.");

        // A font file in the folder of the project is remembered from there.
        var folder = Directory.CreateTempSubdirectory("text-points-").FullName;
        try
        {
            var project = Path.Combine(folder, "Effect.lfxproj");
            var path = Path.Combine(Directory.CreateDirectory(Path.Combine(folder, "Fonts")).FullName, "Title.ttf");
            using (var from = AssetLoader.Open(new Uri("avares://Avalonia.Fonts.Inter/Assets/Inter-Bold.ttf")))
            using (var to = File.Create(path)) from.CopyTo(to);
            var name = TextFonts.FileName(path, project);
            var file = TextFonts.Read("LIBERA", name, "", 700, null, project);
            Require(name == "Fonts/Title.ttf" && TextFonts.IsFile(name) && TextFonts.IsHere(name, project) && !TextFonts.IsHere(name, null) && TextFonts.Weights(name, project).Count == 1 &&
                (file with { Font = "", Fonts = start.Fonts }).Encode().SequenceEqual(start.Encode()) && file.Fonts[0].Name == "Title.ttf", "A font file gives the same letters as the same font inside the editor.");
            Require(TextFonts.FileName(path, Path.Combine(folder, "Other", "A.lfxproj")) == path, "A file outside the project keeps its whole path.");
            File.WriteAllText(Path.Combine(folder, "Fonts", "Broken.ttf"), "no font");
            Require(!TextFonts.IsHere("Fonts/Broken.ttf", project), "A broken file is no font.");
        }
        finally { Directory.Delete(folder, true); }

        // The name table of a font, cut anywhere.
        byte[] table = [0, 0, 0, 1, 0, 18, 0, 3, 0, 1, 4, 9, 0, 13, 0, 4, 0, 0, 0, 79, 0, 75];
        Require(TextFonts.Names(table) is { Count: 1 } names && names[13] == "OK", "The licence text of a font is read.");
        for (var length = 0; length < table.Length; length++) Require(TextFonts.Names(table.AsSpan(0, length)).Count == 0, "A cut name table gives nothing.");
    }

    // #540, with the font of the editor: it is the same on every PC.
    private static void Pairs()
    {
        static TextCurves Read(string text, bool pairs, TextCurves? before = null, string font = "") => TextFonts.Read(text, font, "", 700, before, null, pairs: pairs);
        static double Width(TextCurves letters) => letters.Layout(1, 0, 1, 0)[0].X - letters.Layout(1, 0, 1, 1)[0].X;
        var (plain, paired) = (Read("AVA", false), Read("AVA", true));
        Require(plain.Places.Count == 0 && plain.Encode().AsSpan(0, 4).SequenceEqual("LFTC"u8) && paired.Pairs && paired.Places[0].Count == 3, "Without Pairs a text has no places, and its bytes are those of before.");
        Require(Width(paired) < Width(plain) - .05 && paired.Letters.Count == 2 && paired.Letters.Zip(plain.Letters).All(pair => pair.First.Form == "" && pair.First.Advance == pair.Second.Advance &&
            pair.First.Curves.Zip(pair.Second.Curves).All(curves => curves.First.SequenceEqual(curves.Second))), $"A and V stand closer ({Width(paired)}, {Width(plain)}), and their shapes do not change.");
        Require(Near(Width(Read("HH", true)), Width(Read("HH", false))), "Letters that are no pair keep their distance.");
        Require(Read("office", true).Lines[0].Count == 6 && Read("office", true).Letters.All(letter => letter.Form == ""), "Letters do not become one for ornament: f and i stay two.");

        // Without the font.
        var stored = Read("AVA\nTo", true) with { Font = NoFont };
        var moved = Read("To\nVA", true, stored, NoFont);
        Require(moved.Letters.All(letter => letter.State == TextLetterState.Drawn) && moved.Places[0].SequenceEqual(stored.Places[1]), "A line that stays keeps its pairs without the font.");
        Require(moved.Places[1].SequenceEqual([new(0, 0, 0, moved.Letters[moved.Lines[1][0]].Advance), new(1, 0, 0, moved.Letters[moved.Lines[1][1]].Advance)]), "In another line its letters stand at their plain distance.");
        Require(Read("AV", false, stored, NoFont).Letters.All(letter => letter.State == TextLetterState.NoFont), "Pairs off is another look, and needs the font.");
    }

    private static (double X0, double Y0, double X1, double Y1) Box(TextCurves letters, int entry)
    {
        var (index, x, y, _) = letters.Layout(1, 0, 1.2, .5)[entry];
        var knots = letters.Letters[index].Curves.SelectMany(curve => curve).ToArray();
        return (x + knots.Min(knot => knot.X) / 4096d, y + knots.Min(knot => knot.Y) / 4096d, x + knots.Max(knot => knot.X) / 4096d, y + knots.Max(knot => knot.Y) / 4096d);
    }

    private static void Vertical()
    {
        var (flat, turned) = (TextFonts.Read("HI", "", "", 700, null, null), TextFonts.Read("HI", "", "", 700, null, null, vertical: true));
        Require(turned.Letters.All(letter => letter.Form == "~") && turned.Letters[0].Curves[0].Select(knot => (knot.X, knot.Y)).ToHashSet().SetEquals(flat.Letters[0].Curves[0].Select(knot => (knot.Y, -knot.X))),
            "Latin letters are turned a quarter to the right.");
        var (h, i) = (Box(turned, 0), Box(turned, 1));
        Require(h.Y0 > i.Y1 && Math.Abs(h.X0 + h.X1) < .01 && Math.Abs(h.X1 - h.X0 - turned.CapHeight / 4096d) < .01, $"The word goes down, with the middle of its capitals on the line ({h}, {i}).");
        var two = TextFonts.Read("H\nI", "", "", 700, null, null, vertical: true);
        Require(Box(two, 0).X0 > Box(two, 1).X1, "The second line stands at the left of the first one.");
    }

    // What needs a font that the editor does not have: the first of these that is installed. CI without them proves only the part above.
    private static void Installed()
    {
        static string? First(string letters, params string[] families) => families.FirstOrDefault(family =>
        {
            using var face = SKFontManager.Default.MatchFamily(family);
            return face is not null && face.ContainsGlyphs(letters);
        });
        if (First("\u3042\u3001", "Yu Gothic", "Meiryo", "MS Gothic", "Hiragino Sans", "Noto Sans CJK JP", "Noto Sans JP") is { } kana)
        {
            var (flat, down) = (TextFonts.Read("\u6625\u3001\u300c\u3063\u30fc", kana, "", 400, null, null), TextFonts.Read("\u6625\u3001\u300c\u3063\u30fc", kana, "", 400, null, null, vertical: true));
            Require(down.Letters[0].Form == "" && down.Letters.Skip(1).All(letter => letter.Form.Length > 0), $"{kana}: a kanji keeps its shape; the comma, the bracket, the small kana and the long sign have another one.");
            var bar = Box(down, 4);
            Require(bar.Y1 - bar.Y0 > 3 * (bar.X1 - bar.X0), $"{kana}: the long sign stands ({bar}).");
            var (spring, comma) = (Box(down, 0), Box(down, 1));
            Require(Math.Abs(spring.X0 + spring.X1) < .1 && comma.X0 > 0 && comma.Y1 < spring.Y0, $"{kana}: the comma is below the kanji, at the right ({spring}, {comma}).");
            Require(Box(flat, 1).X0 > Box(flat, 0).X1, "Across it follows at the right.");
            // A Latin word inside: turned, and the comma behind it still has its vertical form.
            var mixed = TextFonts.Read("\u6625AV\u3001\uff11", kana, "", 400, null, null, vertical: true);
            string Form(int entry) => mixed.Letters[mixed.Lines[0][entry]].Form;
            Require(Form(0) == "" && Form(1) == "~" && Form(2) == "~" && Form(3) == down.Letters[1].Form && !Form(4).StartsWith('~'), $"{kana}: only the Latin word is turned.");
            var away = TextFonts.Read("\u3001\u6625", "", "", 400, null, null);
            Require(away.Letters[0].State == TextLetterState.Missing, "The font of the editor has no kana.");
            var stored = down with { Font = NoFont };
            var moved = TextFonts.Read("\u3001\u6625", NoFont, "", 400, stored, null, vertical: true);
            Require(moved.Letters.All(letter => letter.State == TextLetterState.Drawn) && moved.Letters[0].Form == down.Letters[1].Form && moved.Places[0][0] == stored.Places[0][1] with { Slot = 0 }, "Without the font a vertical letter moves with its form.");
        }
        else Console.WriteLine("Text: no Japanese font is installed; its vertical forms were not looked at.");

        if (First("\u0633\u0644\u0627\u0645", "Arial", "Segoe UI", "Geeza Pro", "Noto Sans Arabic", "DejaVu Sans") is { } arabic)
        {
            var peace = TextFonts.Read("\u0633\u0644\u0627\u0645", arabic, "", 400, null, null); // seen, lam, alif, meem
            Require(peace.Lines[0].Select(index => peace.Letters[index].Name).SequenceEqual(["\u0633", "\u0644\u0627", "\u0645"]), $"{arabic}: lam and alif are one shape, so they are one letter of three.");
            Require(peace.Letters[0].Form.Length > 0 && peace.Places[0].Select(place => place.Slot).SequenceEqual([2, 1, 0]) && Box(peace, 0).X0 > Box(peace, 2).X1, $"{arabic}: the first letter has its joined form and stands at the right.");
            Require(peace.Places[0][1].Tied && peace.Places[0][2].Tied && !peace.Places[0][0].Tied, $"{arabic}: no gap opens inside the word.");
            var file = Points(Node(peace, ("font", "string", arabic), ("weight", "int", 400)));
            Require(Column(file, "Letter").Distinct().SequenceEqual([0f, 1, 2]), "Letter counts shapes, in reading order.");
            // A number in it runs to the right.
            var number = TextFonts.Read("\u0633 12", arabic, "", 400, null, null);
            Require(number.Places[0].Select(place => place.Slot).SequenceEqual([3, 2, 0, 1]), $"{arabic}: a number behind an Arabic word stands at its left and runs to the right.");
            Require(TextFonts.Read("\u0644", NoFont, "", 400, peace with { Font = NoFont }, null).Letters[0].State == TextLetterState.NoFont, "A joined letter alone is another shape, and needs the font.");
        }
        else Console.WriteLine("Text: no Arabic font is installed; joined letters were not looked at.");
    }

    // ---- the card and the dialog

    private static GraphWorkspaceViewModel Open()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(new([], []));
        workspace.EnterLayer(GraphLayer.Attribute);
        return workspace;
    }

    private static void Card()
    {
        var graph = Open();
        var steps = graph.History.GetItems().Count;
        var node = graph.AddText(new("Hey", "", "", 400), 10, 20);
        Require(graph.History.GetItems().Count == steps + 1 && GraphWorkspaceViewModel.LettersOf(node)!.IsOf("Hey", "", "", 400), "Adding a text is one step with its letters.");
        graph.SetText(node, new("Hello", "", "", 700));
        graph.SetText(node, new("Hello", "", "", 700));
        Require(graph.History.GetItems().Count == steps + 2 && GraphWorkspaceViewModel.LettersOf(node)!.IsOf("Hello", "", "", 700), "A change in the dialog is one step, no change is none.");
        graph.History.Undo();
        node = graph.Nodes.Single(item => item.Id == node.Id);
        Require(GraphWorkspaceViewModel.TextOf(node) == new TextChoice("Hey", "", "", 400) && GraphWorkspaceViewModel.LettersOf(node)!.IsOf("Hey", "", "", 400), "Undo brings back the text and its letters together.");
        // Set like any parameter, as a tool does it.
        graph.SetParameter(node, TextPointSource.TextParameter, JsonSerializer.SerializeToElement("Yes"));
        graph.SetParameter(node, TextPointSource.WeightParameter, JsonSerializer.SerializeToElement(700));
        Require(GraphWorkspaceViewModel.LettersOf(node)!.IsOf("Yes", "", "", 700), "The letters follow a text that is set directly.");
        graph.SetParameter(node, TextPointSource.PairsParameter, JsonSerializer.SerializeToElement(true));
        graph.SetParameter(node, TextPointSource.VerticalParameter, JsonSerializer.SerializeToElement(true));
        Require(GraphWorkspaceViewModel.TextOf(node) is { Pairs: true, Vertical: true } && GraphWorkspaceViewModel.LettersOf(node) is { Pairs: true, Vertical: true, Places.Count: 1 }, "The letters follow the two switches.");
        graph.SetParameter(node, "size", JsonSerializer.SerializeToElement(2.0));
        while (graph.Nodes.Count > 0 && graph.History.Undo()) { }
        Require(graph.Nodes.Count == 0, "Undo takes the card away again.");
    }

    private static void Dialog()
    {
        var dialog = new TextEditorWindow(new("LIBERA", "", "", 700), null, null);
        dialog.Show();
        try
        {
            Pump(dialog);
            Require(dialog.CanAccept && dialog.Problem.Length == 0 && dialog.About.Contains("SIL Open Font License", StringComparison.OrdinalIgnoreCase) &&
                dialog.About.EndsWith(LocalizationService.Shared.Get("Text.Dialog.Licence"), StringComparison.Ordinal), "The dialog shows the maker and the licence text of the font, and one sentence.");
            dialog.Words.Text = "Hi \u3042";
            Require(!dialog.CanAccept && dialog.Problem.Contains('\u3042'), "A letter that no font has is named at once.");
            dialog.Words.Text = "  ";
            Require(!dialog.CanAccept, "An empty text cannot be accepted.");
            dialog.Words.Text = "Hi\r\nyou";
            Require(dialog.CanAccept && dialog.Choice == new TextChoice("Hi\nyou", "", "", 700), "The dialog gives the text with one form of line ends.");
            (dialog.Pairs.IsChecked, dialog.Vertical.IsChecked) = (true, true);
            Pump(dialog);
            Require(dialog.CanAccept && dialog.Choice is { Pairs: true, Vertical: true } && dialog.Letters is { Pairs: true, Vertical: true }, "The two switches change the letters at once.");
        }
        finally { dialog.Close(); }

        // On a PC without the font.
        var stored = TextFonts.Read("LIBERA", "", "", 700, null, null) with { Font = NoFont };
        var away = new TextEditorWindow(new("LIBERA", NoFont, "", 700), stored, null);
        away.Show();
        try
        {
            Pump(away);
            Require(away.CanAccept && away.Choice.Weight == 700 && away.About.Contains(LocalizationService.Shared.Get("Text.Dialog.NotHere"), StringComparison.Ordinal), "The dialog says that the font is not here, and the text stays.");
            away.Words.Text = "BAR";
            Require(away.CanAccept, "Stored letters may be moved and removed.");
            away.Words.Text = "BARX";
            Require(!away.CanAccept && away.Problem.Contains('X'), "A new letter needs the font.");
            away.Font.Choose("");
            Require(away.CanAccept && away.Letters!.Letters.Count == 4, "Another font takes all letters again.");
        }
        finally { away.Close(); }
    }

    // ---- pictures

    internal static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        _ = new ThemeSettingsService();
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.First(value => value.Id == id);
                PointSetDocumentationCapture.TextDialog(directory, $"text-dialog-{id}.png");
                PointSetDocumentationCapture.TextCurves(directory, $"text-curves-{id}.png",
                    Node(TextFonts.Read("LIBERA", "", "", 700, null, null), ("points", "string", "curves")));
                var graph = Open();
                graph.SelectNode(graph.AddText(new("LIBERA\nFX", "", "", 700), 40, 40));
                var flow = new Avalonia.Controls.Window { Width = 640, Height = 420, Content = new LayerFlowView { DataContext = graph } };
                flow.Show();
                try { Pump(flow); Save(flow, Path.Combine(directory, $"text-card-{id}.png")); }
                finally { flow.Close(); }
            }
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes); }
    }

    private static void Save(Avalonia.Controls.Window window, string path)
    {
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Width, (int)window.Height));
        bitmap.Render(window);
        bitmap.Save(path, PngBitmapEncoderOptions.Default);
    }

    private static void Pump(Avalonia.Controls.Window window)
    {
        for (var i = 0; i < 4; i++) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
    }

    private static bool Near(double a, double b) => Math.Abs(a - b) < 1e-4;

    private static readonly List<string> Failed = [];

    // One run names everything that is wrong.
    private static void Require(bool condition, string message)
    {
        if (!condition) Failed.Add(message);
    }
}
