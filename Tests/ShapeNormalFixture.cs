using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

/// <summary>
/// #562 what Emit from Shape gives in the Spawn of a card, shape-normal.lfxp of --effect-node-fixtures: for each <see cref="Cases"/> a card on the CPU, "cpu 0",
/// and the same one on the GPU, "gpu 0". A particle is born at the Position, its colour is the Normal, and its opacity the x of the Normal that a Read Point gives at
/// the Location (0 for the inside of a solid, which has no Location).
/// </summary>
internal static class ShapeNormalFixture
{
    public const string File = "shape-normal.lfxp";

    /// <summary>A shape card and where the particles are on it: two that read a Point Set and two that are a formula.</summary>
    public static readonly (string Shape, string Pick)[] Cases = [("Cone", "surface"), ("Cone", "points"), ("Sphere", "inside"), ("Cone", "inside")];

    public static void Write(string directory)
    {
        var shapes = Cases.Select(item => item.Shape).Distinct().Select(shape => ShapeCards.Create(shape, shape)).ToArray();
        var root = GraphLayers.Ensure(new GraphSnapshot([], []), GraphLayer.Attribute, out var layer);
        var graph = root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new(shapes, []) } : node)], AutoDestroyWhenIdle = false };
        var cpu = Cases.Select((item, number) => Card($"cpu {number}", item.Shape, item.Pick)).ToArray();
        var gpu = Cases.Select((item, number) => Card($"gpu {number}", item.Shape, item.Pick)).Select((card, number) => card with // Capacity 11, 12, …: how a scene finds it
            { Parameters = [.. card.Parameters!.Where(value => value.Id != "capacity"), Parameter("capacity", "int", 11 + number)] }).ToArray();
        graph = (graph with { Nodes = [.. graph.Nodes, .. cpu, .. gpu] }).Alike();
        foreach (var card in gpu)
            _ = RunsOnTests.Switch(graph, card.Id, out graph);
        System.IO.File.WriteAllBytes(Path.Combine(directory, File), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        System.IO.File.WriteAllText(Path.Combine(directory, Path.ChangeExtension(File, ".txt")), string.Concat(cpu.Select(card => $"cpu {card.Id:D}\n")));
    }

    private static GraphNodeSnapshot Card(string name, string shape, string pick) => WorldFieldTests.System(name, (_, output, inner, wires) =>
    {
        var from = Node("EmitFromShape", Parameter("pointSet", "string", shape), Parameter("pick", "string", pick), Parameter("followEmitter", "bool", false));
        var (lanes, four, color) = (Node("BreakVector3"), Node("ComposeVector4", Parameter("a", "float", 0d)), Node("Vector4ToColor"));
        inner.AddRange([from, lanes, four, color]);
        wires.RemoveAll(wire => wire.TargetNodeId == output.Id && wire.TargetPortId == "color");
        wires.AddRange([new(from.Id, output.Id, "position", "position"), new(from.Id, lanes.Id, "a", "normal"), new(lanes.Id, four.Id, "r", "x"), new(lanes.Id, four.Id, "g", "y"),
            new(lanes.Id, four.Id, "b", "z"), new(four.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        if (pick == "inside") return;
        var (read, part) = (Node("PointSetRead"), Node("BreakVector3"));
        inner.AddRange([read, part]);
        wires.AddRange([new(from.Id, read.Id, "location", "location"), new(read.Id, part.Id, "a", "Normal"), new(part.Id, four.Id, "a", "x")]);
    }, (_, _, _, _) => { });
}
