using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#651 Fill: the node, its step in the plan, its refusals, and the quiet note on the card. Core's own tests ask the surface.</summary>
internal static class FillNodeTests
{
    private const string Set = "Outline", Inner = "Inner";

    public static void Run()
    {
        ValuesAndStep();
        SeveralSets();
        Refusals();
        Notes();
        NoteOnTheCard();
        Console.WriteLine("Fill passed: its values, its step, its growing Point Sets, what it refuses, and the quiet note of a line that is open or makes no hole.");
    }

    /// <summary>A round plate with a round hole and thickness, from two Procedural Splines: the engines draw it, and the pictures of the guide show it.</summary>
    internal static GraphSnapshot Plate(out GraphNodeSnapshot model)
    {
        static GraphNodeSnapshot Circle(double radius) => Spline(true, "catmullRom",
            [.. Enumerable.Range(0, 12).Select(index => (Math.Round(radius * Math.Cos(index * Math.PI / 6), 4), Math.Round(.8 + radius * Math.Sin(index * Math.PI / 6), 4)))]);
        var fill = Node(ProceduralGeometryGraph.FillKind, "Plate", Value("pointSet", "string", Set), Value("pointSet2", "string", Inner), Value("holes", "string", "everyInnerLine"));
        var (solid, result) = (Node("GeometrySolidify", "Thickness", Value("thickness", "float", .3f)), Node(ProceduralGeometryGraph.ResultKind, "Result"));
        var gpu = GpuModelRendererTests.ProceduralSample(out _);
        var made = gpu.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind)) with
        {
            Name = "Plate", ChildGraph = new([fill, solid, result], [new(fill.Id, solid.Id, "geometry", "value"), new(solid.Id, result.Id, "geometry", "value")])
        };
        model = made;
        var lines = GraphLayers.Find(ModelInPlanTests.Effect(made, (Set, Circle(1.5)), (Inner, Circle(.7))), GraphLayer.Attribute)!;
        return gpu with { Nodes = [.. gpu.Nodes.Select(node => node.Id == made.Id ? made : node), lines] };
    }

    /// <summary>#539 A word with thickness, from the curves of a Text: the engines draw it.</summary>
    internal static GraphSnapshot Letters(out GraphNodeSnapshot model)
    {
        var plate = Plate(out var made);
        var word = Node(TextPointSource.TextKind, "Word", Value("points", "string", "curves"), Value("size", "float", 1.2));
        made = model = made with
        {
            Name = "Letters", ChildGraph = made.ChildGraph! with
            {
                Nodes = [.. made.ChildGraph.Nodes.Select(node => node.Kind.Value != ProceduralGeometryGraph.FillKind ? node : node with { Name = "Faces", Parameters = [Value("pointSet", "string", "Word")] })]
            }
        };
        var lines = GraphLayers.Find(ModelInPlanTests.Effect(made, ("Word", word)), GraphLayer.Attribute)!;
        return plate with { Nodes = [.. plate.Nodes.Select(node => node.Id == made.Id ? made : node.Kind == lines.Kind ? lines : node)] };
    }

    /// <summary>The plate and the samples that use Solidify, each with hard sides and with the smooth ones: a file a mesh, "v" and "t" lines.</summary>
    internal static void WriteMeshes(string directory)
    {
        Directory.CreateDirectory(directory);
        foreach (var name in (string[])["Plate", "Letters", "DirectVine", "HitSlash", "MagicCircle"])
            foreach (var degrees in (int[])[0, 30])
            {
                var graph = name == "Plate" ? Plate(out _) : name == "Letters" ? Letters(out _) : BundledSamples.Open(name);
                GraphNodeSnapshot Set(GraphNodeSnapshot node) => node.Kind.Value != "GeometrySolidify"
                    ? node with { ChildGraph = node.ChildGraph is { } child ? child with { Nodes = [.. child.Nodes.Select(Set)] } : null }
                    : node with { Parameters = [.. (node.Parameters ?? []).Where(value => value.Id != "smoothBelow"), Value("smoothBelow", "int", degrees)] };
                var package = SpawnableGroupPackage.Compile(graph with { Nodes = [.. graph.Nodes.Select(Set)] });
                var models = JsonDocument.Parse(package.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray().ToArray();
                for (var index = 0; index < models.Length; index++)
                {
                    if (models[index].GetProperty("kind").GetString() != "ProceduralModel") continue;
                    var (vertices, indices) = ProceduralModelPlayback.Mesh(SpawnableGroupPackageBinary.Serialize(package), package.RootRenderConfiguration, index, "", []);
                    File.WriteAllLines(Path.Combine(directory, $"{name}.{index}.{degrees}.txt"),
                        vertices.Select(v => "v " + string.Join(' ', v[..6].Select(number => number.ToString("R", System.Globalization.CultureInfo.InvariantCulture))))
                            .Concat(indices.Chunk(3).Select(t => "t " + string.Join(' ', t))));
                }
            }
    }

    private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Node(string kind, string name, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? throw new InvalidOperationException(kind);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values);
    }

    private static GraphSnapshot Graph(params NodeParameterSnapshot[] values)
    {
        var (fill, result) = (Node(ProceduralGeometryGraph.FillKind, "Plate", values), Node(ProceduralGeometryGraph.ResultKind, "Result"));
        return new([fill, result], [new(fill.Id, result.Id, "geometry", "value")]);
    }

    private static GraphNodeSnapshot Model(params NodeParameterSnapshot[] values) =>
        Node("ProceduralModel", "Sign") with { ChildGraph = Graph([Value("pointSet", "string", Set), .. values]) };

    private static GraphNodeSnapshot Spline(bool closed, string type, params (double X, double Y)[] knots) => Node(PointSetTable.ProceduralSplineKind, "Line",
        Value("curveType", "string", type), Value("closed", "bool", closed),
        Value("knots", "string", JsonSerializer.Serialize(knots.Select(knot => new { position = new[] { knot.X, knot.Y, 0 } }))));

    private static GraphNodeSnapshot Square(double half = 1, bool closed = true, string type = "bezier") => Spline(closed, type, (-half, -half), (half, -half), (half, half), (-half, half));

    private static void ValuesAndStep()
    {
        var made = Node(ProceduralGeometryGraph.FillKind, "Fill");
        Require(ProceduralGeometryGraph.FillOf(made) is { PointSet: "", More.Count: 0, Fill: { EveryInnerLine: false, Precision: .002f, InnerPoints: false, Distance: .05f, Flipped: false } }, "The values of a new Fill.");
        var graph = Graph(Value("pointSet", "string", Set), Value("holes", "string", "everyInnerLine"), Value("precision", "float", .01f),
            Value("innerPoints", "bool", true), Value("distance", "float", .2f), Value("flipped", "bool", true));
        var row = ProceduralGeometryGraph.Read(graph)[0];
        var step = GeometryPlanWriter.Steps([row], _ => 0).Single();
        Require(step is { Operation: GeometryOperation.PointSet, MeshSlot: 0, LineSlots: 1, Fill: { EveryInnerLine: true, Precision: .01f, RuleDistance: .2f, Flipped: true } }, "The step of a Fill.");
        Require((row.Mesh!.Fill! with { InnerPoints = false }).RuleDistance == 0, "Without inner points there is no distance, and the card keeps its number.");
        var own = GraphNodeDefinition.Find(new(ProceduralGeometryGraph.FillKind))!.Parameters.Select(parameter => parameter.Id).ToHashSet();
        Require(ProceduralGeometryGraph.Values(row).All(value => own.Contains(value.Id) && NodeParameter.IsValidValue(value.Type, value.Value)), "Every value has its parameter.");
        Require(ProceduralGeometryGraph.Read(GeometryGraphEdits.Set(graph, row))[0].Mesh!.Fill == row.Mesh.Fill, "The values of a card go to its node and come back.");
        Expect("'Plate' needs a Precision and a Distance from 0.00001 to 10000.", () => ProceduralGeometryGraph.Read(Graph(Value("precision", "float", 0f))));
    }

    private static void SeveralSets()
    {
        string[] Names(params (string Id, string Name)[] chosen) =>
            [.. ProceduralGeometryGraph.Read(Graph([.. chosen.Select(item => Value(item.Id, "string", item.Name))]))[0].PointSets.Select(set => set.Name)];
        Require(Names(("pointSet", "A"), ("pointSet2", "B"), ("pointSet3", "C"), ("pointSet4", "D")).SequenceEqual(["A", "B", "C", "D"]), "Four sets.");
        Require(Names(("pointSet", "A"), ("pointSet3", "C"), ("pointSet4", "D")).SequenceEqual(["A"]), "A choice that does not show does nothing.");
        // The slots of the plan: a set that two nodes read has one; a Fill names all of its own.
        var (fill, other, merge, result) = (Node(ProceduralGeometryGraph.FillKind, "Plate", Value("pointSet", "string", "A"), Value("pointSet2", "string", "B")),
            Node(ProceduralGeometryGraph.FillKind, "Lid", Value("pointSet", "string", "C"), Value("pointSet2", "string", "B")), Node(ProceduralGeometryGraph.MergeKind, "Both"), Node(ProceduralGeometryGraph.ResultKind, "Result"));
        var rows = ProceduralGeometryGraph.Read(new([fill, other, merge, result],
            [new(fill.Id, merge.Id, "geometry1", "value"), new(other.Id, merge.Id, "geometry2", "value"), new(merge.Id, result.Id, "geometry", "value")]));
        Require(GeometryPlanWriter.Steps(rows, _ => 0).Where(step => step.Fill is not null).Select(step => step.LineSlots).SequenceEqual([0b011u, 0b110u]), "The slots of two Fills.");
        // The whole way: both sets are in the package, and the second one must be there and have lines too.
        var (second, every) = (Value("pointSet2", "string", Inner), Value("holes", "string", "everyInnerLine"));
        SpawnableGroupPackage.Compile(ModelInPlanTests.Effect(Model(second, every), (Set, Square(2)), (Inner, Square(.5, type: "catmullRom"))));
        Expect($"'Plate' reads the Point Set '{Inner}', which this effect does not have.", () => SpawnableGroupPackage.Compile(ModelInPlanTests.Effect(Model(second), (Set, Square()))));
        Expect($"'Plate' cannot fill the Point Set '{Inner}': it has no lines. Choose a Procedural Spline or a Text that gives Curves.",
            () => SpawnableGroupPackage.Compile(ModelInPlanTests.Effect(Model(second), (Set, Square()), (Inner, EngineMesh()))));
        Require(Note([(Set, Square(2)), (Inner, Square(.5, type: "catmullRom"))], second) == Text("FillHidden"), "An inner line of another set that makes no hole.");
        Require(Note([(Set, Square(2)), (Inner, Square(.5, type: "catmullRom"))], second, every) is null, "With Every inner line it is a hole.");
    }

    private static GraphNodeSnapshot EngineMesh() => Node(PointSetTable.EngineMeshKind, "Rock", Value("mesh", "string", "/Game/Rock"));

    private static void Refusals()
    {
        static void Refused(string message, GraphNodeSnapshot source) => Expect(message, () => SpawnableGroupPackage.Compile(ModelInPlanTests.Effect(Model(), (Set, source))));
        SpawnableGroupPackage.Compile(ModelInPlanTests.Effect(Model(), (Set, Square())));
        SpawnableGroupPackage.Compile(ModelInPlanTests.Effect(Model(), (Set, Node(TextPointSource.TextKind, "Word", Value("points", "string", "curves")))));
        Refused($"'Plate' cannot fill the Point Set '{Set}': it is a spline of the game, which can move. A Fill needs lines that stand still, as those of a Procedural Spline or a Text.",
            Node(PointSetTable.EngineSplineKind, "Path", Value("slot", "string", "Path")));
        Refused($"'Plate' cannot fill the Point Set '{Set}': it has no lines. Choose a Procedural Spline or a Text that gives Curves.", EngineMesh());
    }

    private static string? Note(GraphNodeSnapshot source, params NodeParameterSnapshot[] values) => Note([(Set, source)], values);

    private static string? Note((string, GraphNodeSnapshot)[] sets, params NodeParameterSnapshot[] values)
    {
        var document = ModelInPlanTests.Effect(Model(values), sets);
        var model = document.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind));
        var asked = SurfaceFillNotes.In(document);
        Require(asked is [{ Name: "Plate" }] && asked[0].PointSets.Count == sets.Length && asked[0].Card == model.Id, "The card of the model shows the note of the Fill in it.");
        return SurfaceFillNotes.Of(document, asked[0]);
    }

    private static string Text(string key) => LocalizationService.Shared.Get("Procedural." + key, "Plate");

    private static void Notes()
    {
        Require(Note(Square()) is null, "A closed line says nothing.");
        Require(Note(Square(closed: false)) == Text("FillOpen"), "An open line is joined, and the card says so.");
        Require(Note(Spline(true, "bezier", (0, 0), (1, 0), (2, 0))) == Text("FillNothing"), "A line that encloses nothing.");
        Require(Note(Spline(true, "bezier", (0, 0), (5000, 0), (0, 5000)), Value("innerPoints", "bool", true), Value("distance", "float", .01f)) == Text("FillTooMany"), "Too many points.");
        Require(Note(Node(TextPointSource.TextKind, "Word", Value("points", "string", "curves"))) is null, "The holes of letters are holes.");
    }

    private static void NoteOnTheCard()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(ModelInPlanTests.Effect(Model(), (Set, Square(closed: false))));
        var card = workspace.Nodes.Single(node => ProceduralGraph.IsModel(node.Definition.Kind));
        var limit = DateTime.UtcNow.AddSeconds(20);
        while (!card.HasCardNote && DateTime.UtcNow < limit) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Sleep(10); }
        Require(card.CardNote == Text("FillOpen") && !card.HasDiagnostics, $"The note is quiet: '{card.CardNote}' '{card.DiagnosticText}'.");
    }

    private static void Expect(string message, Action action)
    {
        try { action(); }
        catch (InvalidDataException error)
        {
            Require(error.Message == message, error.Message);
            return;
        }
        throw new InvalidOperationException("Expected: " + message);
    }

    private static void Require(bool good, string message)
    {
        if (!good) throw new InvalidOperationException(message);
    }
}
