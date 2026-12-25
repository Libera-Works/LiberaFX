using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// Pushed by (#455, docs/design/fluid-fields.md section 6): the one Field that pushes a fluid, by a wire or by its name, the
// order in which the fluids of an effect step, and the loops.
internal static partial class WorldFieldTests
{
    internal static void FluidPushing()
    {
        foreach (var kind in new[] { "Fluid2D", "Fluid3D" })
            Require(Definition(kind).InputPorts!.Any(port => port.Id == FluidPushes.Pin && port.PortType == "Field") &&
                Definition(kind).Parameters.Any(item => item.Id == FluidPushes.Pin && item.Type == "string"), $"{kind} has the pin Pushed by and a name behind it.");

        var a = PushedFluid("A", 2); var b = PushedFluid("B", 3); var c = PushedFluid("C", 2);
        var wind = Field("WorldFieldPublishAttractor", "Wind", []);
        var carried = Field(WorldFieldTable.CompositeKind, "Both", []);

        // Nothing pushes: no number in the package, as before.
        Require(Pushes([a], []) is [{ PushedBy: null, StepOrder: 0, InLoop: false }], "A fluid that nothing pushes.");
        // A wire from a Field, from a fluid, and a chain of three in the wrong order of cards.
        Require(Pushes([wind, a], [Into(wind, a)]) is [{ PushedBy: 0 }], "A Primitive Field pushes a fluid.");
        var chain = Pushes([c, b, a, wind], [Into(b, c), Into(a, b), Into(wind, a)]).ToDictionary(item => item.Id);
        Require(chain[a.Id].StepOrder == 0 && chain[b.Id].StepOrder == 1 && chain[c.Id].StepOrder == 2 && chain.Values.All(item => !item.InLoop),
            "A fluid steps after those that push it, a flat one and a volume in one order.");
        // Through a Composite, both of its fluids come first.
        var joined = Pushes([c, carried, b, a], [Into(a, carried, "a"), Into(b, carried, "b"), Into(carried, c), Into(a, b)]).ToDictionary(item => item.Id);
        Require(joined[a.Id].StepOrder == 0 && joined[b.Id].StepOrder == 1 && joined[c.Id].StepOrder == 2, "The fluids behind a Composite step first.");

        // Loops: two fluids that push each other, by wires, by names and by both; what hangs on the loop comes after it.
        var loop = Pushes([a, b, c], [Into(a, b), Into(b, a), Into(b, c)]).ToDictionary(item => item.Id);
        Require(loop[a.Id] is { InLoop: true, StepOrder: 0 } && loop[b.Id] is { InLoop: true, StepOrder: 0 } && loop[c.Id] is { InLoop: false, StepOrder: 1 },
            "Two fluids that push each other read the frame before; the third does not.");
        var named = Pushes([Named(a, "B"), Named(b, "A")], []);
        Require(named.All(item => item is { InLoop: true, PushedBy: not null }), "A loop through names is found as one through wires.");
        Require(Pushes([Named(a, "B"), b], [Into(a, b)]).All(item => item.InLoop), "A loop of a name and a wire is found.");
        Require(Pushes([Named(a, "A")], []) is [{ InLoop: true, PushedBy: 0 }], "A fluid that pushes itself is the shortest loop.");
        Require(FluidPushes.InLoop(Scope([a, b, c], [Into(a, b), Into(b, a), Into(b, c)])).SetEquals([a.Id, b.Id]), "The cards of the loop have the note.");
        // A placed effect is an effect of its own: a Field in it may have the name of one here.
        var twice = Scope([wind, a, b], [Into(a, b), Into(b, a)]);
        var placed = EffectNodePlayTests.Parent(Asset(Reader("Leaf", Scope([wind], []), "Wind", ("velocity", "x"), ("velocity", "y"), ("velocity", "z"), ("count", null)).Alike()));
        Require(FluidPushes.InLoop(twice with { Nodes = [.. twice.Nodes, .. placed.Nodes], Connections = [.. twice.Connections, .. placed.Connections] }).SetEquals([a.Id, b.Id]),
            "They have it beside an Effect node whose effect uses the same names.");

        // The wire counts before the name, also when the name is wrong.
        var both = Pushes([wind, b, Named(a, "B")], [Into(wind, a)]).Single(item => item.Id == a.Id);
        Require(both is { PushedBy: 0, StepOrder: 0 }, "A wire counts before the name.");
        Require(Pushes([wind, Named(a, "Nowhere")], [Into(wind, a)]).Single().PushedBy == 0, "A name behind a wire is not read.");
        // A name: of a World Field, of a Field of the scope above, of a Field of a sibling.
        var world = WithField(Scope([Named(a, "Breeze")], []), Field("WorldFieldPublishAttractor", "Breeze", []));
        Require(Read(world).Single().PushedBy == 0, "A World Field pushes a fluid by its name.");
        Expect(() => Pushes([Named(a, "Nowhere"), wind], []), "is pushed by Field 'Nowhere', which this effect does not have. Choose a Field in Pushed by");
        Expect(() => Pushes([Named(a, "Nowhere")], []), "'Nowhere'");
        var hidden = Scope([Named(a, "Wind")], []);
        hidden = hidden with { Nodes = [.. hidden.Nodes, Node("SpawnableGroup") with { Name = "Other", ChildGraph = Scope([wind], []) }] };
        Expect(() => WorldFieldTable.Extract(LocalFieldLowering.HoistProviders(hidden)).ValidateLocalReads(LocalFieldLowering.HoistProviders(hidden)), "reads Local Field 'Wind' of Other");
        // A loop without a fluid stays an error.
        var second = Field(WorldFieldTable.CompositeKind, "Second", []);
        Expect(() => Pushes([carried, second, wind, a], [Into(second, carried, "a"), Into(wind, carried, "b"), Into(carried, second, "a"), Into(wind, second, "b"), Into(carried, a)]),
            "feeds back into itself");
    }

