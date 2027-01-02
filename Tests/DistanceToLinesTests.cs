using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;

/// <summary>#405: the Distance to Lines node: its numbers against exact answers, corners and joints without a seam, the grid of cells, and what is refused. A folder gets pictures.</summary>
internal static partial class DistanceToLinesTests
{
    private const uint Lines = ProceduralResourceSchema.LinesKind;

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Refused(Action action, string words)
    {
        try { action(); }
        catch (InvalidDataException error) { Require(error.Message.Contains(words, StringComparison.Ordinal), $"'{error.Message}' does not say '{words}'."); return; }
        throw new InvalidOperationException($"'{words}' was not refused.");
    }

    public static void Run(string? captureDirectory)
    {
        TestEnvironment.NativeLibrary();
        Tapered();
        Corners();
        TightCorners();
        Smooth();
        Sets();
        Grid();
        Saved();
        Limits();
        Preview();
        OfPointSets(captureDirectory);
        DrawnInTheEditor(captureDirectory);
        LineDistanceFixture.Check();
        SpawnableGroupPackage.Compile(LineDistanceFixture.Create());
        if (captureDirectory is not null) Capture(captureDirectory);
        Console.WriteLine("Distance to Lines checks passed.");
    }

    private static ProceduralPixelOperation Node(PictureLineStrip[] strips, bool round = false, float reach = .25f)
    {
        var op = ProceduralResourceSchema.CreatePixel(Lines, 0) with { Strips = strips, Mode = round ? 1 : 0 };
        op.Values[0] = reach;
        return op;
    }

    private static Func<float, float, float[]> Draw(PictureLineStrip[] strips, bool round = false, float reach = .25f) =>
        Draw(new ProceduralRecipe { Operations = [Node(strips, round, reach)], OutputRegister = PixelSource.Of(1, LineStripsParameter.Sets) });

