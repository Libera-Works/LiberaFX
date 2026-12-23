using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #396: the Problems list names a CPU Particle whose Emitter Matrix is connected while no stage reads it: its particles stay
// at the effect's origin. And no bundled sample is such an effect, unless it is named here with the reason.
internal static class EmitterMatrixHintTests
{
    // Their drops and sparks are repaired with the new collision samples (#368).
    private static readonly string[] Known = ["CpuCollideSceneDepth", "CpuEventRainSplash"];

    public static void Run(string library)
    {
        var wrong = new List<string>();
        void Check(string name, GraphSnapshot graph, params Guid[] expected)
        {
            var found = EmitterMatrixHints.Of(graph, () => graph).Select(hint => hint.NodeId).ToArray();
            if (!found.SequenceEqual(expected)) wrong.Add($"{name}: {found.Length} hint(s), {expected.Length} expected");
        }

        var owner = FinishFixtures.Node(OwnerMatrixLowering.KindName);
        var still = WaitForSignalTests.System(3, false);
        GraphSnapshot Root(GraphNodeSnapshot system, string port = "emitterMatrix") => new([owner, system], [new(owner.Id, system.Id, port, "value")]);
        Check("no stage reads the matrix", Root(still), still.Id);
        Check("nothing is connected", new([owner, still], []));
        Check("the Draw Matrix places the particles", Root(still, "drawMatrix"));
        Check("both are connected", Root(still) with { Connections = [.. Root(still).Connections, .. Root(still, "drawMatrix").Connections] });

        var input = FinishFixtures.Node("CpuParticleEmitterInput");
        Check("an Emitter Input that nothing uses", Root(InSpawn(still, input)), still.Id);
        foreach (var port in new[] { "position", "matrix", "trMatrix", "scale" }) Check($"a stage uses {port}", Root(InSpawn(still, input, port)));
        Check("a stage uses only the rate", Root(InSpawn(still, input, "rate")), still.Id);
        foreach (var follow in new[] { true, false })
            Check($"Emit from Shape, follow emitter {follow}", Root(InSpawn(still, FinishFixtures.Node(EmitShapes.NodeKind, FinishFixtures.Parameter("followEmitter", "bool", follow)))),
                follow ? [] : [still.Id]);
        Check("Follow Curve places by the emitter", Root(InSpawn(still, FinishFixtures.Node("PointSetCurveFollow"))));
        Check("a stage reads a World Field", Root(InSpawn(still, FinishFixtures.Node("CpuParticleWorldField"))));
        Check("a stage collides with a box of the effect", Root(InSpawn(still, FinishFixtures.Node("CollideBox"))));
        Check("a stage collides only with what the camera sees", Root(InSpawn(still, FinishFixtures.Node("CollideSceneDepth"))), still.Id);
        Check("the position is a value of the effect graph", Root(InSpawn(still, FinishFixtures.Node("CpuParticleInputVector3"), null, toPosition: true)));
        foreach (var (kind, expected) in new[] { (PointSetTable.EventsKind, 0), (PointSetTable.ParticlesKind, 0), (PointSetTable.ExternalPointsKind, 0), (PointSetTable.EngineMeshKind, 1) })
        {
            var points = FinishFixtures.Node(kind);
            var set = FinishFixtures.Node(PointSetTable.OutputKind, FinishFixtures.Parameter("name", "string", "Places"));
            var attributes = FinishFixtures.Node(GraphLayers.AttributeLayerKind) with { ChildGraph = new([points, set], [new(points.Id, set.Id, "points", "value")]) };
            var graph = Root(InSpawn(still, FinishFixtures.Node("PointSetSample", FinishFixtures.Parameter("pointSet", "string", "Places")), null, toPosition: true));
            Check($"the position is a point of {kind}", graph with { Nodes = [.. graph.Nodes, attributes] }, expected == 0 ? [] : [still.Id]);
        }
        var inGroup = FinishFixtures.Node("GraphGroup") with { ChildGraph = new([input], [new(input.Id, Guid.NewGuid(), "value", "position")]) };
        Check("a group in the stage uses it", Root(InSpawn(still, inGroup)));
        foreach (var kind in new[] { GraphNodeKind.GraphGroup, GraphNodeKind.SpawnableGroup })
        {
            var group = FinishFixtures.Node(kind.Value) with { ChildGraph = Root(still) };
            Check($"in a {kind.Value}", new([group], []), group.Id);
        }

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(Root(still));
        if (workspace.TypeProblems is not [{ Node.Id: var at, Message: var message }] || at != still.Id || !message.StartsWith(still.Name, StringComparison.Ordinal))
            wrong.Add($"the Problems list: {string.Join("; ", workspace.TypeProblems.Select(problem => problem.Message))}");

        foreach (var name in ParticleSamples.Names)
        {
            var sample = ParticleSamples.Create(name);
            var systems = EmitterMatrixHints.Of(sample, () => sample).Select(hint => hint.System.Name).ToArray();
            if (systems.Length != 0 != Known.Contains(name))
                wrong.Add(systems.Length == 0 ? $"{name} is repaired: take it out of the list" : $"{name}: {string.Join(", ", systems)} stay at the effect's origin");
        }
        // The repaired ones: where a particle starts goes with the owner, also when it is turned and scaled.
        double[] origin = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0], away = [0, 0, 2, 30, 0, 2, 0, -4, -2, 0, 0, 12];
        foreach (var name in new[] { ParticleSamples.GpuStandardModules, "GpuRibbonDust", "CpuDroneShowBreak" })
        {
            List<double[]> Start(double[] rows) => EffectNodePlayTests.Points(ParticleSamples.Create(name), rows, library, steps: [0])[0];
            var (here, there) = (Start(origin), Start(away));
            var off = here.Count != there.Count || here.Count == 0 ? double.MaxValue : here.Zip(there, (at, to) => Enumerable.Range(0, 3).Max(axis =>
                Math.Abs(away[axis * 4] * at[0] + away[axis * 4 + 1] * at[1] + away[axis * 4 + 2] * at[2] + away[axis * 4 + 3] - to[axis]))).Max();
            if (off > 1e-3) wrong.Add($"{name}: {here.Count} and {there.Count} particles, up to {off:0.###} m from where the owner places them");
        }
        if (wrong.Count != 0) throw new InvalidOperationException(string.Join(Environment.NewLine, wrong));
        Console.WriteLine($"Emitter Matrix hints: passed; {ParticleSamples.Names.Count} samples, {Known.Length} still to repair.");
    }

    // The system with one more node in its Spawn stage; a port of it is used by the stage.
    private static GraphNodeSnapshot InSpawn(GraphNodeSnapshot system, GraphNodeSnapshot added, string? port = null, bool toPosition = false)
    {
        var position = FinishFixtures.Node("CpuParticleSetPosition");
        if (toPosition) return InSpawn(InSpawn(system, position), added, new(added.Id, position.Id, "value"));
        return InSpawn(system, added, port is null ? null : new GraphConnectionSnapshot(added.Id, system.Id, "value", port));
    }

    private static GraphNodeSnapshot InSpawn(GraphNodeSnapshot system, GraphNodeSnapshot added, GraphConnectionSnapshot? wire) => system with
    {
        ChildGraph = system.ChildGraph! with
        {
            Nodes = [.. system.ChildGraph.Nodes.Select(stage => CpuParticleSchema.Name(stage.Kind) != "CpuParticleSpawn" ? stage : stage with
            {
                ChildGraph = stage.ChildGraph! with
                {
                    Nodes = [.. stage.ChildGraph.Nodes, added],
                    Connections = wire is null ? stage.ChildGraph.Connections : [.. stage.ChildGraph.Connections, wire]
                }
            })]
        }
    };
}
