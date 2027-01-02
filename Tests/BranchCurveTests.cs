using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>docs/design/branches.md: the lines of a Branches card, their attributes, and a Sweep that is as thick and as long on each line as these say.</summary>
internal static class BranchCurveTests
{
    private const string Stem = """[{"position":[0,0,0]},{"position":[0,1,0]}]""";

    public static void Run()
    {
        ByHand();
        SameSeed();
        OneAfterTheOther();
        Refusals();
        AsCoreDoes();
        Grows();
        Strikes();
        InAPicture();
        Console.WriteLine("Branches passed: places, angles and attributes, the same seed, a card after a card, what is refused, and a model and a picture of them.");
    }

    internal static float[] Of(ProceduralCurve curve, string name) => [.. curve.Parts!.Columns.Single(column => column.Name == name).Values.Where((_, index) => index % 4 == 0)];

    private static (float X, float Y, float Z)[][] Lines(ProceduralCurve curve)
    {
        var lines = new List<(float, float, float)[]>();
        var first = 0;
        foreach (var (count, _) in curve.Strips!)
        {
            lines.Add([.. Enumerable.Range(first, count).Select(knot => knot * ProceduralCurve.KnotFloats).Select(at => (curve.Knots[at], curve.Knots[at + 1], curve.Knots[at + 2]))]);
            first += count;
        }
        return [.. lines];
    }

    private static ProceduralCurve Trunk(string knots = Stem, string type = "bezier", bool closed = false) => ProceduralSplineKnots.Parse(type, closed, knots, "Trunk");
    private static bool Near(double a, double b) => Math.Abs(a - b) < 1e-5;

    // A stem of 1 m with a branch of half a metre to each side.
    private static void ByHand()
    {
        var rule = new BranchRule { Levels = 1, Count = 2, Angle = 90, Length = .5, Width = .6 };
        foreach (var ground in new[] { false, true })
        {
            var made = BranchCurves.Grow(ground ? Trunk("""[{"position":[0,0,0]},{"position":[0,0,1]}]""") : Trunk(), rule with { Ground = ground }, "Tree");
            var lines = Lines(made);
            Require(lines.Length == 3 && lines.All(line => line.Length == 2), "A stem and two branches, all straight.");
            double Up((float X, float Y, float Z) at) => ground ? at.Z : at.Y;
            Require(Near(Up(lines[1][0]), .25) && Near(Up(lines[2][0]), .75) && Near(Up(lines[1][1]), .25) && Near(Math.Abs(lines[1][1].X), .5) && Near(lines[2][1].X, -lines[1][1].X),
                "They start in the middle of each half, at right angles, one to each side.");
            Require(lines.SelectMany(line => line).All(at => Near(ground ? at.Y : at.Z, 0)), "All lie in the plane.");
            // The farthest tip is 0.75 + 0.5 m from the root.
            Require(Of(made, "Level").SequenceEqual([0f, 1, 1]) && Of(made, "Width").Zip([1, .6, .6]).All(pair => Near(pair.First, pair.Second)), "Levels and widths.");
            Require(Of(made, "Begin").Zip([0, .2, .6]).All(pair => Near(pair.First, pair.Second)) && Of(made, "Span").Zip([.8, .4, .4]).All(pair => Near(pair.First, pair.Second)),
                "Where each line is on the way from the root.");
        }
        var shorter = BranchCurves.Grow(Trunk(), rule with { LengthCurve = at => 1 - at }, "Tree");
        Require(Near(Math.Abs(Lines(shorter)[1][1].X), .375) && Near(Math.Abs(Lines(shorter)[2][1].X), .125), "Length by place.");
        var pulled = Lines(BranchCurves.Grow(Trunk(), rule with { Count = 1, Pull = (0, -2, 0) }, "Root"))[1];
        Require(pulled.Length > 2 && Near(pulled[^1].Y, 0) && pulled[1].Y < .5, "A pull bends a branch and leaves its start.");
        var turned = Lines(BranchCurves.Grow(Trunk(), rule with { Around = BranchRule.Places.Turn, Turn = 90, Count = 4 }, "Tree"));
        var (one, two) = (turned[1][1], turned[2][1]);
        Require(Near(one.X * two.X + one.Z * two.Z, 0) && Near(turned[3][1].X, -one.X) && Near(turned[3][1].Z, -one.Z), "Each a quarter of a turn further.");
    }

