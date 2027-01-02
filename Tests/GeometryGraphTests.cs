using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>#192: the graph of a Procedural Model as rows, the edits of its stack, its limits and its error texts.</summary>
internal static class GeometryGraphTests
{
    public static void Run()
    {
        SameAsAList();
        Edits();
        Petals();
        BranchEdits();
        Places();
        PointSets();
        Sweeps();
        Revolves();
        Errors();
        Console.WriteLine("Geometry graph passed: the bytes of a chain, petals, edits and free nodes, pins, limits, errors.");
    }

    private static Guid Id(int number) => new(number, 0, 0, new byte[8]);

    private static GraphNodeSnapshot Node(int id, string kind, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? throw new InvalidOperationException($"{kind} is missing.");
        return new(Id(id), definition.Kind, kind["Geometry".Length..] + id, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
    }

    private static GraphConnectionSnapshot Wire(int from, int to, string port = "geometry") => new(Id(from), Id(to), port, "value");

    private static byte[] Encode(GraphSnapshot graph)
    {
        var recipe = ProceduralGeometryGraph.ToRecipe(graph);
        ProceduralResourceSchema.Validate(recipe, "ProceduralModel");
        return Encode(recipe);
    }

    private static byte[] Encode(ProceduralRecipe recipe) => GeometryPlanWriter.Encode(GeometryPlanWriter.Steps(ProceduralGeometryGraph.Rows(recipe), _ => 0));

    // One node for each modifier, in a row: the bytes of the list that a Procedural Model has kept until now.
    private static void SameAsAList()
    {
        var nodes = new List<GraphNodeSnapshot> { Node(1, "GeometryShape", ("shape", "string", "Plane"), ("segmentsU", "int", 2), ("segmentsV", "int", 1)) };
        var wires = new List<GraphConnectionSnapshot>();
        var modifiers = new List<ProceduralModifier>();
        for (var kind = 0; kind < ProceduralResourceSchema.ModifierNames.Length; kind++)
        {
            var values = new float[16];
            var saved = new List<(string, string, object)> { ("customPivot", "bool", true) };
            for (var index = 0; index < 16; index++)
                if (ProceduralResourceSchema.ModelParameterName(kind, index) is { } name)
                {
                    values[index] = index == 3 ? 0 : .25f + index / 32f;
                    saved.Add((ProceduralGraph.ParameterId(name), "float", values[index]));
                }
            nodes.Add(Node(kind + 2, "Geometry" + ProceduralResourceSchema.ModifierNames[kind], [.. saved]));
            wires.Add(Wire(kind + 1, kind + 2));
            modifiers.Add(new() { Id = Id(kind + 2), Kind = kind, Flags = kind == 9 ? 11u : 3u, SmoothBelow = kind == 12 ? 30u : 0, Values = values });
        }
        nodes.Add(Node(99, "GeometryResult"));
        wires.Add(Wire(nodes.Count - 1, 99));
        var recipe = new ProceduralRecipe { Shape = 14, SegmentsU = 2, SegmentsV = 1, Modifiers = [.. modifiers] };
        var wanted = Encode(recipe);
        Require(Encode(new GraphSnapshot(nodes.ToArray(), wires.ToArray())).SequenceEqual(wanted), "A row of nodes must make the bytes of the list.");
        nodes.Reverse();
        Require(Encode(new GraphSnapshot(nodes.ToArray(), wires.ToArray())).SequenceEqual(wanted), "The saved order of the nodes must not matter.");
        var made = ProceduralGeometryGraph.FromRecipe(recipe, Id(500), ownStages: false);
        Require(Encode(made).SequenceEqual(wanted) && made.Nodes.Count == nodes.Count, "A list made into nodes must keep its bytes.");
        Require(made.Nodes.All(node => nodes.All(other => other.Id != node.Id)), "Nodes of another owner need ids of their own.");
        foreach (var kind in Enumerable.Range(0, ProceduralResourceSchema.ModifierNames.Length))
            Encode(new ProceduralRecipe { Shape = 14, SegmentsU = 2, SegmentsV = 1, Modifiers = [ProceduralGeometryGraph.CreateModifier(kind)] });
    }

    private static GraphSnapshot Chain() => new(
    [
        Node(1, "GeometryShape", ("shape", "string", "Leaf"), ("segmentsU", "int", 4), ("segmentsV", "int", 2)),
        Node(2, "GeometryBend", ("angle", "float", 40f), ("exposed", "string", "angle")),
        Node(3, "GeometryTaper"),
        Node(7, "GeometryResult"),
        Node(8, "GeometryTwist", ("exposed", "string", "angle")) // reaches nothing: no step, and no error for its empty input
    ], [Wire(1, 2), Wire(2, 3), Wire(3, 7), Wire(2, 8)]);

    // An edit of the stack keeps the nodes it does not show, and the places of the others.
    private static void Edits()
    {
        var graph = Chain();
        var recipe = ProceduralGeometryGraph.ToRecipe(graph);
        Require(recipe.Modifiers.Select(item => item.Id).SequenceEqual([Id(2), Id(3)]) && recipe.Modifiers[0].Exposed == 1, "The stack is the line to the result.");
        var edited = GeometryGraphEdits.Remove(GeometryGraphEdits.Insert(graph, Id(3), new("GeometryNoise"), out var noise), Id(2));
        Require(ProceduralGeometryGraph.ToRecipe(edited).Modifiers.Select(item => item.Id).SequenceEqual([Id(3), noise]), "The edited line.");
        Require(edited.Nodes.Select(node => node.Id).Order().SequenceEqual(new[] { Id(1), Id(3), Id(7), Id(8), noise }.Order()), "A free node stays; a removed modifier goes.");
        Require(edited.Connections.All(edge => edge.SourceNodeId != Id(2) && edge.TargetNodeId != Id(2)), "No wire of a removed modifier stays.");
        var longer = ProceduralGeometryGraph.FromRecipe(new ProceduralRecipe(), Id(500));
        foreach (var _ in recipe.Modifiers) longer = GeometryGraphEdits.Insert(longer, ProceduralGeometryGraph.Read(longer)[^1].Id, new("GeometryBend"), out var _);
        Require(longer.Nodes.Select(node => (node.X, node.Y)).Order().SequenceEqual([(80, 80), (480, 80), (780, 80), (1080, 80)]), "New modifiers stand in one row before the result.");
        // Both nodes with an exposed value have a pin, also in a graph that cannot compile.
        Require(ProceduralGeometryGraph.PinModifiers(graph).Select(item => item.Id).SequenceEqual([Id(2), Id(3), Id(8)]), "The pins: the line first.");
        var broken = graph with { Connections = [Wire(2, 3), Wire(3, 2)] };
        Require(ProceduralGeometryGraph.PinModifiers(broken).Count == 3, "A circle must not hide the pins.");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("ProceduralModel"))!;
        var ports = ProceduralResourceSchema.Effective(definition, null, graph).InputPorts!;
        Require(ports.Count == 2 && ports[0].Id == ProceduralResourceSchema.ScalarPort(Id(2), 0), "Only exposed values are pins.");
    }

