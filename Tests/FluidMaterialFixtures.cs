using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;
using static LiberaFx.Tests.FluidMaterialTests;

namespace LiberaFx.Tests;

/// <summary>
/// #488: the lines of place.txt (Fluid2DPlaceFixtures says what they mean) for Procedural Materials that read a fluid, and their
/// material-*.lfxp. A sprite one metre wide faces an orthographic camera that looks along +Z, so the right of the picture is +X and
/// its top is +Y, as in the fluid. Its material is a small ball in the middle that the flow moves, or the dye.
/// </summary>
internal static class FluidMaterialFixtures
{
    private const double X = 1, Y = 2, Z = 3; // the sprite of RenderTargetTests.DirectSample
    private const float Far = .2f; // how far the flow moves the ball, in pictures

    public static void Write(string directory, StringBuilder lines)
    {
        string Text(double value) => value.ToString("0.#####", CultureInfo.InvariantCulture);
        void Point(string kind, double across, double up, double right = 0) => lines.Append($"{kind} {Text(X + right + across)} {Text(Y + up)} {Text(Z)}\n");
        void Play(string name, GraphSnapshot graph, int frames)
        {
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
            lines.Append($"play {name}.lfxp {frames}\npicture {name}\n");
        }
        void View(double right = 0, double height = 1.2) => lines.Append($"orthographic {Text(X + right)} {Text(Y)} {Text(Z - 5)} {Text(X + right)} {Text(Y)} {Text(Z)} {Text(height)}\n");
        void Still(double right = 0)
        {
            Point("wet", 0, 0, right);
            foreach (var (x, y) in new[] { (Far, 0f), (-Far, 0f), (0f, Far), (0f, -Far) }) Point("dry", x, y, right);
        }

        // The ball goes where the flow goes: a sign or an axis that an engine turns over shows it elsewhere.
        View();
        foreach (var (name, x, y) in new[] { ("right", 1, 0), ("left", -1, 0), ("up", 0, 1), ("down", 0, -1) })
        {
            Play("material-" + name, Effect(Ball(), Flow(x, y), ["FieldOutput"], out _, out _), 12);
            Point("wet", x * Far, y * Far);
            Point("dry", 0, 0);
            Point("dry", -x * Far, -y * Far);
        }
        // The first picture, before the fluid moved: the ball is there, in its place, and no dye is.
        Play("material-still", Effect(Ball(), Flow(0, 0) with { SourceEnabled = false }, ["FieldOutput"], out _, out _), 1);
        Still();
        Play("material-no-dye", Effect(Recipe(Step(30)), Flow(0, 0) with { SourceEnabled = false }, ["DyeOutput"], out _, out _), 1);
        Point("dry", 0, 0);
        Point("dry", .3, .3);
        // Dye at the upper left of the fluid is at the upper left of the picture.
        var corner = Flow(0, 0) with { SourceX = .25f, SourceY = .75f, SourceRadius = .1f };
        foreach (var output in new[] { "DyeOutput", "ColorOutput" })
        {
            Play("material-" + (output == "DyeOutput" ? "dye" : "color"), Effect(Recipe(Step(30)), corner, [output], out _, out _), 6);
            Point("wet", -.25, .25);
            Point("dry", .25, .25);
            Point("dry", -.25, -.25);
            Point("dry", .25, -.25);
        }

        // A fluid that the quality tier turns off: the ball stays and does not move, the dye is not drawn. It comes back, too.
        // Its source pushes, so the flow needs some frames: one that sets the speed has all of it in the first.
        GraphSnapshot OffInLow(ProceduralRecipe recipe, string output)
        {
            var graph = Effect(recipe, Flow(0, 0) with { SourceSetsSpeed = false, Forces = [new() { Id = Guid.Parse("5d1c8b0e-3a5f-4b7c-9f54-0c2f7f1f5650"), Kind = Fluid2DForceKind.SourcePush, X = -20 }] },
                [output], out _, out var fluid);
            return DrawLevelsEdits.SetTierOn(graph, fluid, 0, false);
        }
        lines.Append("tier 0 0\n");
        Play("material-off", OffInLow(Ball(), "FieldOutput"), 12);
        Still();
        lines.Append("tier 2 12\n");
        Point("wet", -Far, 0);
        Point("dry", 0, 0);
        lines.Append("tier 0 2\n");
        Still();
        // On again after a wind: the fluid starts from rest. With the old wind the ball would be at the side in the first picture.
        lines.Append("tier 2 1\n");
        Still();
        lines.Append("tier 2 11\n");
        Point("wet", -Far, 0);
        Point("dry", 0, 0);
        lines.Append("tier 0 0\n");
        Play("material-dye-off", OffInLow(Recipe(Step(30)), "DyeOutput"), 12);
        Point("dry", 0, 0);
        lines.Append("tier 2 12\n");
        Point("wet", 0, 0);

        // Two materials read one fluid, each with its own strength; and the same in a Spawnable Group that has two instances.
        var two = Effect(Ball(), Flow(-1, 0), ["FieldOutput"], out _, out var shared);
        two = Beside(two, shared, Ball(-1));
        View(.6, 2.4);
        Play("material-two", two, 12);
        Point("wet", -Far, 0);
        Point("dry", Far, 0);
        Point("wet", Far, 0, 1.2);
        Point("dry", -Far, 0, 1.2);
        Play("material-group", InAGroup(two), 12);
        Point("wet", -Far, 0);
        Point("dry", Far, 0);
        Point("wet", Far, 0, 1.2);
        Point("dry", -Far, 0, 1.2);
    }

