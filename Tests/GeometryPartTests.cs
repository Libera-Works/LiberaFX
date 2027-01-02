using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>#192 Part and Keep Part: a step changes only the selected part, a Keep removes the others. The meshes are those of Core.</summary>
internal static class GeometryPartTests
{
    public static void Run()
    {
        Values();
        Steps();
        Refusals();
        Meshes();
        Console.WriteLine("Geometry parts passed: values, steps, refusals, and the meshes of Core.");
    }

    private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Node(string kind, string name, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? throw new InvalidOperationException(kind);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values);
    }

    private static GraphNodeSnapshot Part(params NodeParameterSnapshot[] values) => Node(ProceduralGeometryGraph.PartKind, "Top", values);
    private static GraphNodeSnapshot By(string rule, params NodeParameterSnapshot[] values) => Part([Value("by", "string", rule), .. values]);
    private static GraphNodeSnapshot Keep(bool rest = false) => Node(ProceduralGeometryGraph.KeepKind, "Keep", Value("rest", "bool", rest));
    private static GraphNodeSnapshot Raise() => Node("GeometryTransform", "Raise", Value("translateY", "float", 3f));
    private static GraphNodeSnapshot Box() => Node(ProceduralGeometryGraph.ShapeKind, "Box", Value("shape", "string", "Box"), Value("segmentsU", "int", 4));

    private static GraphSnapshot Line(params GraphNodeSnapshot[] steps)
    {
        GraphNodeSnapshot[] nodes = [Box(), .. steps, Node(ProceduralGeometryGraph.ResultKind, "Result")];
        return new(nodes, [.. nodes.Skip(1).Select((node, index) => new GraphConnectionSnapshot(nodes[index].Id, node.Id, "geometry", "value"))]);
    }

    private static void Values()
    {
        var graph = Line(By("uv", Value("uvFrom", "vector2", new[] { .1f, .2f }), Value("uvTo", "vector2", new[] { .3f, .4f }), Value("rest", "bool", true)), Keep(true));
        foreach (var row in ProceduralGeometryGraph.Read(graph).Skip(1))
        {
            var own = GraphNodeDefinition.Find(row.Kind)!.Parameters.Select(parameter => parameter.Id).ToHashSet();
            var values = ProceduralGeometryGraph.Values(row);
            Require(values.Length == own.Count && values.All(value => own.Contains(value.Id) && NodeParameter.IsValidValue(value.Type, value.Value)), "Every value has its parameter.");
            Require(ProceduralGeometryGraph.Values(ProceduralGeometryGraph.Read(GeometryGraphEdits.Set(graph, row)).Single(item => item.Id == row.Id))
                .Select(value => value.Value.GetRawText()).SequenceEqual(values.Select(value => value.Value.GetRawText())), "The values of a card go to its node and come back.");
        }
    }

    private static GeometryStep[] Made(params GraphNodeSnapshot[] steps) => GeometryPlanWriter.Steps(ProceduralGeometryGraph.Read(Line(steps)), _ => 0);

    private static void Steps()
    {
        var steps = Made(Raise(), Part(), Raise(), By("direction", Value("rest", "bool", true)), Raise(), Keep(true), Raise());
        Require(steps.Select(step => step.Group).SequenceEqual([-1, -1, 0, 0, 1, 1, 1, -1]), "A part is selected up to the next one, or to a Keep: " + string.Join(", ", steps.Select(step => step.Group)));
        Require(steps[2].Rule is { Domain: 0, Test: 0, Invert: false, Minimum: [-5, 0, -5], Maximum: [5, 1, 5] } && steps[4].Rule is { Domain: 1, Test: 1, Invert: true } &&
            steps[6] is { Operation: GeometryOperation.Keep, InvertGroup: true }, "The rules of the parts.");
        Require(Made(Part(), By("everything"), Raise())[^1].Group == -1, "Everything ends the part.");
        Require(Made(Part(), Node("GeometrySubdivide", "Finer", Value("enabled", "bool", false)))[^1].Group == -1, "A step that is off goes past the part.");
    }

    private static void Refusals()
    {
        static void Refused(string message, params GraphNodeSnapshot[] steps)
        {
            try { GeometryBudget.Check(ProceduralGeometryGraph.Read(Line(steps)), _ => 0); }
            catch (InvalidDataException error)
            {
                Require(error.Message == message, error.Message);
                return;
            }
            throw new InvalidOperationException("Expected: " + message);
        }
        var twist = Node("GeometryTwist", "Turn", Value("animated", "bool", true));
        Refused("'Keep' keeps a part, but none is selected. Put a Geometry Part before it.", Keep());
        Refused("'Finer' adds points, so it cannot change only the part of 'Top'. Put a Geometry Keep Part before it and join the rest with a Merge, or select everything before it.", Part(), Node("GeometrySubdivide", "Finer"));
        Refused("'Keep' cannot keep the part of 'Top': the points move while playing, so the part would change its size. Put both before the node that moves, or select by UV or every few triangles.", twist, Part(), Keep());
        Refused("'Top' needs a Direction that is not 0.", By("direction", Value("direction", "vector3", new[] { 0f, 0f, 0f })));
        Refused("'Top' needs a First from 0 on, and a How many from 1 to Out of.", By("every", Value("run", "int", 3)));
        foreach (GraphNodeSnapshot[] good in (GraphNodeSnapshot[][])[[twist, By("uv"), Keep()], [twist, Part(), Raise()], [Part(), Keep(), twist], [Part(), Keep(), Node("GeometrySubdivide", "Finer")]])
            GeometryBudget.Check(ProceduralGeometryGraph.Read(Line(good)), _ => 0);
    }

    private static void Meshes()
    {
        var (whole, all) = Mesh();
        Require(all.Length == 6 * 4 * 4 * 6, "The box has six sides of 4 x 4 squares.");
        var (raised, same) = Mesh(Part(), Raise());
        Require(same.SequenceEqual(all) && raised.Length == whole.Length, "A step on a part adds no point.");
        for (var index = 0; index < whole.Length; index++)
            Require(Math.Abs(raised[index][1] - whole[index][1] - (whole[index][1] >= 0 ? 3 : 0)) < 1e-4, $"Only the upper half goes up: {whole[index][1]} became {raised[index][1]}.");
        var (top, lid) = Mesh(By("direction"), Keep());
        Require(lid.Length == 4 * 4 * 6 && lid.All(corner => Math.Abs(top[corner][1] - .5) < 1e-4), $"The sides that look up are the lid: {lid.Length / 3} triangles.");
        Require(Mesh(By("direction"), Keep(rest: true)).Indices.Length == all.Length - lid.Length && Mesh(By("direction", Value("rest", "bool", true)), Keep()).Indices.Length == all.Length - lid.Length,
            "The rest is everything but the lid.");
        Require(Mesh(By("every", Value("every", "int", 3)), Keep()).Indices.Length == all.Length / 3, "Every third triangle.");
        Require(Mesh(Part(), Keep(), Node("GeometrySolidify", "Thick")).Indices.Length > 0, "A part that is kept can be made thick.");
    }

    private static (float[][] Vertices, int[] Indices) Mesh(params GraphNodeSnapshot[] steps)
    {
        var graph = GpuModelRendererTests.ProceduralSample(out _);
        graph = graph with { Nodes = [.. graph.Nodes.Select(node => ProceduralGraph.IsModel(node.Kind) ? node with { ChildGraph = Line(steps) } : node)] };
        var package = SpawnableGroupPackage.Compile(graph);
        var models = JsonDocument.Parse(package.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray().ToArray();
        return ProceduralModelPlayback.Mesh(SpawnableGroupPackageBinary.Serialize(package), package.RootRenderConfiguration,
            Array.FindIndex(models, model => model.GetProperty("kind").GetString() == "ProceduralModel"), "", []);
    }

    private static void Require(bool good, string message)
    {
        if (!good) throw new InvalidOperationException(message);
    }
}