    private static GraphSnapshot PetalGraph(int points) => new(
    [
        Node(1, "GeometryShape", ("shape", "string", "Leaf"), ("segmentsU", "int", 4), ("segmentsV", "int", 2)),
        Node(2, "GeometryBend", ("angle", "float", 40f)),
        Node(3, "GeometryShape", ("shape", "string", "Cylinder"), ("segmentsU", "int", points), ("segmentsV", "int", 1), ("capped", "bool", false)),
        Node(4, "GeometryCopyToPoints", ("scaleFrom", "float", .8f), ("scaleTo", "float", 1.2f), ("seed", "int", -1)),
        Node(5, "GeometryShape", ("shape", "string", "Sphere")),
        Node(6, "GeometryMerge"),
        Node(7, "GeometryResult"),
        Node(8, "GeometryTwist") // reaches nothing: no step, and no error for its empty input
    ], [Wire(1, 2), Wire(2, 4), Wire(3, 4, "points"), Wire(4, 6, "geometry1"), Wire(5, 6, "geometry3"), Wire(6, 7)]);

    private static void Petals()
    {
        var rows = ProceduralGeometryGraph.Read(PetalGraph(12));
        var steps = GeometryPlanWriter.Steps(rows, _ => 0);
        Require(steps.Select(step => step.Operation).SequenceEqual([GeometryOperation.Shape, GeometryOperation.Modifier, GeometryOperation.Shape,
            GeometryOperation.CopyToPoints, GeometryOperation.Shape, GeometryOperation.Merge]), "Every node after what it reads, in the order of the inputs.");
        Require(steps[3].Inputs is [1u, 2u] && steps[5].Inputs is [3u, 4u], "A Copy to Points reads the geometry, then the points; a Merge leaves out empty inputs.");
        Require(steps[3].Copies is { Source: 0, Count: 0, Align: true, Seed: uint.MaxValue, Scale: [.8f, 1.2f] }, "The values of the copies.");
        GeometryBudget.Check(rows, _ => 0);
        var recipe = ProceduralGeometryGraph.ToRecipe(PetalGraph(12));
        Require(recipe.GeometryRows!.Count == 6 && recipe.Modifiers is [{ Kind: 1 }], "A graph with branches keeps its rows.");
        Require(Error(() => ProceduralGeometryGraph.FromRecipe(recipe, Id(500))).Contains("branches", StringComparison.Ordinal), "Branches are not a list of modifiers.");
    }