    /// <summary>What the cards say: the note of a loop, the name that nothing has, and which of a wire and a name counts.</summary>
    internal static void FluidPushingCards()
    {
        var a = PushedFluid("A", 2); var b = PushedFluid("B", 3); var wind = Field("WorldFieldPublishAttractor", "Wind", []);
        var loop = Open(Scope([Named(a, "A"), b], [Into(a, b)]));
        Require(Card(loop, a).FieldReadbackSummary.Length > 0 && Card(loop, b).FieldReadbackSummary.Length == 0, "Only the card of the loop has the note.");
        Require(loop.TypeProblems.Count == 0, "A loop is no problem: " + string.Join(" | ", loop.TypeProblems.Select(item => item.Message)));

        var unknown = Open(Scope([Named(a, "Nowhere"), wind], []));
        Require(unknown.TypeProblems.Single(item => item.Message.Contains("Nowhere")).Node.Id == a.Id && Card(unknown, a).HasDiagnostics,
            "The card says that nothing has the name, and the Problems list too.");
        Require(Name(unknown, a) is { HasConnection: false, CanEditValue: true }, "Without a wire the name counts.");
        var wired = Open(Scope([Named(a, "Nowhere"), wind], [Into(wind, a)]));
        Require(wired.TypeProblems.Count == 0 && Name(wired, a) is { HasConnection: true, CanEditValue: false }, "With a wire the name is not active, so it is no problem.");

        static GraphWorkspaceViewModel Open(GraphSnapshot graph)
        {
            var workspace = new GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
            workspace.InitializeFromSnapshot(graph);
            workspace.EnterLocalFieldGraph([]);
            return workspace;
        }
        static GraphNodeViewModel Card(GraphWorkspaceViewModel workspace, GraphNodeSnapshot node) => workspace.Nodes.Single(item => item.Id == node.Id);
        static NodeParameterEditorViewModel Name(GraphWorkspaceViewModel workspace, GraphNodeSnapshot node) =>
            Card(workspace, node).InlineParameters.Single(item => item.Id == FluidPushes.Pin);
    }

    private sealed record PushedProgram(Guid Id, int? PushedBy, int StepOrder, bool InLoop);

    private static IReadOnlyList<PushedProgram> Pushes(GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] wires) => Read(Scope(nodes, wires));

    private static IReadOnlyList<PushedProgram> Read(GraphSnapshot graph)
    {
        GraphValidator.ValidateDocument(graph);
        using var gpu = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
        return new[] { "fluidPrograms", "fluid3DPrograms" }.SelectMany(kind => gpu.RootElement.TryGetProperty(kind, out var programs) ? programs.EnumerateArray().ToArray() : [])
            .Select(item => new PushedProgram(item.GetProperty("nodeId").GetGuid(), item.TryGetProperty("pushedBy", out var by) ? by.GetInt32() : null,
                item.TryGetProperty("stepOrder", out var order) ? order.GetInt32() : 0, item.TryGetProperty("inLoop", out var loop) && loop.GetBoolean())).ToArray();
    }

    private static GraphSnapshot Scope(GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] wires)
    {
        var container = LocalFieldTestGraphs.Container(nodes[0]);
        return new GraphSnapshot([container with { ChildGraph = new GraphSnapshot(nodes, wires) }], []) { AutoDestroyWhenIdle = false };
    }

    private static GraphConnectionSnapshot Into(GraphNodeSnapshot from, GraphNodeSnapshot to, string pin = FluidPushes.Pin) => new(from.Id, to.Id, pin, "field");

    private static GraphNodeSnapshot Named(GraphNodeSnapshot fluid, string field) =>
        fluid with { Parameters = [.. fluid.Parameters!, Parameter(FluidPushes.Pin, "string", field)] };

    private static GraphNodeSnapshot PushedFluid(string name, int dimensions) => Node($"Fluid{dimensions}D") with
    {
        Name = name,
        Parameters = [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(dimensions == 2
            ? new GpuEditorState { Fluid2D = new Fluid2DSettings { Width = 32, Height = 32 } }
            : new GpuEditorState { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke, 16) }, GpuParticleEditorService.Json))]
    };
}
