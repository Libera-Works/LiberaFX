using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

/// <summary>
/// #562 Read Particle By ID, read-by-id.lfxp of --effect-node-fixtures: two cards on the CPU, "cpu 0" and "cpu 1", and the same ones on the GPU, "gpu 0" and "gpu 1".
/// Card 1 is also born on a shape: such a system runs alone on the GPU, one like card 0 with others of its kind. Two births in a step of 1/60 s, a life of
/// three and a half steps. A particle is born at 0.1 x its ID beside where the one before it is, and 0.1 m/s faster; the first of a step finds that one, the second does not,
/// because it reads the particles as they were before the step. Each step it goes a tenth of the other one's velocity, and shows of the other one: whether it lives, ten times its age,
/// its Mark (a custom attribute, 0.01 x its ID) and its place on x as the colour, 1 + its life as the width; and as the height 1, or 2 while the particle five before it lives.
/// </summary>
internal static class ReadByIdFixture
{
    public const string File = "read-by-id.lfxp";
    private const string Mark = "Mark";

    public static void Write(string directory)
    {
        var root = GraphLayers.Ensure(new GraphSnapshot([], []), GraphLayer.Attribute, out var layer);
        var graph = root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([ShapeCards.Create("Cone", "Cone")], []) } : node)], AutoDestroyWhenIdle = false, FixedStepRate = 60 };
        GraphNodeSnapshot[] Cards(string kind) => [.. Enumerable.Range(0, 2).Select(number => Card($"{kind} {number}", 11 + number, number == 1))]; // the capacity: how a scene finds it
        var (cpu, gpu) = (Cards("cpu"), Cards("gpu"));
        graph = (graph with { Nodes = [.. graph.Nodes, .. cpu, .. gpu] }).Alike();
        graph = graph with { Nodes = [.. graph.Nodes.Select(node => cpu.Concat(gpu).Any(card => card.Id == node.Id) ? SpreadBirthsFixtures.Off(node) : node)] }; // the ages are whole steps
        foreach (var card in gpu)
            _ = RunsOnTests.Switch(graph, card.Id, out graph);
        System.IO.File.WriteAllBytes(Path.Combine(directory, File), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        System.IO.File.WriteAllText(Path.Combine(directory, Path.ChangeExtension(File, ".txt")), string.Concat(cpu.Select(card => $"cpu {card.Id:D}\n")));
    }

    private static GraphNodeSnapshot Card(string name, int capacity, bool shape)
    {
        var mark = ParticleAttributeSchema.Write([new(Mark, "Float")]);
        var pin = ParticleAttributeSchema.PinId(Mark);
        // The particle so many before this one.
        GraphNodeSnapshot Before(int count, List<GraphNodeSnapshot> inner, List<GraphConnectionSnapshot> wires)
        {
            var (id, less, read) = (Node("CpuParticleId"), Node("Add", Parameter("b", "float", (double)-count)), Node("CpuParticleReadById", mark));
            inner.AddRange([id, less, read]);
            wires.AddRange([new(id.Id, less.Id, "a", "value"), new(less.Id, read.Id, "id")]);
            return read;
        }
        var card = WorldFieldTests.System(name, (_, output, inner, wires) =>
        {
            var other = Before(1, inner, wires);
            var (id, place, number, at, sum, faster, life) = (Node("CpuParticleId"), Node("Multiply", Parameter("b", "float", .1)), Node("Multiply", Parameter("b", "float", .01)), Node("ComposeVector3"),
                Node("AddVector3"), Node("AddVector3", Parameter("b", "vector3", new[] { 0, .1, 0 })), Node("Float", Parameter("value", "float", 3.5 / 60)));
            inner.AddRange([id, place, number, at, sum, faster, life]);
            wires.RemoveAll(wire => wire.TargetNodeId == output.Id && wire.TargetPortId == "life");
            wires.AddRange([new(id.Id, place.Id, "a", "value"), new(id.Id, number.Id, "a", "value"), new(place.Id, at.Id, "x"), new(at.Id, sum.Id, "a", Port("ComposeVector3")), new(other.Id, sum.Id, "b", "position"),
                new(other.Id, faster.Id, "a", "velocity"), new(faster.Id, output.Id, "velocity"), new(number.Id, output.Id, pin), new(life.Id, output.Id, "life")]);
            if (!shape) { wires.Add(new(sum.Id, output.Id, "position")); return; }
            var (from, both) = (Node("EmitFromShape", Parameter("pointSet", "string", "Cone"), Parameter("pick", "string", "points"), Parameter("followEmitter", "bool", false)), Node("AddVector3"));
            inner.AddRange([from, both]);
            wires.AddRange([new(sum.Id, both.Id, "a"), new(from.Id, both.Id, "b", "position"), new(both.Id, output.Id, "position")]);
        }, (_, output, inner, wires) =>
        {
            var self = inner.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
            var (other, far) = (Before(1, inner, wires), Before(5, inner, wires));
            var (part, sum, lives, age, lanes, four, color) = (Node("MultiplyVector3", Parameter("b", "vector3", new[] { .1, .1, .1 })), Node("AddVector3"), Node("BoolToFloat"), Node("Multiply", Parameter("b", "float", 10d)),
                Node("BreakVector3"), Node("ComposeVector4"), Node("Vector4ToColor"));
            var (long1, farLives, high, size) = (Node("Add", Parameter("b", "float", 1d)), Node("BoolToFloat"), Node("Add", Parameter("b", "float", 1d)), Node("ComposeVector2"));
            inner.AddRange([part, sum, lives, age, lanes, four, color, long1, farLives, high, size]);
            wires.RemoveAll(wire => wire.TargetNodeId == output.Id && wire.TargetPortId == "size");
            wires.AddRange([new(other.Id, part.Id, "a", "velocity"), new(part.Id, sum.Id, "a"), new(self.Id, sum.Id, "b", "position"), new(sum.Id, output.Id, "position"),
                new(other.Id, lives.Id, "a", "found"), new(lives.Id, four.Id, "r"), new(other.Id, age.Id, "a", "age"), new(age.Id, four.Id, "g"), new(other.Id, four.Id, "b", pin),
                new(other.Id, lanes.Id, "a", "position"), new(lanes.Id, four.Id, "a", "x"), new(four.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color"),
                new(other.Id, long1.Id, "a", "life"), new(long1.Id, size.Id, "x"), new(far.Id, farLives.Id, "a", "found"), new(farLives.Id, high.Id, "a"), new(high.Id, size.Id, "y"),
                new(size.Id, output.Id, "size", "value")]);
        }, burst: 0);
        return card with { Parameters = [.. card.Parameters!.Where(value => value.Id is not ("capacity" or "rate" or ParticleAttributeSchema.List)), Parameter("capacity", "int", capacity), Parameter("rate", "float", 120d), mark],
            ChildGraph = card.ChildGraph! with { Nodes = [.. card.ChildGraph.Nodes.Select(stage => stage.ChildGraph is null || !CpuParticleSchema.IsStage(stage.Kind) ? stage : stage with { ChildGraph = stage.ChildGraph with {
                Nodes = [.. stage.ChildGraph.Nodes.Select(node => !ParticleAttributeSchema.IsStageCard(node.Kind) ? node : node with { Parameters = [.. (node.Parameters ?? []).Where(value => value.Id != ParticleAttributeSchema.List), mark] })] } })] } };
    }

    private static string? Port(string kind) => GraphNodeDefinition.Find(new(kind))!.OutputPorts?.FirstOrDefault()?.Id;
}