    // The number of copies is the number of places: vertices that a seam splits are one. The error text tells it.
    private static void Places()
    {
        (string Shape, ulong Count)[] wanted = [("Plane", 15), ("Box", 98), ("Cylinder", 14), ("Sphere", 6), ("Torus", 8), ("Leaf", 11),
            ("Cross", 30), ("Coil", 12), ("Cone", 10), ("Disk", 9), ("EvenSphere", 162), ("EvenHemisphere", 92), ("RoundedBox", 386)];
        foreach (var (name, count) in wanted)
        {
            var row = new GeometryRow(Id(2), new("GeometryShape"), "Points", [], new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, name), SegmentsU = 4, SegmentsV = 2 });
            var text = Error(() => GeometryBudget.Check([new(Id(1), new("GeometryShape"), "Plane", [], new ProceduralRecipe { Shape = 14, SegmentsU = 255, SegmentsV = 127 }),
                row, new(Id(3), new("GeometryCopyToPoints"), "Copies", [0, 1], Copies: new(true, 1, 1, 1, [0, 0, 0], [0, 0, 0]))], _ => 0));
            var made = FormattableString.Invariant($"{256 * 128 * count:N0}");
            Require(text.Contains($"'Copies' makes {made} vertices", StringComparison.Ordinal), $"{name} has {count} places, but: {text}");
        }
    }

    // The stack of the petals: Leaf, Bend, Cylinder, Copy to Points, Sphere, Merge.
    private static void BranchEdits()
    {
        var graph = PetalGraph(12);
        string Rows(GraphSnapshot edited)
        {
            Encode(edited);
            return string.Join(' ', ProceduralGeometryGraph.Read(edited).Select(row => row.Kind.Value["Geometry".Length..] + (row.Inputs.Count == 0 ? "" : $"({string.Join(',', row.Inputs)})")));
        }
        const string Petals = "Shape Bend(0) Shape CopyToPoints(1,2) Shape Merge(3,4)";
        Require(Rows(graph) == Petals, Rows(graph));
        var twisted = GeometryGraphEdits.Insert(graph, Id(3), new("GeometryTwist"), out var twist);
        Require(Rows(twisted) == "Shape Bend(0) Shape Twist(2) CopyToPoints(1,3) Shape Merge(4,5)", "A modifier goes into the branch of its card: " + Rows(twisted));
        Require(twisted.Nodes.Any(node => node.Id == Id(8)) && twisted.Connections.Count == graph.Connections.Count + 1, "Free nodes stay.");
        Require(Rows(GeometryGraphEdits.Remove(twisted, twist)) == Petals, "Removing it joins the branch again.");
        Require(Rows(GeometryGraphEdits.Move(twisted, twist, Id(2), before: false)) == "Shape Bend(0) Twist(1) Shape CopyToPoints(2,3) Shape Merge(4,5)", "A card can move to another branch.");
        Require(Rows(GeometryGraphEdits.Move(twisted, twist, Id(2), before: true)) == "Shape Twist(0) Bend(1) Shape CopyToPoints(2,3) Shape Merge(4,5)", "Or before a card of it.");
        Require(ReferenceEquals(GeometryGraphEdits.Move(graph, Id(5), Id(2), before: true), graph), "A Shape starts a branch and does not move.");
        Require(Rows(GeometryGraphEdits.Remove(graph, Id(4))) == "Shape Bend(0) Shape Merge(1,2)" &&
            GeometryGraphEdits.Remove(graph, Id(4)).Nodes.All(node => node.Id != Id(3)), "The points of a removed Copy to Points go with it.");
        Require(Rows(GeometryGraphEdits.Remove(graph, Id(5))) == "Shape Bend(0) Shape CopyToPoints(1,2) Merge(3)", "A Merge can lose an input.");
        Require(Error(() => GeometryGraphEdits.Remove(graph, Id(3))) == "'CopyToPoints4' needs 'Shape3'. Remove 'CopyToPoints4' first.", "The points of a Copy to Points cannot go alone.");
        Require(Error(() => GeometryGraphEdits.Move(graph, Id(4), Id(3), before: false)).Contains("is only there for", StringComparison.Ordinal), "A Copy to Points cannot be its own points.");
        var single = ProceduralGeometryGraph.FromRecipe(new ProceduralRecipe(), Id(500));
        var merged = GeometryGraphEdits.Insert(GeometryGraphEdits.Insert(single, single.Nodes[0].Id, new("GeometryMerge"), out var merge), merge, new("GeometryCopyToPoints"), out _);
        Require(Rows(merged) == "Shape Shape Merge(0,1) Shape CopyToPoints(2,3)", "Merge and Copy to Points bring a Shape for their second input: " + Rows(merged));
        Require(merged.Nodes.All(node => merged.Nodes.All(other => other == node || Math.Abs(other.X - node.X) >= 280 || Math.Abs(other.Y - node.Y) >= 260)), "New nodes get free places.");
        var row = ProceduralGeometryGraph.Read(graph)[3];
        var changed = ProceduralGeometryGraph.Read(GeometryGraphEdits.Set(graph, row with { Name = "Ring", Copies = row.Copies! with { Align = false } }))[3];
        Require(changed is { Name: "Ring", Copies: { Align: false, ScaleTo: 1.2f, Seed: uint.MaxValue } } && changed.CustomName == "Ring", "The values of a card go to its node.");
    }

    // Copy to Points on Point Sets: no Points input, a slot for each set, and a count that the runtime puts in.
    private static void PointSets()
    {
        var graph = PetalGraph(12);
        string Rows(GraphSnapshot edited) => string.Join(' ', ProceduralGeometryGraph.Read(edited).Select(row => row.Kind.Value["Geometry".Length..] + (row.Inputs.Count == 0 ? "" : $"({string.Join(',', row.Inputs)})")));
        var ring = GeometryGraphEdits.SetPoints(graph, Id(4), "Ring");
        Require(Rows(ring) == "Shape Bend(0) CopyToPoints(1) Shape Merge(2,3)" && ring.Nodes.All(node => node.Id != Id(3)), "The points of before go: " + Rows(ring));
        Require(ring.Nodes.Any(node => node.Id == Id(8)), "A free node stays.");
        var row = ProceduralGeometryGraph.Read(ring)[2];
        Require(row.Copies is { PointSet: "Ring", PointSetIndex: -1, ScaleFrom: .8f, Seed: uint.MaxValue }, "The other values stay.");
        Require(ProceduralGeometryGraph.Read(GeometryGraphEdits.Set(ring, row with { Copies = row.Copies! with { Align = false } }))[2].Copies is { PointSet: "Ring", Align: false }, "An edit of a value keeps the Point Set.");
        var steps = GeometryPlanWriter.Steps(ProceduralGeometryGraph.Read(ring), _ => 0);
        Require(steps[2] is { Inputs: [1u], Copies: { Source: 1, Slot: 0, Count: 0, Moving: false } }, "The step leaves the count to the runtime.");
        Encode(ring);
        // As in Nodes, where a wire to the Points input can stay: it is not read.
        var wired = graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == Id(4) ? ring.Nodes.Single(item => item.Id == Id(4)) : node)] };
        Require(Encode(wired).SequenceEqual(Encode(ring)), "The wire of an input that is not read does nothing.");
        Require(Rows(GeometryGraphEdits.Remove(wired, Id(4))) == "Shape Bend(0) Shape Merge(1,2)", "Such a step can go.");
        var back = GeometryGraphEdits.SetPoints(ring, Id(4), null);
        Require(Rows(back) == Rows(graph) && Encode(GeometryGraphEdits.SetPoints(wired, Id(4), null)).SequenceEqual(Encode(graph)), "Back to a geometry: the wired one, or a new Shape.");
        // A set that two steps read has one slot.
        var both = GeometryGraphEdits.Insert(ring, Id(4), new(ProceduralGeometryGraph.CopyKind), out var second);
        int[] Slots(string name) => [.. GeometryPlanWriter.Steps(ProceduralGeometryGraph.Read(GeometryGraphEdits.SetPoints(both, second, name)), _ => 0).Where(step => step.Copies is not null).Select(step => (int)step.Copies!.Slot)];
        Require(Slots("Ring") is [0, 0] && Slots("Line") is [0, 1], "One slot for each Point Set.");
        var many = ring;
        foreach (var set in Enumerable.Range(0, 40))
            many = GeometryGraphEdits.SetPoints(GeometryGraphEdits.Insert(many, Id(2), new(ProceduralGeometryGraph.CopyKind), out var added), added, "Set " + set);
        var read = GeometryPlanWriter.Steps(ProceduralGeometryGraph.Read(many), _ => 0).Where(step => step.Copies is not null).Select(step => (int)step.Copies!.Slot).Order();
        Require(read.SequenceEqual(Enumerable.Range(0, 41)) && ProceduralGeometryGraph.PointSetRows(ProceduralGeometryGraph.Read(many)).Length == 41, "#356: a model reads as many Point Sets as one wants: 41 slots.");
        // A Sweep along the same Point Set reads the same slot; another path does not need it.
        var tube = GeometryGraphEdits.SetSource(GeometryGraphEdits.Insert(ring, Id(4), new(ProceduralGeometryGraph.MergeKind), out var merge), Id(1), new(ProceduralGeometryGraph.ShapeKind));
        var branch = tube.Nodes.Single(node => tube.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.TargetNodeId == merge && edge.TargetPortId == "geometry2")).Id;
        tube = GeometryGraphEdits.SetSource(tube, branch, new(ProceduralGeometryGraph.SweepKind));
        uint[] Sweep(int path, string set)
        {
            var sweep = ProceduralGeometryGraph.Read(tube).Single(item => item.Id == branch);
            var edited = GeometryGraphEdits.Set(tube, sweep with { Sweep = sweep.Sweep! with { Path = path, PointSet = set } });
            Require(ProceduralGeometryGraph.PointSetReaders(edited).Count() == (path == GeometrySweep.PointSetPath ? 2 : 1), "The readers.");
            return [.. GeometryPlanWriter.Steps(ProceduralGeometryGraph.Read(edited), _ => 0).Where(step => step.Sweep is not null || step.Copies is not null).Select(step => step.Sweep?.Slot ?? step.Copies!.Slot).Order()];
        }
        Require(Sweep(3, "Ring") is [0, 0] && Sweep(3, "Line") is [0, 1] && Sweep(0, "Line") is [0, 0], "The slots of a Sweep.");
    }

    // A Sweep starts a branch, as a Shape does: its values, its curves, its pins and its counts.
    private static void Sweeps()
    {
        static GraphSnapshot Graph(params (string, string, object)[] values) => new([Node(1, "GeometrySweep", values), Node(2, "GeometryTwist"), Node(3, "GeometryResult")], [Wire(1, 2), Wire(2, 3)]);
        var graph = Graph(("path", "string", "helix"), ("length", "float", 4f), ("pathRadius", "float", .2f), ("pathRadiusTo", "float", 1.5f), ("turns", "float", 3f),
            ("segments", "int", 40), ("section", "string", "strip"), ("sides", "int", 2), ("sweepDegrees", "float", 90f), ("capped", "bool", true), ("radius", "float", .3f), ("twist", "float", 45f),
            ("start", "float", .1f), ("end", "float", .9f), ("textureV", "string", "tile"), ("tileLength", "float", .5f), ("exposed", "string", "radius,end"),
            ("radiusCurve", "curve", new object[] { new { time = 0, value = -1, interpolation = "linear" }, new { time = 1, value = 1 } }),
            ("twistCurve", "curve", new object[] { new { time = 0, value = 2, interpolation = "constant" }, new { time = .5, value = 3, @in = 1, @out = 2 } }));
        var row = ProceduralGeometryGraph.Read(graph)[0];
        var rule = GeometryPlanWriter.Steps([row], _ => 1).Single().Sweep!;
        Require(rule is { Path: 2, Section: 1, Segments: 40, Sides: 2, Capped: true, Tile: true, Animated: 1, Length: 4, PathRadius: [.2f, 1.5f], Turns: 3, SweepDegrees: 90,
            TileLength: .5f, Values: [.3f, 45, .1f, .9f] }, "The values of a Sweep.");
        Require(rule.RadiusCurve[16] == 0 && rule.RadiusCurve[48] == .5f && rule.RadiusCurve[64] == 1 && rule.TwistCurve[31] == 2 && rule.TwistCurve[32] == 3 && rule.TwistCurve[64] == 3,
            "The curves at 65 places; a radius is not negative.");
        Require(ProceduralGeometryGraph.Values(row).All(value => NodeParameter.IsValidValue(value.Type, value.Value)) &&
            Encode(GeometryGraphEdits.Set(graph, row)).SequenceEqual(Encode(graph)), "The values of a card go to its node and come back.");
        Require(ProceduralGeometryGraph.ToRecipe(graph) is { GeometryRows.Count: 2, Modifiers: [{ Kind: 0 }] } recipe && ProceduralGeometryGraph.PinValues(recipe, Id(1)) is [.3f, 45, .1f, .9f, ..], "The recipe keeps the rows.");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("ProceduralModel"))!;
        Require(ProceduralResourceSchema.Effective(definition, null, graph).InputPorts!.Select(port => port.Id)
            .SequenceEqual([ProceduralResourceSchema.ScalarPort(Id(1), 0), ProceduralResourceSchema.ScalarPort(Id(1), 3)]), "Radius and End are pins.");
        // Which values change while playing.
        uint Animated(uint wired) => row.Sweep!.Animated(wired);
        Require(Animated(0) == 0 && Animated(1) == 1 && Animated(2) == 1 && Animated(4) == 2 && Animated(8) == 2 && Animated(9) == 3, "Radius and twist, start and end.");
        GeometryBudget.Check([row], _ => 9);
        // A spline of the game moves, so the lower limits apply.
        var large = row with { Sweep = new GeometrySweep { Path = GeometrySweep.PointSetPath, PointSet = "Path", Segments = 256, Sides = 64 } };
        GeometryBudget.Check([large], _ => 0);
        large = large with { Sweep = large.Sweep! with { Follows = true } };
        Require(Error(() => GeometryBudget.Check([large], _ => 0)).Contains("16,705 vertices; a model that changes while playing can have 16,384", StringComparison.Ordinal), "The limit of a Sweep that follows.");
        Require(Error(() => GeometryBudget.Check([large with { Sweep = large.Sweep! with { Corners = 2 } }], _ => 0)).Contains("16,835 vertices", StringComparison.Ordinal), "Each corner of the path adds a ring.");
        Require(GeometryPlanWriter.Steps([large], _ => 0).Single().Sweep is { Moving: true, Animated: 0 } && !(large.Sweep! with { Path = 0 }).Follows, "Only a spline moves.");
        // The card: a Shape as a Sweep and back, with its place and wires.
        var swapped = GeometryGraphEdits.SetSource(PetalGraph(12), Id(1), new(ProceduralGeometryGraph.SweepKind));
        Require(ProceduralGeometryGraph.Read(swapped)[0].Sweep is { Path: 0, Radius: .1f } && ProceduralGeometryGraph.Read(swapped).Count == 6, "A Shape as a Sweep.");
        Require(ProceduralGeometryGraph.Read(GeometryGraphEdits.SetSource(swapped, Id(1), new(ProceduralGeometryGraph.ShapeKind)))[0].Shape is not null, "And back.");
        // The numbers of points: those of Core (liberafx_geometry_plan_sweep_tests has the same cases).
        ulong Made((string, string, object)[] values, uint wired)
        {
            var sweep = ProceduralGeometryGraph.Read(Graph(values))[0];
            var text = Error(() => GeometryBudget.Check([new(Id(8), new("GeometryShape"), "Plane", [], new ProceduralRecipe { Shape = 14, SegmentsU = 255, SegmentsV = 127 }), sweep,
                new(Id(9), new("GeometryCopyToPoints"), "Copies", [0, 1], Copies: new(true, 1, 1, 1, [0, 0, 0], [0, 0, 0]))], id => id == Id(1) ? wired : 0));
            var made = System.Text.RegularExpressions.Regex.Match(text, "makes ([0-9,]+) vertices").Groups[1].Value.Replace(",", "", StringComparison.Ordinal);
            return ulong.Parse(made, System.Globalization.CultureInfo.InvariantCulture) / (256 * 128);
        }
        (string, string, object) Text(string id, string value) => (id, "string", value);
        (string, string, object)[] circle = [Text("path", "circle"), ("sides", "int", 4), ("segments", "int", 8), ("capped", "bool", true)];
        Require(Made(circle, 0) == 32, "A closed path has one place for its two ends.");
        Require(Made(circle, 4) == 4 * 9 + 2, "A part that changes has two ends, and caps.");
        Require(Made([.. circle, ("twist", "float", 90f)], 0) == 32 && Made([.. circle, ("twist", "float", 45f)], 0) == 38, "A twist of whole sides meets.");
        Require(Made([Text("section", "strip"), ("sides", "int", 1), ("segments", "int", 8)], 0) == 18, "A strip is open.");
        var twisted = ProceduralGeometryGraph.Read(Graph([.. circle, ("twist", "float", 100f)]))[0].Sweep!;
        Require(twisted.FittingTwists() is (90, 180) && (twisted with { Twist = -100 }).FittingTwists() is (-180, -90) && (twisted with { Twist = 180 }).FittingTwists() is null, "The twists that fit.");
        void Wrong(string text, params (string, string, object)[] values) => Expect(Graph(values), text);
        Wrong("'Sweep1' has Start 0.8 and End 0.2: End must be larger.", ("start", "float", .8f), ("end", "float", .2f));
        Wrong("'Sweep1' needs 3 to 128 sides.", ("sides", "int", 2));
        Wrong("'Sweep1' needs 1 to 256 segments along the path.", ("segments", "int", 257));
        Wrong("'Sweep1' needs a path that is longer than 0.", ("length", "float", 0f));
        Wrong("'Sweep1' needs a radius that is not negative.", ("radius", "float", -1f));
        Wrong("invalid value for Radius along the path", ("radiusCurve", "curve", Array.Empty<object>()));
        Wrong("invalid value for Twist along the path", ("twistCurve", "curve", new object[] { new { time = .5, value = 1 }, new { time = .5, value = 2 } }));
    }

    // A Revolve is the same step with a profile that turns: its node, its card, its pins, its counts and its messages.
    private static void Revolves()
    {
        static GraphSnapshot Graph(params (string, string, object)[] values) => new([Node(1, "GeometryRevolve", values), Node(2, "GeometryTwist"), Node(3, "GeometryResult")], [Wire(1, 2), Wire(2, 3)]);
        GeometrySweepRule Rule(GeometryRow row) => GeometryPlanWriter.Steps([row], _ => 0).Single().Sweep!;
        var graph = Graph(("path", "string", "flat"), ("height", "float", 3f), ("innerRadius", "float", .2f), ("outerRadius", "float", 2f), ("radiusOrHeight", "float", -.5f), ("segments", "int", 20),
            ("sides", "int", 24), ("sweepDegrees", "float", 180f), ("capped", "bool", true), ("flipped", "bool", true), ("twist", "float", 45f), ("start", "float", .1f), ("end", "float", .9f),
            ("textureV", "string", "tile"), ("tileLength", "float", .5f), ("exposed", "string", "radiusOrHeight,end"),
            ("radiusCurve", "curve", new object[] { new { time = 0, value = -1, interpolation = "linear" }, new { time = 1, value = 1 } }));
        var row = ProceduralGeometryGraph.Read(graph)[0];
        Require(Rule(row) is { Path: 4, Section: 3, Segments: 20, Sides: 24, Tile: true, Length: 3, PathRadius: [.2f, 2], SweepDegrees: 180, TileLength: .5f, Values: [-.5f, 45, .1f, .9f] } rule &&
            rule.RadiusCurve[0] == -1, "The values of a Revolve; only a height can be below 0.");
        Require(ProceduralGeometryGraph.Values(row).All(value => NodeParameter.IsValidValue(value.Type, value.Value)) &&
            Encode(GeometryGraphEdits.Set(graph, row)).SequenceEqual(Encode(graph)), "The values of a card go to its node and come back.");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("ProceduralModel"))!;
        Require(ProceduralResourceSchema.Effective(definition, null, graph).InputPorts!.Select(port => (port.Id, port.Name))
            .SequenceEqual([(ProceduralResourceSchema.ScalarPort(Id(1), 0), "Height"), (ProceduralResourceSchema.ScalarPort(Id(1), 3), "End")]), "The pins of a Revolve.");
        // A new one stands, and has no faces inside out. A curve below 0 is held at the axis.
        var made = GeometryGraphEdits.SetSource(PetalGraph(12), Id(1), new(ProceduralGeometryGraph.RevolveKind));
        Require(ProceduralGeometryGraph.Read(made)[0] is { Sweep: { Revolves: true, Path: 0, Radius: .5f } } first && Rule(first) is { Path: 0, Section: 2, Sides: 32 }, "A Shape as a Revolve.");
        Require(Rule(row with { Sweep = row.Sweep! with { Path = 0, Radius = 1 } }).RadiusCurve[0] == 0, "A radius is not negative.");
        // Every number of the node is one of its definition.
        var own = GraphNodeDefinition.Find(new(ProceduralGeometryGraph.RevolveKind))!.Parameters.Select(parameter => parameter.Id).ToHashSet();
        Require(ProceduralGeometryGraph.Values(row).All(value => own.Contains(value.Id) || value.Id == ProceduralGraph.ExposedParameter), "No value without a parameter.");
        // The limits, with and without caps; a flat profile has none.
        string Large(params (string, string, object)[] values)
        {
            var one = ProceduralGeometryGraph.Read(Graph([.. values, ("segments", "int", 256), ("sides", "int", 128)]))[0];
            return Error(() => GeometryBudget.Check([one, new(Id(9), new("GeometryArray"), "Array", [0], Modifier: new ProceduralModifier { Kind = 10, Flags = 1, Count = 2 })], _ => 0));
        }
        Require(Large(("capped", "bool", true)).Contains($"{2 * (129 * 257 + 2 * 130):N0} vertices", StringComparison.Ordinal), "The vertices of a Revolve with caps.");
        Require(Large(("capped", "bool", true), ("path", "string", "flat")).Contains($"{2 * 129 * 257:N0} vertices", StringComparison.Ordinal), "A flat one has no caps.");
        void Wrong(string text, params (string, string, object)[] values) => Expect(Graph(values), text);
        Wrong("'Revolve1' needs an inner and an outer radius that are not the same.", ("path", "string", "flat"), ("innerRadius", "float", 1f));
        Wrong("'Revolve1' needs a height of more than 0.", ("height", "float", 0f));
        Wrong("'Revolve1' needs 3 to 128 segments around the axis.", ("sides", "int", 2));
        Wrong("'Revolve1' needs 1 to 256 segments along the profile.", ("segments", "int", 257));
        Wrong("'Revolve1' needs a radius that is not negative.", ("radiusOrHeight", "float", -1f));
        Wrong("invalid value for Profile", ("path", "string", "circle"));
        Expect(new([Node(1, "GeometrySweep", ("path", "string", "flat")), Node(3, "GeometryResult")], [Wire(1, 3)]), "invalid value for Path");
    }

    private static void Errors()
    {
        var graph = Chain();
        GraphSnapshot Without(int from, int to) => graph with { Connections = [.. graph.Connections.Where(edge => edge.SourceNodeId != Id(from) || edge.TargetNodeId != Id(to))] };
        GraphSnapshot With(params GraphConnectionSnapshot[] wires) => graph with { Connections = [.. graph.Connections, .. wires] };
        Expect(Without(3, 7), "Wire a geometry node to 'Result7'.");
        Expect(Without(1, 2), "'Bend2' needs a geometry in its 'Geometry' input.");
        Expect(With(Wire(3, 2)), "'Bend2' takes one geometry in its 'Geometry' input.");
        Expect(Without(1, 2) with { Connections = [.. Without(1, 2).Connections, Wire(3, 2)] }, "reads its own value: the geometry nodes are wired in a circle.");
        Expect(graph with { Nodes = [.. graph.Nodes, graph.Nodes[0]] }, "has the same id as");
        Expect(graph with { Nodes = [.. graph.Nodes.Where(node => node.Id != Id(7))] }, "needs one Geometry Result node; it has 0.");
        // The same for a graph with branches.
        graph = PetalGraph(12);
        Expect(Without(3, 4), "'CopyToPoints4' needs a geometry in its 'Points' input.");
        Expect(Without(4, 6) with { Connections = [Wire(6, 7)] }, "'Merge6' needs a geometry in one of its inputs.");
        Expect(Without(1, 2) with { Connections = [.. Without(1, 2).Connections, Wire(6, 2)] }, "reads its own value: the geometry nodes are wired in a circle.");
        // A leaf of 15 vertices fits on 256 places. Subdivided three times it does not fit on 512.
        Encode(PetalGraph(128));
        var split = PetalGraph(256);
        Expect(split with { Nodes = [.. split.Nodes.Select(node => node.Id == Id(2) ? Node(2, "GeometrySubdivide", ("count", "int", 3)) : node)] },
            "'CopyToPoints4' makes ");
        // #356: the number of nodes has no limit of its own, and the steps come out in their order.
        static GraphSnapshot Twists(int count) => new([Node(1, "GeometryShape"), .. Enumerable.Range(2, count).Select(id => Node(id, "GeometryTwist")), Node(count + 2, "GeometryResult")],
            [.. Enumerable.Range(1, count + 1).Select(id => Wire(id, id + 1))]);
        var packet = Encode(Twists(299));
        Require(BitConverter.ToUInt32(packet, 8) == 300 && BitConverter.ToUInt32(packet, 12) == packet.Length, "A model of 300 nodes.");
        // What they keep has one. A chain much longer than the stack of a thread is deep is an error text too.
        Expect(Twists(20000), "The 20,001 nodes of the model keep 39.4 MiB; a model can keep 32 MiB.");
        // 16,384 vertices that move keep 384 KiB in each node: 85 of them are too much, 80 are not.
        static GeometryRow[] Moving(int count) => [new(Id(1), new("GeometryShape"), "Plane", [], new ProceduralRecipe { Shape = 14, SegmentsU = 127, SegmentsV = 127 }),
            .. Enumerable.Range(0, count).Select(index => new GeometryRow(Id(index + 2), new("GeometryTwist"), "Twist", [index], Modifier: new ProceduralModifier { Kind = 0, Flags = 1 | 16, Count = 1 }))];
        GeometryBudget.Check(Moving(80), _ => 0);
        Require(Error(() => GeometryBudget.Check(Moving(86), _ => 0)).Contains("most of it the points that change while playing; a model can keep 32 MiB", StringComparison.Ordinal), "The memory of a model.");
    }

    private static void Expect(GraphSnapshot graph, string text)
    {
        var error = Error(() => Encode(graph));
        Require(error.Contains(text, StringComparison.Ordinal), $"Expected \"{text}\", got \"{error}\".");
    }

    private static string Error(Action action)
    {
        try { action(); }
        catch (InvalidDataException error) { return error.Message; }
        throw new InvalidOperationException("An error was expected.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