    private static ProceduralRecipe Ball(int way = 1) =>
        Recipe(Step(5, 0, 0, null, .5f, .5f, 8), Step(25, 1), Step(26, 2, 0, null, 0, .1f), Step(30), Step(ProceduralResourceSchema.DisplaceKind, 3, 4, "velocity", way * Far / 2));

    // The source covers all of the fluid and holds it at 2 m/s in the middle, less towards its edge.
    private static Fluid2DSettings Flow(int x, int y) => new()
    {
        Width = 32, Height = 32, SourceX = .5f, SourceY = .5f, SourceRadius = .7f, SourceDensity = 30, SourceVelocityX = x * 2, SourceVelocityY = y * 2, Buoyancy = 0, VelocityDissipation = 0
    };

    private static GraphSnapshot Beside(GraphSnapshot graph, Guid fluid, ProceduralRecipe recipe)
    {
        var node = ProceduralPixelGraph.WithRecipe(RenderTargetTests.RingMaterial() with { Name = "Second" }, recipe, ownStages: false);
        var drawn = RenderTargetTests.DirectSample(out _, null, node);
        var nodes = drawn.Nodes.Select(item => item.Kind.Value != "MatrixCompose" ? item : item with
        {
            Parameters = [.. item.Parameters!.Select(row => row.Id != "row0" ? row : row with { Value = JsonSerializer.SerializeToElement(new double[] { 1, 0, 0, X + 1.2 }) })]
        });
        graph = graph with { Nodes = [.. graph.Nodes, .. nodes], Connections = [.. graph.Connections, .. drawn.Connections] };
        return Change(graph, fluid, state => state with { GeneratedConsumers = [.. state.GeneratedConsumers!, new(node.Id, "texture0", "FieldOutput")] });
    }

    private static GraphSnapshot InAGroup(GraphSnapshot inside)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var owner = workspace.CreateNode(GraphNodeKind.SpawnableGroup);
        var start = workspace.CreateNode(new("OnStart"));
        var both = workspace.CreateNode(new("Sequence"));
        var wait = workspace.CreateNode(new("Delay"));
        workspace.SetParameter(wait, "seconds", JsonSerializer.SerializeToElement(.05));
        foreach (var (from, then, to, pin) in new[] { (start, "then", both, "signal"), (both, "then_0", owner, "spawn"), (both, "then_1", wait, "signal"), (wait, "then", owner, "spawn") })
            if (!workspace.TryConnectNodes(from, to, out var error, targetPortId: pin, sourcePortId: then)) throw new InvalidOperationException(error);
        var scope = workspace.OpenInlineGraph(owner);
        var lifetime = scope.CreateNode(new("LifeTime"));
        scope.SetParameter(lifetime, "seconds", JsonSerializer.SerializeToElement(60d));
        var graph = workspace.Document.CreateSnapshot();
        return graph with
        {
            AutoDestroyWhenIdle = false,
            Nodes = [.. graph.Nodes.Select(node => node.Id != owner.Id ? node : node with { ChildGraph = node.ChildGraph! with
            {
                Nodes = [.. node.ChildGraph.Nodes, .. inside.Nodes], Connections = [.. node.ChildGraph.Connections, .. inside.Connections]
            } })]
        };
    }
}
