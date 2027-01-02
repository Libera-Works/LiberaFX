using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// Filled by (#528, docs/design/fluid-fill.md): the Field that gives the smoke of a Fluid 3D its shape, by a wire or by its name as Pushed by, and the
// smoke that stands still.
internal static partial class WorldFieldTests
{
    internal static void FluidFilling()
    {
        Require(Definition("Fluid3D").InputPorts!.Any(port => port.Id == FluidPushes.FillPin && port.PortType == "Field") &&
            Definition("Fluid3D").Parameters.Any(item => item.Id == FluidPushes.FillPin && item.Type == "string"), "Fluid 3D has the pin Filled by and a name behind it.");
        Require(Definition("Fluid2D").InputPorts!.All(port => port.Id != FluidPushes.FillPin), "Fluid 2D has no Filled by.");

        var (shape, ball) = Ball();
        var into = new GraphConnectionSnapshot(shape.Id, ball.Id, "shapes", "shape");
        var wind = Field("WorldFieldPublishAttractor", "Wind", []);
        var cloud = PushedFluid("Cloud", 3);

        // Nothing fills: no key in the package. A wire, a name, and both pins on one fluid.
        Require(!Filled([cloud], []).TryGetProperty("filledBy", out _), "A fluid that nothing fills.");
        Require(Filled([shape, ball, cloud], [into, Into(ball, cloud, FluidPushes.FillPin)]) is var wired && wired.GetProperty("filledBy").GetInt32() == 0 &&
            !wired.TryGetProperty("pushedBy", out _), "A wire from an SDF Field fills the smoke, and does not push it.");
        Require(Filled([shape, ball, FilledBy(cloud, "Ball")], [into]).GetProperty("filledBy").GetInt32() == 0, "A name does the same.");
        var both = Filled([wind, shape, ball, cloud], [into, Into(wind, cloud), Into(ball, cloud, FluidPushes.FillPin)]);
        Require(both.GetProperty("filledBy").GetInt32() != both.GetProperty("pushedBy").GetInt32(), "One Field pushes the smoke that another one fills.");
        var world = WithField(Scope([FilledBy(cloud, "Breeze")], []), Field("WorldFieldPublishAttractor", "Breeze", []));
        Require(Programs(world).GetProperty("filledBy").GetInt32() == 0, "A World Field fills a smoke by its name.");
        // Every kind of Field but a fluid. A filled fluid can push another one, and steps before it.
        Require(Filled([wind, cloud], [Into(wind, cloud, FluidPushes.FillPin)]).GetProperty("filledBy").GetInt32() == 0, "A Primitive Field fills too.");
        var ink = PushedFluid("Ink", 2);
        Expect(() => Filled([ink, cloud], [Into(ink, cloud, FluidPushes.FillPin)]), "is filled by Field 'Ink', which is a fluid or has one behind it. Choose a Field with a shape in Filled by");
        var joined = Field(WorldFieldTable.CompositeKind, "Both", []);
        Expect(() => Filled([ink, wind, joined, cloud], [Into(ink, joined, "a"), Into(wind, joined, "b"), Into(joined, cloud, FluidPushes.FillPin)]), "is a fluid or has one behind it");
        Expect(() => Filled([FilledBy(cloud, "Nowhere"), wind], []), "is filled by Field 'Nowhere', which this effect does not have. Choose a Field in Filled by");

        // Stands still: its settings are in the package, and what has no meaning is said.
        var still = Cloud(still: true);
        var made = Filled([shape, ball, still], [into, Into(ball, still, FluidPushes.FillPin)]).GetProperty("settings");
        Require(made.GetProperty("still").GetBoolean() && made.GetProperty("fillAmount").GetSingle() == 10 && made.GetProperty("fillErosion").GetSingle() == .5f &&
            made.GetProperty("fillErosionSize").GetSingle() == .1f, "The shape's settings are in the package.");
        Expect(() => Filled([still], []), "stands still, but no Field fills it");
        var tagged = still with { Parameters = [.. GraphLayers.WithTags(still.Parameters!, ["Smoke"])!, new(WorldFieldTable.WriteParameter, "bool", JsonSerializer.SerializeToElement(true))] };
        Expect(() => Filled([shape, ball, tagged], [into, Into(ball, tagged, FluidPushes.FillPin)]), "stands still, so it is no Field");
        var pool = State(PushedFluid("Pool", 3), Fluid3DPresets.Create(Fluid3DModel.Water, 16));
        Expect(() => Filled([shape, ball, pool], [into, Into(ball, pool, FluidPushes.FillPin)]), "which only smoke can be");

        // A card that names a Field it cannot see says so, with the words of this pin.
        var workspace = new ViewModels.Graph.GraphWorkspaceViewModel(new Models.Commands.UndoRedoManager());
        workspace.InitializeFromSnapshot(Scope([FilledBy(cloud, "Nowhere"), wind], []));
        workspace.EnterLocalFieldGraph([]);
        Require(workspace.TypeProblems.Single(item => item.Message.Contains("Nowhere")) is { } problem && problem.Node.Id == cloud.Id && problem.Message.Contains("Filled by"),
            "The Problems list says that nothing has the name.");
    }

    /// <summary>fluid-fill-still.lfxp: a ball of smoke that stands still. fluid-fill-start.lfxp: the same ball as the start, then a wind from below blows it.</summary>
    private static void WriteFilledFluids(string directory)
    {
        foreach (var still in new[] { true, false })
        {
            var (shape, ball) = Ball();
            var cloud = Cloud(still);
            File.WriteAllBytes(Path.Combine(directory, $"fluid-fill-{(still ? "still" : "start")}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                Scope([shape, ball, cloud], [new(shape.Id, ball.Id, "shapes", "shape"), Into(ball, cloud, FluidPushes.FillPin)]))));
        }
    }

    // A ball of 0.2 m in the middle of the box of 1 m, with a soft edge of 0.1 m.
    private static (GraphNodeSnapshot Shape, GraphNodeSnapshot Field) Ball() =>
        (SdfShape(("primitive", 0d), ("size", new[] { .2, 0, 0 }), ("center", new[] { .5, .5, .5 })), Kind(WorldFieldTable.SdfKind, "Ball", ("radius", .1), ("strength", 1d)));

    private static GraphNodeSnapshot Cloud(bool still) => State(PushedFluid("Cloud", 3), Fluid3DPresets.Create(Fluid3DModel.Smoke, 32) with
    {
        Still = still, FillAmount = 10, FillErosion = still ? .5f : 0, FillErosionSize = .1f, Buoyancy = 0, Vorticity = 0, DensityDissipation = 0,
        SourceAmount = 0, SourceY = .3f, SourceRadius = .15f, SourceVelocityY = 1
    });

    private static GraphNodeSnapshot State(GraphNodeSnapshot fluid, Fluid3DSettings settings) => fluid with
    {
        Parameters = [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json))]
    };

    private static GraphNodeSnapshot FilledBy(GraphNodeSnapshot fluid, string field) =>
        fluid with { Parameters = [.. fluid.Parameters!, Parameter(FluidPushes.FillPin, "string", field)] };

    // The one Fluid 3D of the package.
    private static JsonElement Filled(GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] wires) => Programs(Scope(nodes, wires));

    private static JsonElement Programs(GraphSnapshot graph)
    {
        GraphValidator.ValidateDocument(graph);
        using var gpu = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
        return gpu.RootElement.GetProperty("fluid3DPrograms").EnumerateArray().Single().Clone();
    }
}
