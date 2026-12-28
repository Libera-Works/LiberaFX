using System.Reflection;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

/// <summary>#599: Parent is the first pin of Transform. Wires go by the id of a pin, and a package has the slots it always had.</summary>
internal static class TransformInputTests
{
    public static void Run()
    {
        var definition = GraphNodeDefinition.Find(new("Transform"))!;
        Require(definition.InputPorts!.Select(port => port.Id).SequenceEqual(["parent", "position", "rotation", "scale"]), "Parent is not the first pin.");
        Slots();
        Change(definition);
        Wires();
        Console.WriteLine("Transform: Parent is the first pin, wires find their pin, and the slots of a package are the same.");
    }

    // Written before Parent moved: Position, Rotation, Scale are 0, 1, 2, and the order comes after the four pins.
    private static void Slots()
    {
        foreach (var parented in new[] { false, true })
        {
            var transform = Node("Transform", new("position", "vector3", Json(new[] { 1, 2, 3 })), new("rotation", "vector3", Json(new[] { 10, 20, 30 })),
                new("scale", "vector3", Json(new[] { 4, 5, 6 })), new("order", "enum:b0af61d2-29f6-4cc9-a71e-000000000201", Json(2)));
            var parent = Node("MatrixCompose");
            var graph = new GraphSnapshot([parent, transform], parented ? [new(parent.Id, transform.Id, "parent", "value")] : []);
            var bytes = VfxProgram.Compile(graph).ToBinary();
            var node = parented ? Enumerable.Range(0, 3).First(index => LfxbReader.Instruction(bytes, index)?.Op == VmOp.ComposeTransform) : LfxbReader.IndexOf(bytes, transform.Id);
            Require(LfxbReader.Constant(bytes, node, 0).SequenceEqual([1d, 2, 3]) && LfxbReader.Constant(bytes, node, 1).SequenceEqual([10d, 20, 30]) &&
                LfxbReader.Constant(bytes, node, 2).SequenceEqual([4d, 5, 6]), "The slots of Position, Rotation and Scale moved.");
            Require(LfxbReader.Parameters(bytes).Where(item => item.Node == node).Select(item => (int)item.Slot).Order().SequenceEqual([0, 1, 2, 4]), "The slots of a Transform are not 0, 1, 2 and 4.");
        }
    }

    // A value that changes in the editor goes to a running effect by its slot.
    private static void Change(GraphNodeDefinition definition)
    {
        var map = typeof(PackageParameterDelta).GetMethod("TryMapParameter", BindingFlags.Static | BindingFlags.NonPublic)!;
        foreach (var (id, slot) in new[] { ("position", 0u), ("rotation", 1u), ("scale", 2u) })
        {
            object?[] call = [definition, Node("Transform"), id, "vector3", Json(new[] { 1, 2, 3 }), 0u, false, null, null];
            Require(map.Invoke(null, call) is true && (uint)call[5]! == slot, $"A change of {id} goes to slot {call[5]}.");
        }
    }

    private static void Wires()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var (matrix, vector) = (graph.CreateNode(new("MatrixCompose")), graph.CreateNode(GraphNodeKind.FloatX3));
        foreach (var (source, port) in new[] { (matrix, "parent"), (vector, "position") })
        {
            // Without a pin, as an agent wires, and to the first pin that takes it, as a wire that is dropped on the ground and gets a new card.
            var target = graph.CreateNode(new("Transform"));
            Require(graph.TryConnectNodes(source, target, out var error) && graph.Connections.Last().TargetPortId == port, $"A wire of {source.Name} does not go to {port}: {error}");
            var other = graph.CreateNode(new("Transform"));
            Require(other.Definition.InputPorts!.First(item => graph.CanConnectNodes(source, other, out _, item.Id, replaceExisting: true, allowAutoConversion: true)).Id == port, $"A dropped wire of {source.Name} does not go to {port}.");
        }
        var saved = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(graph.CreateSnapshot()))!;
        var opened = new GraphWorkspaceViewModel(new UndoRedoManager());
        opened.InitializeFromSnapshot(saved);
        Require(opened.Connections.Select(wire => (wire.Source.Id, wire.Target.Id, wire.TargetPortId)).SequenceEqual(graph.Connections.Select(wire => (wire.Source.Id, wire.Target.Id, wire.TargetPortId))), "An opened file has other wires.");
    }

    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
    }

    private static JsonElement Json<T>(T value) => JsonSerializer.SerializeToElement(value);

    private static void Require(bool good, string problem)
    {
        if (!good) throw new InvalidOperationException(problem);
    }
}
