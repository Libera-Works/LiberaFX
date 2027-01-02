using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Tests;

/// <summary>docs/design/values-from-attributes.md: the pins of geometry cards with a value from an attribute, from the formula to the vertices that the runtime gives.</summary>
internal static class GeometryValueTests
{
    private const string Turn = "(1 - clamp((time() - Letter * 0.1) / 0.4, 0, 1)) * 90", Middle = "breakVector3(Middle).x";

    public static void Run()
    {
        EachLetterAfterTheOther();
        EachCopyAfterTheOther();
        ManyAttributes();
        OneCardReadsThirtyTwo();
        WhatIsInThePackage();
        Refusals();
        Console.WriteLine("Values from attributes passed: letters and copies that turn in one after the other, attributes behind many others, the cut in the package, and what is refused.");
    }

    /// <summary>A word with thickness whose letters turn in one after the other, as the guide has it: three cards and two formulas.</summary>
    internal static GraphSnapshot Word(string? turn, string? middle, double angle = 0, double center = 0, bool reroute = false)
    {
        var fill = Node(ProceduralGeometryGraph.FillKind, "Faces", Value("pointSet", "string", "Word"));
        var solid = Node("GeometrySolidify", "Thickness", Value("thickness", "float", .1f), Value("exposed", "string", "thickness"));
        var move = Node("GeometryTransform", "Each letter", Value("customPivot", "bool", true), Value("rotateY", "float", angle), Value("centerX", "float", center),
            Value("exposed", "string", "rotateY,centerX"));
        var result = Node(ProceduralGeometryGraph.ResultKind, "Result");
        var model = Node("ProceduralModel", "Word") with
        {
            ChildGraph = new([fill, solid, move, result], [new(fill.Id, solid.Id, "geometry", "value"), new(solid.Id, move.Id, "geometry", "value"), new(move.Id, result.Id, "geometry", "value")])
        };
        var graph = ModelInPlanTests.Effect(model, ("Word", Node(TextPointSource.TextKind, "Word", Value("points", "string", "curves"), Value("size", "float", .5))));
        var drawn = graph.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind)).Id;
        var letter = Node(PointAttributeReadSchema.Kind, "Letter", Value("attribute", "string", "Letter"));
        var place = Node(PointAttributeReadSchema.Kind, "Middle", Value("attribute", "string", "LetterCenter"), Value("type", "string", "Float3"));
        var read = $"{turn} {middle}";
        graph = graph with { Nodes = [.. graph.Nodes, .. new[] { letter, place }.Where(node => read.Contains(node.Name, StringComparison.Ordinal))] };
        void Formula(int value, string? text)
        {
            if (text is null) return;
            var made = ExpressionNodes.ToNodes(graph, drawn, ProceduralResourceSchema.ScalarPort(move.Id, value), text, null, new Dictionary<Guid, string> { [letter.Id] = "Letter", [place.Id] = "Middle" });
            graph = graph with { Nodes = [.. graph.Nodes, .. made.Nodes], Connections = [.. graph.Connections, .. made.Wires] };
        }
        Formula(4, turn);
        Formula(12, middle);
        if (reroute)
        {
            var wire = graph.Connections.First(edge => edge.SourceNodeId == letter.Id);
            var bend = Node("Reroute", "Reroute");
            graph = graph with { Nodes = [.. graph.Nodes, bend], Connections = [.. graph.Connections.Where(edge => edge != wire), wire with { TargetNodeId = bend.Id, TargetPortId = "in" }, new(bend.Id, wire.TargetNodeId, wire.TargetPortId, "out")] };
        }
        return graph;
    }

    private static void EachLetterAfterTheOther()
    {
        const double time = .35;
        var parts = TextPointSource.Instance.Curve(Node(TextPointSource.TextKind, "Word", Value("points", "string", "curves"), Value("size", "float", .5)), "Word")!.Parts!;
        float[] Of(string name) => parts.Columns.Single(column => column.Name == name).Values;
        var (still, _) = Mesh(Word(null, null), time);
        var (moved, indices) = Mesh(Word(Turn, Middle), time);
        var (rerouted, _) = Mesh(Word(Turn, Middle, reroute: true), time);
        Require(moved.Length == still.Length && moved.Zip(rerouted).All(pair => pair.First.SequenceEqual(pair.Second)), "A reroute changes nothing.");
        var seen = 0;
        for (var letter = 0; letter < parts.Strips.Count; letter++)
        {
            // The same word with plain numbers: all letters turn by the angle of this one, about its middle.
            var angle = (1 - Math.Clamp((time - letter * .1) / .4, 0, 1)) * 90;
            var center = Of("LetterCenter")[letter * 4];
            var (expected, _) = Mesh(Word(null, null, angle, center), time);
            // UV1 is the place in the letter, so the letter of a vertex is the one whose box it stands in while the word is still.
            var (low, high) = (Of("LetterPlace")[letter * 4], Of("LetterPlace")[letter * 4] + 1 / Of("LetterPlace")[letter * 4 + 2]);
            for (var vertex = 0; vertex < still.Length; vertex++)
            {
                if (still[vertex][0] < low - 1e-4 || still[vertex][0] > high + 1e-4) continue;
                seen++;
                for (var lane = 0; lane < 6; lane++)
                    Require(Math.Abs(moved[vertex][lane] - expected[vertex][lane]) < 2e-4, $"Letter {letter}, vertex {vertex}, number {lane}: {moved[vertex][lane]} and not {expected[vertex][lane]}.");
            }
        }
        Require(seen >= still.Length && indices.Length > 0, "Every vertex belongs to a letter.");
        // A value that no time and no other value changes is there as well.
        var (stairs, _) = Mesh(Word("Letter * 10", Middle), 0);
        Require(stairs.Zip(still).Any(pair => Math.Abs(pair.First[2] - pair.Second[2]) > .01), "A value from an attribute alone moves the letters.");
    }

    /// <summary>A small box on each corner of a plane. With <paramref name="move"/>, a Transform after it that turns by 90 degrees about Y and around a centre.</summary>
    internal static GraphNodeSnapshot Copies(GraphNodeSnapshot? move = null)
    {
        var box = Node(ProceduralGeometryGraph.ShapeKind, "Box", Value("shape", "string", "Box"), Value("segmentsU", "int", 1), Value("segmentsV", "int", 1), Value("size", "vector3", new[] { .2f, .2f, .2f }));
        var (copy, result) = (Node(ProceduralGeometryGraph.CopyKind, "Copies"), Node(ProceduralGeometryGraph.ResultKind, "Result"));
        var plane = Corners();
        GraphConnectionSnapshot[] wires = [new(box.Id, copy.Id, "geometry", "value"), new(plane.Id, copy.Id, "points", "value"), new((move ?? copy).Id, result.Id, "geometry", "value")];
        return Node("ProceduralModel", "Boxes") with
        {
            ChildGraph = move is null ? new([box, plane, copy, result], wires) : new([box, plane, copy, move, result], [.. wires, new(copy.Id, move.Id, "geometry", "value")])
        };
    }

    private static GraphNodeSnapshot Corners() =>
        Node(ProceduralGeometryGraph.ShapeKind, "Plane", Value("shape", "string", "Plane"), Value("segmentsU", "int", 1), Value("segmentsV", "int", 1), Value("size", "vector3", new[] { 4f, 4f, 4f }));

    /// <summary>The places that the copies stand on.</summary>
    internal static float[][] Places()
    {
        var (plane, result) = (Corners(), Node(ProceduralGeometryGraph.ResultKind, "Result"));
        var model = Node("ProceduralModel", "Plane") with { ChildGraph = new([plane, result], [new(plane.Id, result.Id, "geometry", "value")]) };
        return [.. Mesh(ModelInPlanTests.Effect(model), 0).Vertices.Select(vertex => vertex[..3]).DistinctBy(place => (place[0], place[1], place[2]))];
    }

    private static void EachCopyAfterTheOther()
    {
        var places = Places();
        Require(places.Length == 4, "A plane of one square has four corners.");
        GraphSnapshot Effect(bool turned, bool layer)
        {
            var move = Node("GeometryTransform", "Each copy", Value("customPivot", "bool", true), Value("exposed", "string", "rotateY,centerX,centerZ"));
            var graph = ModelInPlanTests.Effect(Copies(move));
            // An effect without an Attribute Graph has no Point Set at all.
            if (!layer) graph = graph with { Nodes = [.. graph.Nodes.Where(node => node.Kind != GraphLayers.AttributeKind)] };
            if (!turned) return graph;
            var drawn = graph.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind)).Id;
            var copy = Node(PointAttributeReadSchema.Kind, "Copy", Value("attribute", "string", "Copy"));
            var center = Node(PointAttributeReadSchema.Kind, "Middle", Value("attribute", "string", "CopyCenter"), Value("type", "string", "Float3"));
            graph = graph with { Nodes = [.. graph.Nodes, copy, center] };
            foreach (var (value, text) in new[] { (4, "Copy * 30"), (12, "breakVector3(Middle).x"), (14, "breakVector3(Middle).z") })
            {
                var made = ExpressionNodes.ToNodes(graph, drawn, ProceduralResourceSchema.ScalarPort(move.Id, value), text, null, new Dictionary<Guid, string> { [copy.Id] = "Copy", [center.Id] = "Middle" });
                graph = graph with { Nodes = [.. graph.Nodes, .. made.Nodes], Connections = [.. graph.Connections, .. made.Wires] };
            }
            return graph;
        }
        var (still, _) = Mesh(Effect(false, true), 0);
        var size = still.Length / places.Length;
        // The copies follow the places in some order; each stands still at its own.
        var centers = still.Chunk(size).Select(copy => places.MinBy(place => copy.Max(vertex => Enumerable.Range(0, 3).Sum(axis => Math.Abs(vertex[axis] - place[axis]))))!).ToArray();
        Require(centers.Distinct().Count() == places.Length, "Each corner has its copy.");
        foreach (var layer in new[] { true, false })
        {
            var (turned, _) = Mesh(Effect(true, layer), 0);
            Require(turned.Length == still.Length, "The same vertices.");
            for (var vertex = 0; vertex < still.Length; vertex++)
            {
                var copy = vertex / size;
                var (x, z) = (still[vertex][0] - centers[copy][0], still[vertex][2] - centers[copy][2]);
                var (sine, cosine) = Math.SinCos(copy * 30 * Math.PI / 180);
                var (tx, tz) = (turned[vertex][0] - centers[copy][0], turned[vertex][2] - centers[copy][2]);
                Require(Math.Abs(turned[vertex][1] - still[vertex][1]) < 1e-4 && Math.Abs(x * cosine + z * sine - tx) < 1e-4 && Math.Abs(z * cosine - x * sine - tz) < 1e-4,
                    $"Copy {copy}, vertex {vertex}: it turns by {copy * 30} degrees about its own place.");
            }
        }
        // Nobody reads them: the card says so, and the package has the two -1 that it always has.
        var rule = GeometryPlanWriter.Steps(ProceduralGeometryGraph.Rows(ProceduralResourceSchema.ReadEffective(Copies())), _ => 0).Single(step => step.Copies is not null).Copies!;
        Require(rule is { CopyColumn: -1, CenterColumn: -1 } && GeometryCopyAttributes.Read(Effect(false, true)).Count == 0 && GeometryCopyAttributes.Read(Effect(true, true)).Count == 2, "Only what is read is written.");
    }

    /// <summary>The effect with baked points before all others, which have so many attributes of their own.</summary>
    private static GraphSnapshot Behind(GraphSnapshot graph, int others)
    {
        var output = Node(PointSetTable.OutputKind, "Many", Value("name", "string", "Many"));
        output = output with
        {
            Parameters = PointSetBaker.FrozenParameters(output, BakeFile.WritePoints([0, 0, 0], [0, 0, 0], new byte[32], new float[12], BakeFile.Primitive.Points, [],
                [.. Enumerable.Range(0, others).Select(index => new BakeFile.PointColumn($"Other{index}", 1, [index]))]))
        };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Kind == GraphLayers.AttributeKind ? node with { ChildGraph = node.ChildGraph! with { Nodes = [output, .. node.ChildGraph!.Nodes] } } : node)] };
    }

    /// <summary>#356: a value reads each attribute of an effect, also one that has many others before it.</summary>
    private static void ManyAttributes()
    {
        var word = Word(Turn, Middle);
        var behind = Behind(word, 300);
        Require(PointSetTable.Extract(behind).ColumnAttribute("Letter", "test") >= PointAttributeColumns.FirstColumn + 300, "Letter comes after the 300 others.");
        foreach (var time in new[] { .1, .35 })
            Require(Mesh(behind, time).Vertices.Zip(Mesh(word, time).Vertices).All(pair => pair.First.SequenceEqual(pair.Second)), $"At {time} s the letters stand where they do without the 300 others.");
    }

    private static void OneCardReadsThirtyTwo()
    {
        GraphSnapshot Sum(int count)
        {
            var graph = Behind(Word(null, null), count);
            var drawn = graph.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind));
            var readers = Enumerable.Range(0, count).Select(index => Node(PointAttributeReadSchema.Kind, $"R{index}", Value("attribute", "string", $"Other{index}"))).ToArray();
            graph = graph with { Nodes = [.. graph.Nodes, .. readers] };
            var made = ExpressionNodes.ToNodes(graph, drawn.Id, ProceduralResourceSchema.ScalarPort(drawn.ChildGraph!.Nodes.Single(node => node.Name == "Each letter").Id, 4),
                string.Join(" + ", readers.Select(reader => reader.Name)), null, readers.ToDictionary(reader => reader.Id, reader => reader.Name));
            return graph with { Nodes = [.. graph.Nodes, .. made.Nodes], Connections = [.. graph.Connections, .. made.Wires] };
        }
        SpawnableGroupPackage.Compile(Sum(32));
        Expect("'Each letter' read 33 attributes", "one card can read 32", Sum(33));
    }

    private static void WhatIsInThePackage()
    {
        static uint Size(byte[] definition) => BitConverter.ToUInt32(definition, 12);
        var plain = Model(SpawnableGroupPackage.Compile(Word(null, null)));
        var timed = Model(SpawnableGroupPackage.Compile(Word("time() * 90", null)));
        Require(plain.Definition.Length == Size(plain.Definition) && plain.Inputs.Length == 0 && timed.Definition.Length == Size(timed.Definition) && timed.Inputs is [{ Step: 2, Block: 1 }],
            "A model that reads no attribute is as it was.");
        var cut = Model(SpawnableGroupPackage.Compile(Word(Turn, Middle)));
        var rules = cut.Definition.AsSpan((int)Size(cut.Definition));
        Require(BitConverter.ToUInt32(rules) == GeometryRules.Magic && BitConverter.ToUInt32(rules[8..]) == 1 && BitConverter.ToUInt32(rules[12..]) == 1 && BitConverter.ToUInt32(rules[16..]) == 2,
            "One rule, of the third card, with one block from outside.");
        Require(cut.Inputs is [{ Step: 3, Block: 0 }], "Time alone comes from outside, after the three steps.");
        var alone = Model(SpawnableGroupPackage.Compile(Word("Letter * 10", null)));
        Require(alone.Inputs.Length == 0 && alone.Definition.Length > Size(alone.Definition), "A value from an attribute alone has no input.");

        // A damaged rule is refused, and nothing else happens.
        var package = SpawnableGroupPackage.Compile(Word(Turn, Middle));
        var at = (int)Size(cut.Definition);
        foreach (var (place, value) in new[] { (0, 0), (4, 2), (8, 0), (8, 255), (12, 0), (12, 2), (16, 0), (16, 9), (20, 0), (23, 1), (24, 0), (31, 1) })
        {
            var damaged = cut.Definition.ToArray();
            damaged[at + place] = (byte)value;
            Refused(package, damaged, $"Byte {place} of the rules as {value}");
        }
        foreach (var length in new[] { at + 4, at + 15, cut.Definition.Length - 1 }) Refused(package, cut.Definition[..length], $"A definition of {length} bytes");
        Refused(package, [.. cut.Definition, 0], "A byte too many");
    }

    private static void Refusals()
    {
        static GraphSnapshot With(GraphSnapshot graph, Func<GraphNodeSnapshot, GraphNodeSnapshot, GraphConnectionSnapshot> wire, params GraphNodeSnapshot[] more)
        {
            var model = graph.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind));
            return graph with { Nodes = [.. graph.Nodes, .. more], Connections = [.. graph.Connections, wire(model, graph.Nodes.Single(node => node.Name == "Letter"))] };
        }
        var word = Word(Turn, Middle);
        Guid Card(string name) => word.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind)).ChildGraph!.Nodes.Single(node => node.Name == name).Id;
        Expect("'Thickness' of ", "makes new points", With(word, (model, letter) => new(letter.Id, model.Id, ProceduralResourceSchema.ScalarPort(Card("Thickness"), 0), "value")));
        var output = Node("OutputProperty", "Shown", Value("name", "string", "Shown"));
        Expect("'Shown' uses an attribute of the vertex itself", "'Letter' has no Location", With(word, (_, letter) => new(letter.Id, output.Id, "value", "value"), output));
        var place = Node("PointSetRead", "Place");
        var split = Node("BreakVector3", "Split");
        var still = Word(null, Middle);
        var drawn = still.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind));
        var turned = ProceduralResourceSchema.ScalarPort(drawn.ChildGraph!.Nodes.Single(node => node.Name == "Each letter").Id, 4);
        Expect("'Place' has no Location", "can be changed by the cards before", still with
        {
            Nodes = [.. still.Nodes, place, split], Connections = [.. still.Connections, new(place.Id, split.Id, "a", "Position"), new(split.Id, drawn.Id, turned, "x")]
        });
        Expect("which no Point Set of this effect has", "Lettre", word with { Nodes = [.. word.Nodes.Select(node => node.Name == "Letter" ? node with { Parameters = [Value("attribute", "string", "Lettre")] } : node)] });
    }

    private sealed record Input(int Step, int Block);

    private static (byte[] Definition, Input[] Inputs) Model(SpawnableGroupPackage package)
    {
        var model = JsonDocument.Parse(package.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray().Single(item => item.GetProperty("kind").GetString() == "ProceduralModel");
        return (Convert.FromBase64String(model.GetProperty("definition").GetString()!),
            [.. model.GetProperty("inputs").EnumerateArray().Select(input => new Input(input.GetProperty("step").GetInt32(), input.GetProperty("block").GetInt32()))]);
    }

    private static int Index(byte[] render) => JsonDocument.Parse(render).RootElement.GetProperty("proceduralResources").EnumerateArray().ToList().FindIndex(item => item.GetProperty("kind").GetString() == "ProceduralModel");

    private static (float[][] Vertices, int[] Indices) Mesh(GraphSnapshot graph, double time)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        return ProceduralModelPlayback.Mesh(SpawnableGroupPackageBinary.Serialize(package), package.RootRenderConfiguration, Index(package.RootRenderConfiguration), "", [], time);
    }

    private static void Refused(SpawnableGroupPackage package, byte[] definition, string what)
    {
        var index = Index(package.RootRenderConfiguration);
        var render = JsonNode.Parse(package.RootRenderConfiguration)!;
        render["proceduralResources"]![index]!["definition"] = Convert.ToBase64String(definition);
        try { ProceduralModelPlayback.Mesh(SpawnableGroupPackageBinary.Serialize(package), JsonSerializer.SerializeToUtf8Bytes(render), index, "", []); }
        catch (InvalidOperationException error) when (error.Message.Contains("not a valid procedural definition", StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"{what} must be refused.");
    }

    private static void Expect(string first, string second, GraphSnapshot graph)
    {
        try { SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error) when (error.Message.Contains(first, StringComparison.Ordinal) && error.Message.Contains(second, StringComparison.Ordinal)) { return; }
        catch (InvalidDataException error) { throw new InvalidOperationException($"Expected '{first} … {second}' and got: {error.Message}"); }
        throw new InvalidOperationException($"'{first} … {second}' was not refused.");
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