    /// <summary>The numbers of a texture at any place, from Core.</summary>
    internal static Func<float, float, float[]> Draw(ProceduralRecipe recipe)
    {
        var node = new GraphNodeSnapshot(Guid.NewGuid(), new GraphNodeKind(ProceduralResourceSchema.TextureId), "", 0, 0, "", default);
        var program = PixelProgramCompiler.Compile("ProceduralTexture", recipe, node, Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));
        return Draw(program);
    }

    private static Func<float, float, float[]> Draw(PixelProgram program)
    {
        var bytes = program.Encode("ProceduralTexture", new ProceduralRecipe());
        var sample = Marshal.GetDelegateForFunctionPointer<Sample>(NativeLibrary.GetExport(NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath()), "libera_procedural_pixel_sample"));
        return (u, v) =>
        {
            var memory = GCHandle.Alloc(bytes, GCHandleType.Pinned);
            try
            {
                var rgba = new float[4];
                var status = sample(memory.AddrOfPinnedObject(), memory.AddrOfPinnedObject() + 48, (uint)(bytes.Length - 48) / 16, u, v, 0, 0, 0, rgba);
                Require(status == 0, $"Core refuses the program ({status}).");
                return rgba;
            }
            finally { memory.Free(); }
        };
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Sample(nint program, nint rows, uint count, float u, float v, double time, nint sampler, nint context, [Out] float[] rgba);

    private static IEnumerable<(float U, float V)> Places(int count, int seed = 405)
    {
        var random = new Random(seed);
        for (var place = 0; place < count; ++place) yield return (random.NextSingle(), random.NextSingle());
    }

    // A straight tapered piece: a polygon with four corners (sharp), and the shape around two circles (round).
    private static void Tapered()
    {
        PictureLineStrip[] strips = [new([new(.2f, .3f, .2f), new(.8f, .7f, .04f)])];
        var (sharp, round) = (Draw(strips), Draw(strips, true));
        var (dx, dy, length) = (.6, .4, Math.Sqrt(.52));
        foreach (var (u, v) in Places(3000))
        {
            // Along the middle line and across it.
            var (along, across) = (((u - .2) * dx + (v - .3) * dy) / length, Math.Abs((u - .2) * dy - (v - .3) * dx) / length);
            var slope = (.1 - .02) / length;
            var side = Segment(along, across, 0, .1, length, .02);
            var edge = Math.Min(side, Math.Min(Segment(along, across, 0, 0, 0, .1), Segment(along, across, length, 0, length, .02)));
            var wanted = along >= 0 && along <= length && across <= .1 - slope * along ? edge : -edge;
            Require(Math.Abs(sharp(u, v)[0] - Math.Clamp(wanted, -.25, .25)) < 2e-6, $"sharp at {u}, {v}: {sharp(u, v)[0]}, not {wanted}");
            // Round: the largest of all discs along the line is the exact answer. It has one maximum, so halving finds it.
            double Disc(double at) => .1 - .08 * at - Math.Sqrt(Math.Pow(along - length * at, 2) + across * across);
            var (low, high) = (0.0, 1.0);
            for (var step = 0; step < 100; ++step)
            {
                var (left, right) = (low + (high - low) / 3, high - (high - low) / 3);
                if (Disc(left) < Disc(right)) low = left; else high = right;
            }
            var disc = Disc((low + high) / 2);
            Require(Math.Abs(round(u, v)[0] - Math.Clamp(disc, -.25, .25)) < 2e-6, $"round at {u}, {v}: {round(u, v)[0]}, not {disc}");
        }
    }

    private static double Segment(double x, double y, double ax, double ay, double bx, double by)
    {
        var t = Math.Clamp(((x - ax) * (bx - ax) + (y - ay) * (by - ay)) / ((bx - ax) * (bx - ax) + (by - ay) * (by - ay)), 0, 1);
        return Math.Sqrt(Math.Pow(x - ax - (bx - ax) * t, 2) + Math.Pow(y - ay - (by - ay) * t, 2));
    }

    private static void Corners()
    {
        // A right angle: a sharp corner reaches out by the square root of two, a round one does not.
        PictureLineStrip[] angle = [new([new(.2f, .7f, .1f), new(.7f, .7f, .1f), new(.7f, .2f, .1f)])];
        Require(Math.Abs(Draw(angle)(.75f, .75f)[0]) < 1e-6 && Draw(angle)(.74f, .74f)[0] > .009f, "a sharp corner is filled");
        Require(Math.Abs(Draw(angle, true)(.75f, .75f)[0] - (.05f - .05f * MathF.Sqrt(2))) < 1e-6, "a round corner is a disc");
        // Very narrow: the corner is cut at four half widths.
        PictureLineStrip[] needle = [new([new(.3f, .5f, .04f), new(.7f, .5f, .04f), new(.3f, .52f, .04f)])];
        Require(Draw(needle)(.77f, .49825f)[0] > 0 && Draw(needle)(.79f, .498f)[0] < 0, "a narrow corner ends");
        // Closed: no ends, and the hole stays open.
        PictureLineStrip[] frame = [new([new(.2f, .2f, .1f), new(.8f, .2f, .1f), new(.8f, .8f, .1f), new(.2f, .8f, .1f)], true)];
        foreach (var round in new[] { false, true })
            Require(Draw(frame, round)(.2f, .5f)[0] > .0499f && Draw(frame, round)(.2f, .2f)[0] > .0499f && Math.Abs(Draw(frame, round)(.5f, .5f)[0] + .25f) < 1e-6, "a closed frame");
    }

    // #535: where a piece is shorter than its corners are deep, its sides crossed and left a hole. Every place beside the middle line is inside, and no distance jumps.
    private static void TightCorners()
    {
        PictureLineStrip Turning(float step, double turn, int seed)
        {
            var random = new Random(seed);
            var (x, y, heading) = (.5f, .5f, random.NextDouble() * 6.28);
            var points = new PictureLinePoint[9];
            for (var at = 0; at < points.Length; ++at)
            {
                points[at] = new(x, y, .05f * (1 - at / 12f));
                heading += (random.NextDouble() * 2 - 1) * turn;
                (x, y) = (x + (float)Math.Cos(heading) * step, y + (float)Math.Sin(heading) * step);
            }
            return new(points);
        }
        var strips = new List<PictureLineStrip>
        {
            new([new(.3f, .5f, .06f), new(.48f, .5f, .06f), new(.49f, .51f, .06f), new(.49f, .7f, .06f)]), // both corners of a short piece turn the same way
            new([new(.3f, .5f, .06f), new(.48f, .5f, .06f), new(.49f, .51f, .06f), new(.7f, .51f, .06f)]), // and not the same way
            new([new(.3f, .5f, .06f), new(.6f, .5f, .06f), new(.4f, .5f, .06f)]), // straight back
            new([new(.49f, .49f, .06f), new(.51f, .49f, .06f), new(.51f, .51f, .06f), new(.49f, .51f, .06f)], true), // a closed one with tight corners only
        };
        foreach (var (step, turn) in new[] { (.008f, 1.2), (.008f, 2.5), (.003f, 2.0), (.02f, 1.0) })
            for (var seed = 0; seed < 12; ++seed) strips.Add(Turning(step, turn, seed));
        foreach (var corners in new[] { 5, 8, 12 })
            strips.Add(new([.. Enumerable.Range(0, corners).Select(at => new PictureLinePoint(.5f + .012f * MathF.Cos(at * 2 * MathF.PI / corners), .5f + .012f * MathF.Sin(at * 2 * MathF.PI / corners), .04f))], true));
        foreach (var (strip, number) in strips.Select((strip, number) => (strip, number)))
        {
            var at = Draw([strip]);
            var points = strip.Points;
            for (var piece = 0; piece < points.Length - (strip.Closed ? 0 : 1); ++piece)
            {
                var (from, to) = (points[piece], points[(piece + 1) % points.Length]);
                var (dx, dy) = (to.X - from.X, to.Y - from.Y);
                var length = MathF.Sqrt(dx * dx + dy * dy);
                foreach (var along in new[] { .1f, .5f, .9f })
                    foreach (var across in new[] { -.6f, -.3f, 0, .3f, .6f })
                    {
                        var half = (from.Width + (to.Width - from.Width) * along) * .5f * across;
                        var (u, v) = (from.X + dx * along + dy / length * half, from.Y + dy * along - dx / length * half);
                        Require(at(u, v)[0] > 0, $"strip {number}: a hole in piece {piece} at {along}, {across}: {at(u, v)[0]}");
                    }
            }
            // A distance changes by no more than the way.
            foreach (var (u, v) in Places(600, number).Select(place => (.4f + place.U * .2f, .4f + place.V * .2f)))
                Require(Math.Abs(at(u, v)[0] - at(u + 1e-4f, v)[0]) <= 1.02e-4f, $"strip {number}: a jump at {u}, {v}: {at(u, v)[0]} and {at(u + 1e-4f, v)[0]}");
            // The cells decide nothing here either.
            PixelProgram Program(int cells) => new([new(PixelStepKind.Lines, 1, 0, PixelProgram.NoInput, PixelProgram.NoInput, PixelProgram.NoInput, 0, 0)],
                PictureLineTable.Rows([strip], false, .12f, cells), 1, 2, [], new(1, 0, 0, 1, true, false, new Dictionary<Guid, PixelNodeCost>(), 0));
            var (plain, fast) = (Draw(Program(1)), Draw(Program(16)));
            foreach (var (u, v) in Places(300, number)) Require(Math.Abs(plain(u, v)[0] - fast(u, v)[0]) < 1e-6, $"strip {number}: cells change {u}, {v}");
        }
        // A strip without a tight corner keeps its pieces and gets no row more.
        Require(PictureLineTable.Rows([new([new(.1f, .1f, .02f), new(.5f, .2f, .02f), new(.9f, .1f, .02f)])], false, .12f, 1)[0].Z == 2, "a wide corner needs no edges of its own");
        // The worst case: the most pieces, each far shorter than the line is wide.
        var spiral = new PictureLineStrip([.. Enumerable.Range(0, 4097).Select(at => new PictureLinePoint(.5f + .0001f * at * MathF.Cos(at * .03f), .5f + .0001f * at * MathF.Sin(at * .03f), .03f))]);
        var clock = System.Diagnostics.Stopwatch.StartNew();
        try { Console.WriteLine($"A spiral of 4,096 pieces: {PictureLineTable.Rows([spiral], false, .12f)[0].Z} parts in {clock.ElapsedMilliseconds} ms."); }
        catch (InvalidDataException error) { Require(error.Message.Contains("turn too tightly", StringComparison.Ordinal), error.Message); }
    }

    // Inside there is no seam where pieces meet, and nowhere does a distance change by more than the way: no streaks beside flat pieces and corners.
    private static void Smooth()
    {
        PictureLineStrip[] bolt = [new([new(.5f, .02f, .08f), new(.3f, .3f, .08f), new(.75f, .38f, .08f), new(.4f, .7f, .08f), new(.6f, .98f, .08f)])];
        foreach (var round in new[] { false, true })
        {
            var at = Draw(bolt, round);
            var points = bolt[0].Points;
            for (var piece = 0; piece + 1 < points.Length; ++piece)
                for (var step = piece == 0 ? 20 : 0; step <= (piece + 2 == points.Length ? 80 : 100); ++step)
                {
                    var (x, y) = (points[piece].X + (points[piece + 1].X - points[piece].X) * step / 100, points[piece].Y + (points[piece + 1].Y - points[piece].Y) * step / 100);
                    Require(at(x, y)[0] > .0399f, $"a seam in piece {piece} at {step} %: {at(x, y)[0]}");
                }
            const float way = 1f / 512;
            for (var x = 0; x < 128; ++x)
                for (var y = 0; y < 512; ++y)
                {
                    var (u, v) = ((x + .5f) / 128, (y + .5f) / 512);
                    Require(Math.Abs(at(u, v)[0] - at(u, v + way)[0]) <= way * 1.001f, $"a streak at {u}, {v}");
                }
        }
        // Light that ends sooner along a line: still without a jump at the joint.
        PictureLineStrip[] fading = [new([new(.1f, .5f, .04f), new(.5f, .5f, .04f, 2), new(.9f, .5f, .04f, 5)])];
        var fades = Draw(fading);
        Require(Math.Abs(fades(.1f, .57f)[0] + .05f) < 1e-6 && Math.Abs(fades(.5f, .57f)[0] + .1f) < 1e-6 && Math.Abs(fades(.499f, .57f)[0] - fades(.501f, .57f)[0]) < 1e-3, "light fall");
    }

    private static void Sets()
    {
        var strips = Enumerable.Range(0, 4).Select(set => new PictureLineStrip([new(.1f, .2f * (set + 1), .04f), new(.9f, .2f * (set + 1), .04f)], Set: set)).ToArray();
        var all = Draw(strips);
        for (var set = 0; set < 4; ++set)
        {
            var four = all(.5f, .2f * (set + 1));
            for (var other = 0; other < 4; ++other) Require(Math.Abs(four[other] - Math.Max(.02f - .2f * Math.Abs(set - other), -.25f)) < 1e-6, "each set has its own distance");
            // One output of the node has that number in all lanes.
            var one = Draw(new ProceduralRecipe { Operations = [Node(strips)], OutputRegister = PixelSource.Of(1, set) })(.5f, .2f * (set + 1));
            Require(one.All(value => value == four[set]), "an output for each set");
        }
    }

    // A tree of random lines, as branches of lightning have them.
    internal static PictureLineStrip[] Tree(int pieces, int seed)
    {
        var random = new Random(seed);
        var strips = new List<PictureLineStrip>();
        for (var left = pieces; left > 0;)
        {
            var count = Math.Min(left, 2 + random.Next(9));
            left -= count;
            var (x, y, heading) = (random.NextSingle(), random.NextSingle(), random.NextSingle() * 6.28f);
            var points = new PictureLinePoint[count + 1];
            for (var at = 0; at <= count; ++at)
            {
                points[at] = new(x, y, .02f * (1 - (float)at / count), 1 + random.Next(3));
                heading += random.NextSingle() * 2.4f - 1.2f;
                (x, y) = (x + MathF.Cos(heading) * .05f, y + MathF.Sin(heading) * .05f);
            }
            strips.Add(new(points, count > 2 && random.Next(6) == 0, random.Next(4)));
        }
        return [.. strips];
    }

    // The cells only leave out what decides nothing: every number is that of a picture without them.
    private static void Grid()
    {
        foreach (var round in new[] { false, true })
            foreach (var (pieces, reach) in new[] { (12, .12f), (75, .3f), (450, .12f), (450, .02f) })
            {
                var strips = Tree(pieces, pieces);
                PixelProgram Program(int cells) => new([new(PixelStepKind.Lines, 1, 0, PixelProgram.NoInput, PixelProgram.NoInput, PixelProgram.NoInput, 0, round ? 1 : 0)],
                    PictureLineTable.Rows(strips, round, reach, cells), 1, 2, [], new(1, 0, 0, 1, true, false, new Dictionary<Guid, PixelNodeCost>(), 0));
                var plain = Draw(Program(1));
                foreach (var cells in new[] { 8, 16, 64 })
                {
                    var fast = Draw(Program(cells));
                    foreach (var (u, v) in Places(1500).Concat(Places(1500).Select(place => (MathF.Round(place.U * cells) / cells, place.V))))
                    {
                        var (got, wanted) = (fast(u, v), plain(u, v));
                        for (var set = 0; set < 4; ++set)
                            Require(Math.Abs(got[set] - wanted[set]) < 1e-6, $"{pieces} pieces, {cells} cells, round {round}: set {set} at {u}, {v} is {got[set]}, not {wanted[set]}");
                    }
                }
            }
        var rows = PictureLineTable.Rows(Tree(1300, 1), false, .12f);
        var tests = rows[0].W / (rows[0].X * rows[0].X);
        Require(rows[0].X == 32 && tests < 60, $"{rows[0].X} cells, and a pixel of {rows[0].Z} pieces tests {tests}");
        Console.WriteLine($"{rows[0].Z} pieces, 32 cells: {rows.Length} rows, {tests:0.0} tests for each pixel.");
        // What an edit of the largest tree costs. The previews do both parts beside the window's thread (Task.Run).
        var watch = System.Diagnostics.Stopwatch.StartNew();
        for (var again = 0; again < 5; ++again) PictureLineTable.Rows(Tree(3500, 1), false, .12f);
        var table = watch.Elapsed.TotalMilliseconds / 5;
        var texture = GraphNodeDefinition.Find(new("ProceduralTexture"))!;
        var node = ProceduralGraph.WithRecipe(new(Guid.NewGuid(), texture.Kind, texture.Name, 0, 0, texture.PortType, texture.PortCategory),
            ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [Node(Tree(3500, 1))], OutputRegister = 1 });
        watch.Restart();
        for (var again = 0; again < 5; ++again) LiberaFx.Services.Procedural.ProceduralTexturePreview.Render(node, 0, default);
        Console.WriteLine($"3,500 lines: table {table:0.0} ms, whole preview of 128 pixels {watch.Elapsed.TotalMilliseconds / 5:0.0} ms.");
    }

    private static void Saved()
    {
        var definition = GraphNodeDefinition.Find(new("ImageDistanceToLines"))!;
        Require(LineStripsParameter.ToJson(ProceduralResourceSchema.CreatePixel(Lines, 0).Strips!).ToString() == LineStripsParameter.ToJson(LineStripsParameter.Parse(definition.Parameters.Single(value => value.Id == "strips").DefaultValue)).ToString(),
            "a new node has the lines of its file");
        var strips = Tree(40, 7);
        var texture = GraphNodeDefinition.Find(new("ProceduralTexture"))!;
        var node = ProceduralGraph.WithRecipe(new(Guid.NewGuid(), texture.Kind, texture.Name, 0, 0, texture.PortType, texture.PortCategory),
            ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [Node(strips, true, .2f)], OutputRegister = 1 });
        var read = ProceduralResourceSchema.ReadEffective(node).Operations[0];
        Require(read is { Mode: 1 } && read.Values[0] == .2f && read.Strips!.Length == strips.Length && read.Strips.Zip(strips).All(pair =>
            pair.First.Closed == pair.Second.Closed && pair.First.Set == pair.Second.Set && pair.First.Points.SequenceEqual(pair.Second.Points)), "strips come back as they were saved");
        bool Valid(string json) => LineStripsParameter.IsValid(JsonDocument.Parse(json).RootElement);
        Require(Valid("""[{"points": [[0, 0, 0.1], [1, 1, 0, 2]]}]""") && Valid("""[{"points": [[0, 0, 0.1], [1, 1, 0], [0, 1, 0]], "closed": true, "set": 3}]"""), "strips");
        foreach (var bad in new[] { "{}", """[{"points": [[0, 0, 0.1]]}]""", """[{"points": [[0, 0], [1, 1]]}]""", """[{"points": [[0, 0, 0.1], [0, 0, 0.1]]}]""", """[{"points": [[0, 0, 0.1], [1, 1, 0]], "set": 4}]""",
            """[{"points": [[0, 0, 0.1], [1, 1, 0]], "closed": true}]""", """[{"points": [[0, 0, -0.1], [1, 1, 0]]}]""", """[{"points": [[0, 0, 0.1], [1, 1, 0]], "colour": 1}]""", """[{"set": 1}]""" })
            Require(!Valid(bad), bad + " was taken");
    }

    private static void Limits()
    {
        void Check(ProceduralPixelOperation op, string kind = "ProceduralTexture") => ProceduralResourceSchema.Validate(new() { Operations = [op], OutputRegister = 1 }, kind);
        var line = new PictureLineStrip([new(0, 0, .1f), new(1, 1, .1f)]);
        Check(Node([line]));
        Refused(() => Check(Node([line]), "ProceduralMaterial"), "Put it in a Procedural Texture");
        Refused(() => Check(Node([])), "has no strips");
        Refused(() => Check(Node([line], reach: 0)), "reach");
        PictureLineStrip Long(int points) => new([.. Enumerable.Range(0, points).Select(at => new PictureLinePoint(at % 64 / 64f, at / 64 / 70f, .001f))]);
        Check(Node([Long(4097)]));
        Refused(() => Check(Node([Long(4098)])), "4097 pieces; one Distance to Lines node can have 4096");
        // The largest one fits into a program, also where all lines lie on each other.
        Draw([Long(4097)])(.5f, .5f);
        Refused(() => Check(ProceduralResourceSchema.CreatePixel(1, 0) with { Strips = [line] }), "Invalid procedural pixel operation");
    }

    // The editor's picture of a node: at the size it is asked for, and quick enough while lines are moved.
    private static void Preview()
    {
        var clock = System.Diagnostics.Stopwatch.StartNew();
        var frame = NoiseKindPictures.Render(Node(Tree(450, 3)), 72);
        Require(frame is { Width: 72, Height: 72 } && frame.Pixels.Where((_, at) => at % 4 == 2).Any(red => red > 0), "a node shows its picture");
        Console.WriteLine($"A preview of 72 pixels with 450 pieces takes {clock.ElapsedMilliseconds} ms.");
    }

    private static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        foreach (var round in new[] { false, true })
        {
            var lines = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.LinesKind, 0) with { Strips = [.. LineDistanceFixture.Strips[..2]] };
            lines.Values[0] = .12f;
            lines = lines with { Mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(lines.Kind)!.Value.Names, round ? "round" : "sharp") };
            var ramp = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.ColorRampKind, 1);
            ramp = PictureColorRamp.Write(ramp, [new(-.12f, 0, 0, 0, 1), new(-.03f, .15f, .2f, .6f, 1), new(0, .5f, .6f, 1, 1), new(.004f, 1, 1, 1, 1)],
                Array.IndexOf(ProceduralResourceSchema.PixelMode(ramp.Kind)!.Value.Names, "linear"));
            var picture = NoiseKindPictures.Render(ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [lines, ramp], OutputRegister = 2, Resolution = 512 }, 512);
            ((Avalonia.Media.Imaging.Bitmap)ProceduralPictureFile.ToBitmap(picture)).Save(Path.Combine(directory, round ? "lines-round.png" : "lines-sharp.png"), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
        }
    }
}
