using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>docs/design/join-lines.md: the card Join Lines makes one Point Set of the lines of several cards, and a Fill, a Sweep or Branches read it as any other.</summary>
internal static class JoinLinesTests
{
    private const string Square = """[{"position":[0,0,0]},{"position":[2,0,0]},{"position":[2,2,0]},{"position":[0,2,0]}]""", Triangle = """[{"position":[0.5,0.5,0]},{"position":[1,1.5,0]},{"position":[1.5,0.5,0]}]""",
        Bow = """[{"position":[0,0,0]},{"position":[1,1,0]},{"position":[2,0,0]}]""";

    public static void Run()
    {
        InOrder();
        Attributes();
        WithOtherCards();
        Refusals();
        Smooth();
        Console.WriteLine("Join Lines: the lines of up to eight cards in one Point Set, each with its own direction, type and attributes.");
    }

    private static void InOrder()
    {
        var (square, triangle, bow) = (Line("Square", Square, true), Line("Triangle", Triangle, true), Line("Bow", Bow, false));
        var joined = Joined(square, triangle, bow);
        Require(joined.Strips!.SequenceEqual([(4, true), (3, true), (3, false)]) && joined is { Type: ProceduralCurve.Bezier, Parts: null, KnotCount: 10 }, "Three lines are three strips, open or closed as they are.");
        var alone = new[] { square, triangle, bow }.SelectMany(card => ProceduralSplineKnots.Read(card, "A").Knots);
        Require(joined.Knots.SequenceEqual(alone), "The knots are those of the lines, one after the other.");
        Require(Joined(triangle, square).Strips!.SequenceEqual([(3, true), (4, true)]), "The order is that of the inputs.");
        // A card alone is what it is, and one that comes in twice counts once.
        var one = Joined(square);
        Require(one.Strips is null && one.Closed && one.Knots.SequenceEqual(ProceduralSplineKnots.Read(square, "A").Knots) && Joined(square, square).KnotCount == 4, "One card gives its own line.");
        // Join Lines takes Join Lines.
        var (inner, outer, output) = (Node(JoinedLines.JoinKind, "Inner"), Node(JoinedLines.JoinKind, "Outer"), Output());
        var graph = new GraphSnapshot([square, triangle, bow, inner, outer, output],
            [new(square.Id, inner.Id, "lines1", "points"), new(triangle.Id, inner.Id, "lines2", "points"), new(inner.Id, outer.Id, "lines1", "points"), new(bow.Id, outer.Id, "lines2", "points"), new(outer.Id, output.Id, "model", "points")]);
        Require(Set(graph).Knots.SequenceEqual(joined.Knots), "Joined in two cards they are the same.");
    }

    private static void Attributes()
    {
        var (word, line) = (Node(TextPointSource.TextKind, "Word", Value("points", "string", "curves")), Line("Line", Bow, false));
        var (letters, both) = (TextPointSource.Instance.Curve(word, "A")!, Joined(word, line));
        Require(both.Parts!.Strips.SequenceEqual([.. letters.Parts!.Strips, 1]), "A line beside a text is a part of its own, and the letters stay letters.");
        foreach (var column in letters.Parts.Columns)
            Require(both.Parts.Columns.Single(item => item.Name == column.Name) is var same && same.Values.Take(column.Values.Length).SequenceEqual(column.Values) &&
                same.Values.Skip(column.Values.Length).SequenceEqual(new float[4]), $"'{column.Name}' of the letters stays, and the line has 0.");
        // Lines without attributes that come in one after the other stay together, so one is a hole in the other.
        Require(Joined(word, Line("Square", Square, true), Line("Hole", Triangle, true)).Parts!.Strips.SequenceEqual([.. letters.Parts.Strips, 2]), "A ring and its hole beside a text.");
        Require(Joined(line, word, Line("Square", Square, true)).Parts!.Strips.SequenceEqual([1, .. letters.Parts.Strips, 1]), "Each keeps its place.");

        var (stem, branches) = (Line("Stem", Bow, false), Node(BranchPointSource.BranchKind, "Branches", Value("levels", "int", 1), Value("count", "int", 2), Value("kinks", "int", 0)));
        var (join, output) = (Node(JoinedLines.JoinKind, "Lines"), Output());
        var tree = Set(new([stem, branches, line, join, output],
            [new(stem.Id, branches.Id, "value", "points"), new(branches.Id, join.Id, "lines1", "points"), new(line.Id, join.Id, "lines2", "points"), new(join.Id, output.Id, "model", "points")]));
        float Last(string name) => tree.Parts!.Columns.Single(column => column.Name == name).Values[^4];
        Require(tree.Strips!.Count == 4 && Last("Width") == 1 && Last("Span") == 1 && Last("Begin") == 0 && Last("Level") == 0, "A line without branches is as wide as it is, and there from start to end.");

        // Branches on joined lines: each line has its own.
        var (on, two) = (Node(BranchPointSource.BranchKind, "On", Value("levels", "int", 1), Value("count", "int", 2), Value("kinks", "int", 0)), Line("Two", Square, false));
        var grown = Set(new([line, two, join, on, output], [new(line.Id, join.Id, "lines1", "points"), new(two.Id, join.Id, "lines2", "points"), new(join.Id, on.Id, "value", "points"), new(on.Id, output.Id, "model", "points")]));
        Require(grown.Strips!.Count == 6, $"Two lines with two branches each are six, not {grown.Strips.Count}.");
    }