    private static void SameSeed()
    {
        var rule = new BranchRule { Levels = 2, Count = 4, Around = BranchRule.Places.Random, Random = .7, Kinks = 7, KinkSize = .1, Seed = 5 };
        var (one, same, other) = (BranchCurves.Grow(Trunk(), rule, "A"), BranchCurves.Grow(Trunk(), rule, "A"), BranchCurves.Grow(Trunk(), rule with { Seed = 6 }, "A"));
        Require(one.Knots.SequenceEqual(same.Knots) && !one.Knots.SequenceEqual(other.Knots) && one.Strips!.Count == 1 + 4 + 16, "The same seed gives the same lines.");
        var deeper = BranchCurves.Grow(Trunk(), rule with { Levels = 3 }, "A");
        Require(deeper.Knots.AsSpan(0, one.Knots.Length).SequenceEqual(one.Knots), "One more level leaves the others where they are.");
        var ends = Lines(one)[0];
        Require(ends[0] == (0, 0, 0) && ends[^1] == (0, 1, 0) && ends.Length == 9 && ends[1..^1].Any(at => Math.Abs(at.X) > .005), "Kinks leave both ends of a line.");
        Require(Lines(BranchCurves.Grow(Trunk(), rule with { KinkGiven = false }, "A"))[0].Length == 2, "The line that comes in stays as it is.");

        // Three shapes in one set; each is grown when its own farthest tip is there.
        var three = BranchCurves.Grow(Trunk(), rule with { Variants = 3 }, "A");
        var (kind, tips) = (Of(three, "Variant"), Of(three, "Begin").Zip(Of(three, "Span"), (begin, span) => begin + span).ToArray());
        for (var variant = 0; variant < 3; variant++)
            Require(kind.Count(value => value == variant) == 21 && Near(kind.Zip(tips).Where(pair => pair.First == variant).Max(pair => pair.Second), 1), $"Variant {variant} is a whole shape.");
        Require(!Lines(three)[1].SequenceEqual(Lines(three)[22]), "The variants differ.");
    }

    private static void OneAfterTheOther()
    {
        var spline = Node(PointSetTable.ProceduralSplineKind, "Stem", Value("knots", "string", Stem), Value("curveType", "string", "bezier"));
        NodeParameterSnapshot[] plain = [Value("levels", "int", 1), Value("count", "int", 2), Value("from", "float", 0), Value("to", "float", 1), Value("angle", "float", 90), Value("around", "string", "sides"),
            Value("kinks", "int", 0), Value("random", "float", 0)];
        var (first, second) = (Node(BranchPointSource.BranchKind, "First", plain), Node(BranchPointSource.BranchKind, "Second", [.. plain, Value("length", "float", .2)]));
        var output = Node(PointSetTable.OutputKind, "Tree", Value("name", "string", "Tree"));
        var graph = new GraphSnapshot([spline, first, second, output], [new(spline.Id, first.Id, "value", "points"), new(first.Id, second.Id, "value", "points"), new(second.Id, output.Id, "model", "points")]);
        var root = Attributes(graph);
        var made = PointSetTable.Extract(root).Sets.Single().Curve!;
        // The stem and its two branches, then two on each of these three.
        Require(Of(made, "Level").SequenceEqual([0f, 1, 1, 1, 1, 2, 2, 2, 2]), "The second card goes on from the levels of the first one.");
        var (begin, span) = (Of(made, "Begin"), Of(made, "Span"));
        Require(Near(begin[5] / span[1], (begin[1] + span[1] * .25) / span[1]) && Near(begin.Zip(span, (a, b) => a + b).Max(), 1), "Begin counts from the root of all.");
        Require(Near(span[5], span[1] * .2) && Near(Of(made, "Width")[5], .36), "Lengths and widths are those of the line before, times the setting.");

        // The letters of a text keep their number.
        var text = Node(TextPointSource.TextKind, "Word", Value("points", "string", "curves"));
        var letters = PointSetTable.Extract(Attributes(new([text, first, output], [new(text.Id, first.Id, "value", "points"), new(first.Id, output.Id, "model", "points")]))).Sets.Single().Curve!;
        var given = TextPointSource.Instance.Curve(text, "Word")!;
        Require(letters.Strips!.Count == given.Strips!.Count * 3 && Of(letters, "Letter").Distinct().Count() == 6 && letters.Strips.Take(given.Strips.Count).All(strip => strip.Closed), "The lines of a text branch, and know their letter.");
    }

    private static void Refusals()
    {
        var (branches, output) = (Node(BranchPointSource.BranchKind, "Branches"), Node(PointSetTable.OutputKind, "Tree", Value("name", "string", "Tree")));
        Expect("no lines to start from", () => PointSetTable.Extract(Attributes(new([branches, output], [new(branches.Id, output.Id, "model", "points")]))));
        foreach (var given in new[] { Node(PointSetTable.EngineSplineKind, "Path", Value("slot", "string", "Path")), Node(TextPointSource.TextKind, "Dots") })
            Expect($"'{given.Name}' has none", () => PointSetTable.Extract(Attributes(new([given, branches, output], [new(given.Id, branches.Id, "value", "points"), new(branches.Id, output.Id, "model", "points")]))));
        Expect("takes its own lines", () => PointSetTable.Extract(Attributes(new([branches, output], [new(branches.Id, branches.Id, "value", "points"), new(branches.Id, output.Id, "model", "points")]))));
        Expect("65536 at most", () => BranchCurves.Grow(Trunk(), new() { Levels = 6, Count = 64 }, "Tree"));
        Expect("no length", () => BranchCurves.Grow(Trunk("""[{"position":[0,1,0]},{"position":[0,1,0]}]"""), new(), "Tree"));
        var stem = Node(PointSetTable.ProceduralSplineKind, "Stem", Value("knots", "string", Stem));
        foreach (var (id, type, value, says) in new (string, string, object, string)[] { ("levels", "int", 7, "Levels"), ("from", "float", .99, "must not be before From"), ("random", "float", 2, "Random"), ("around", "string", "up", "no place 'up'") })
        {
            var wrong = branches with { Parameters = [Value(id, type, value)] };
            Expect(says, () => PointSetTable.Extract(Attributes(new([stem, wrong, output], [new(stem.Id, wrong.Id, "value", "points"), new(wrong.Id, output.Id, "model", "points")]))));
        }
    }

    // Runs smoothly through the knots of the stem, where Core says that the curve is.
    private static void AsCoreDoes()
    {
        const string knots = """[{"position":[0,0,0]},{"position":[1,2,0]},{"position":[3,1,1]},{"position":[2,-1,0]}]""";
        foreach (var closed in new[] { false, true })
        {
            var (curve, same) = (Trunk(knots, "catmullRom", closed), BranchCurves.Grow(Trunk(knots, "catmullRom", closed), new() { Levels = 0 }, "Same"));
            var (a, b) = (LiberaFx.Services.PointSets.CurvePreviewTable.Evaluate("Given", curve), LiberaFx.Services.PointSets.CurvePreviewTable.Evaluate("Same", same));
            Require(a.SegmentCount == b.SegmentCount, "As many parts.");
            for (var segment = 0; segment < a.SegmentCount; segment++)
                for (var step = 0; step <= LiberaFx.Services.PointSets.CurvePreviewTable.Steps; step++)
                    for (var lane = 0; lane < 3; lane++)
                        Require(Math.Abs(a.Sample(segment, step)[lane] - b.Sample(segment, step)[lane]) < 1e-4, $"Part {segment}, step {step}: the same curve.");
        }
    }