    // The outer ring and the hole in it reach one Fill.
    private static void WithOtherCards()
    {
        var (square, hole, join, output) = (Line("Square", Square, true), Line("Hole", Triangle, true), Node(JoinedLines.JoinKind, "Lines"), Output());
        var attributes = Layer(new([square, hole, join, output], [new(square.Id, join.Id, "lines1", "points"), new(hole.Id, join.Id, "lines2", "points"), new(join.Id, output.Id, "model", "points")]));
        var (fill, result) = (Node(ProceduralGeometryGraph.FillKind, "Fill", Value("pointSet", "string", "A")), Node(ProceduralGeometryGraph.ResultKind, "Result"));
        var model = Node("ProceduralModel", "Plate") with { ChildGraph = new([fill, result], [new(fill.Id, result.Id, "geometry", "value")]) };
        var sprite = new GraphSnapshot([.. attributes.Nodes, model], []);
        Require(PointSetTable.Extract(sprite).Sets.Single().Curve!.Strips!.Count == 2, "The Point Set of the Fill has both lines.");
    }

    private static void Refusals()
    {
        void Refused(GraphSnapshot graph, string says)
        {
            try { Set(graph); }
            catch (InvalidDataException error) when (error.Message.Contains(says, StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException($"'{says}' was not said.");
        }
        var (join, output, line) = (Node(JoinedLines.JoinKind, "Lines"), Output(), Line("Line", Bow, false));
        Refused(new([join, output], [new(join.Id, output.Id, "model", "points")]), "'Lines' has no lines");
        foreach (var other in new[] { Node(PointSetTable.EngineSplineKind, "Rail"), Node(TextPointSource.TextKind, "Dots") })
            Refused(new([line, other, join, output], [new(line.Id, join.Id, "lines1", "points"), new(other.Id, join.Id, "lines2", "points"), new(join.Id, output.Id, "model", "points")]), $"and '{other.Name}' has none that are known before the game runs");
        Refused(new([join, output], [new(join.Id, join.Id, "lines1", "points"), new(join.Id, output.Id, "model", "points")]), "takes its own lines");
        ProceduralCurve With(int width) => new(ProceduralCurve.Bezier, false, new float[32]) { Parts = new([1], [new("Glow", width, false, new float[4])]) };
        try { JoinedLines.Join([("One", With(1)), ("Two", With(3))], "A"); throw new InvalidOperationException("Two sorts of 'Glow' were joined."); }
        catch (InvalidDataException error) when (error.Message.Contains("'One' and 'Two' have different values of the name 'Glow'", StringComparison.Ordinal)) { }
        try { JoinedLines.Join([("One", With(1)), ("Big", new(ProceduralCurve.Bezier, false, new float[16 * 65535]))], "A"); throw new InvalidOperationException("Too many knots were joined."); }
        catch (InvalidDataException error) when (error.Message.Contains("65,537 knots together", StringComparison.Ordinal)) { }
    }

    // Core gives a smooth line its handles, so it can stand beside one with corners.
    private static void Smooth()
    {
        var (corners, smooth) = (Line("Corners", Square, true), Line("Smooth", Bow, false, "catmullRom"));
        var joined = Joined(corners, smooth);
        Require(joined.Type == ProceduralCurve.Bezier && joined.Knots.AsSpan(0, 64).SequenceEqual(ProceduralSplineKnots.Read(corners, "A").Knots), "The line with corners keeps them.");
        // Through (0, 0), (1, 1), (2, 0) the smooth curve is level in the middle.
        Require(Math.Abs(joined.Knots[5 * 16 + 7]) < 1e-5f && joined.Knots[5 * 16 + 6] > .1f && Math.Abs(joined.Knots[5 * 16 + 6] + joined.Knots[5 * 16 + 3]) < 1e-5f, "The smooth line has the handles that Core finds.");
    }

    private static ProceduralCurve Joined(params GraphNodeSnapshot[] cards)
    {
        var (join, output) = (Node(JoinedLines.JoinKind, "Lines"), Output());
        return Set(new([.. cards.DistinctBy(card => card.Id), join, output], [.. cards.Select((card, index) => new GraphConnectionSnapshot(card.Id, join.Id, $"lines{index + 1}", "points")), new(join.Id, output.Id, "model", "points")]));
    }

    private static ProceduralCurve Set(GraphSnapshot attributes) => PointSetTable.Extract(Layer(attributes)).Sets.Single().Curve!;
    private static GraphSnapshot Layer(GraphSnapshot attributes)
    {
        var root = GraphLayers.Ensure(new([], []), GraphLayer.Attribute, out var layer);
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = attributes } : node)] };
    }

    private static GraphNodeSnapshot Output() => Node(PointSetTable.OutputKind, "Output", Value("name", "string", "A"));
    private static GraphNodeSnapshot Line(string name, string knots, bool closed, string type = "bezier") =>
        Node(PointSetTable.ProceduralSplineKind, name, Value("knots", "string", knots), Value("curveType", "string", type), Value("closed", "bool", closed));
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