    /// <summary>A Sweep along the lines, as the guide has it.</summary>
    internal static GraphSnapshot Tree(string radius, string end, string stem, (int Segments, int Sides) skin, params NodeParameterSnapshot[] settings)
    {
        var sweep = Node(ProceduralGeometryGraph.SweepKind, "Lines", Value("path", "string", "pointSet"), Value("pointSet", "string", "Tree"), Value("segments", "int", skin.Segments), Value("sides", "int", skin.Sides),
            Value("radius", "float", .05), Value("end", "float", 1), Value("exposed", "string", "radius,end"));
        var result = Node(ProceduralGeometryGraph.ResultKind, "Result");
        var model = Node("ProceduralModel", "Tree") with { ChildGraph = new([sweep, result], [new(sweep.Id, result.Id, "geometry", "value")]) };
        var spline = Node(PointSetTable.ProceduralSplineKind, "Stem", Value("knots", "string", stem), Value("curveType", "string", "bezier"));
        var branches = Node(BranchPointSource.BranchKind, "Branches", settings);
        var graph = ModelInPlanTests.Effect(model, ("Tree", branches));
        graph = graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Kind != GraphLayers.AttributeKind ? node : node with
            {
                ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, spline], Connections = [.. node.ChildGraph.Connections, new(spline.Id, branches.Id, "value", "points")] }
            })]
        };
        var drawn = graph.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind)).Id;
        var readers = new[] { "Width", "Begin", "Span", "Variant" }.Where(name => (radius + end).Contains(name, StringComparison.Ordinal))
            .ToDictionary(name => name, name => Node(PointAttributeReadSchema.Kind, name, Value("attribute", "string", name)));
        graph = graph with { Nodes = [.. graph.Nodes, .. readers.Values] };
        foreach (var (value, text) in new[] { (0, radius), (3, end) })
        {
            if (text.Length == 0) continue;
            var made = ExpressionNodes.ToNodes(graph, drawn, ProceduralResourceSchema.ScalarPort(sweep.Id, value), text, null, readers.ToDictionary(pair => pair.Value.Id, pair => pair.Key));
            graph = graph with { Nodes = [.. graph.Nodes, .. made.Nodes], Connections = [.. graph.Connections, .. made.Wires] };
        }
        return graph;
    }

    private static void Grows()
    {
        // A stem of 1 m, and a branch of half a metre to each side at 0.25 and 0.75 m; the farthest tip is at 1.25 m.
        NodeParameterSnapshot[] settings = [Value("levels", "int", 1), Value("count", "int", 2), Value("from", "float", 0), Value("to", "float", 1), Value("angle", "float", 90), Value("around", "string", "sides"),
            Value("kinks", "int", 0), Value("random", "float", 0), Value("width", "float", .5)];
        var whole = Vertices(Tree("Width * 0.05", "", Stem, (8, 6), settings), 0);
        // A line that is not there yet is a point at its start.
        double High(float[][] of) => of.Where(vertex => Math.Abs(vertex[0]) + Math.Abs(vertex[2]) > 1e-3).Max(vertex => vertex[1]);
        double Out(float[][] of, double low, double high) => of.Where(vertex => vertex[1] > low && vertex[1] < high).Max(vertex => Math.Abs(vertex[0]));
        Require(Math.Abs(High(whole) - 1) < 1e-4 && Math.Abs(Out(whole, .2, .3) - .5) < 1e-4 && Math.Abs(whole.Max(vertex => Math.Abs(vertex[2])) - .05) < 2e-3, "The stem is as thick as the radius.");
        // From the line of the branch: which corner of the six points to the side is not said.
        var thick = whole.Where(vertex => Math.Abs(vertex[0]) > .1 && vertex[1] < .5).Max(vertex => Math.Sqrt(vertex[2] * vertex[2] + (vertex[1] - .25) * (vertex[1] - .25)));
        Require(Math.Abs(thick - .025) < 1e-3, $"A branch is half as thick, and not {thick}.");
        foreach (var time in new[] { .1, .4, .7, 1 })
        {
            var grown = Vertices(Tree("Width * 0.05", "(time() - Begin) / Span", Stem, (8, 6), settings), time);
            var reach = time * 1.25;
            Require(Math.Abs(High(grown) - Math.Max(Math.Min(reach, 1), reach > .75 ? .775 : 0)) < 2e-2, $"At {time} the stem is {reach} m long, and not {High(grown)}.");
            foreach (var (start, low, high) in new[] { (.25, .2, .3), (.75, .7, .8) })
                if (reach > start + .1) Require(Math.Abs(Out(grown, low, high) - Math.Min(reach - start, .5)) < 2e-3, $"At {time} the branch that starts at {start} is {Math.Min(reach - start, .5)} m long.");
                else if (reach < start) Require(grown.All(vertex => Math.Abs(vertex[0]) < .0501 || vertex[1] < low || vertex[1] > high), $"At {time} the branch at {start} is not there.");
        }
    }

    /// <summary>The lightning of the guide (docs/site/branches.md): four bolts in one Point Set, and a play shows one of them.</summary>
    internal static GraphSnapshot Strike(string chosen) => Tree("Width * 0.04", $"(time() * 8 - Begin) / Span - abs(Variant - {chosen}) * 1000", """[{"position":[0,9,0]},{"position":[0,0,0]}]""", (4, 5),
        Value("levels", "int", 2), Value("count", "int", 5), Value("from", "float", .1), Value("to", "float", .9), Value("angle", "float", 35), Value("around", "string", "random"), Value("length", "float", .45),
        Value("width", "float", .5), Value("kinks", "int", 15), Value("kinkSize", "float", .1), Value("random", "float", .6), Value("variants", "int", 4));

    private static void Strikes()
    {
        var bolts = Enumerable.Range(0, 4).Select(number => Vertices(Strike(number.ToString(System.Globalization.CultureInfo.InvariantCulture)), 1)).ToArray();
        static bool Same(float[][] one, float[][] other) => one.Length == other.Length && one.Zip(other).All(pair => pair.First.SequenceEqual(pair.Second));
        for (var one = 0; one < bolts.Length; one++)
            for (var other = 0; other < one; other++) Require(!Same(bolts[one], bolts[other]), "Four bolts, and no two alike.");
        var random = Vertices(Strike("randomInt(min: 0, max: 3)"), 1);
        Require(bolts.Count(bolt => Same(bolt, random)) == 1, "A play shows one of them.");
        Require(bolts[0].Min(vertex => vertex[1]) < .1 && bolts[0].Max(vertex => vertex[1]) > 8.9, "It reaches from the sky to the ground.");
    }

    private static void InAPicture()
    {
        var made = BranchCurves.Grow(Trunk(), new() { Levels = 1, Count = 2, Angle = 90, Width = .5 }, "Veins");
        var strips = PictureCurveLines.Strips(made, new("Veins", PictureLineSource.Front, .1f, .02f));
        Require(strips.Length == 3 && strips.Select(strip => strip.Points[0].Width).SequenceEqual([.02f, .01f, .01f]), "The lines of a picture get thinner.");
    }

    private static GraphSnapshot Attributes(GraphSnapshot graph)
    {
        var root = GraphLayers.Ensure(new([], []), GraphLayer.Attribute, out var layer);
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = graph } : node)] };
    }

    private static float[][] Vertices(GraphSnapshot graph, double time)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        var index = JsonDocument.Parse(package.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray().ToList()
            .FindIndex(item => item.GetProperty("kind").GetString() == "ProceduralModel");
        return ProceduralModelPlayback.Mesh(SpawnableGroupPackageBinary.Serialize(package), package.RootRenderConfiguration, index, "", [], time).Vertices;
    }

    private static void Expect(string says, Action run)
    {
        try { run(); }
        catch (InvalidDataException error) when (error.Message.Contains(says, StringComparison.Ordinal)) { return; }
        catch (InvalidDataException error) { throw new InvalidOperationException($"Expected '{says}' and got: {error.Message}"); }
        throw new InvalidOperationException($"'{says}' was not said.");
    }

    private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Node(string kind, string name, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? throw new InvalidOperationException(kind);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
