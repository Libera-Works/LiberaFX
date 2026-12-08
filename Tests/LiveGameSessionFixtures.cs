using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.ViewModels.Graph;

internal static class LiveGameSessionFixtures
{
    // Both packages are compiler output from the SAME authored graph. The second
    // adds Float + Add nodes and rewires position; it is not a parameter poke.
    public static void Run(string output)
    {
        Directory.CreateDirectory(output);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var scalar = graph.CreateNode(new("Float"));
        graph.SetParameter(scalar, "value", JsonSerializer.SerializeToElement(1.0));
        // The Direct Draw's Draw Matrix translates along X by the scalar: row 0 = (1, 0, 0, x).
        // Plain vector ops keep the program restartable (a Transform node lowers to custom operations).
        var position = graph.CreateNode(new("ComposeVector4"));
        graph.SetParameter(position, "r", JsonSerializer.SerializeToElement(1.0));
        Connect(scalar, position, "a");
        var draw = graph.CreateNode(new("MatrixCompose"));
        graph.SetParameter(draw, "row1", JsonSerializer.SerializeToElement(new[] { 0d, 1, 0, 0 }));
        graph.SetParameter(draw, "row2", JsonSerializer.SerializeToElement(new[] { 0d, 0, 1, 0 }));
        Connect(position, draw, "row0");
        var placed = DrawJson.PlacedModel(graph, "/Engine/BasicShapes/Cube.Cube");
        graph.DisconnectConnection(graph.Connections.Single(edge => edge.Target.Id == placed.Draw.Id && edge.TargetPortId == "drawMatrix"));
        graph.DeleteNode(placed.Placement);
        Connect(draw, placed.Draw, "drawMatrix");
        Save("Live.before.lfxp");
        var second = graph.CreateNode(new("Float"));
        graph.SetParameter(second, "value", JsonSerializer.SerializeToElement(2.0));
        var add = graph.CreateNode(new("Add"));
        Connect(scalar, add, "a");
        Connect(second, add, "b");
        graph.DisconnectConnection(graph.Connections.Single(edge => edge.Target.Id == position.Id && edge.TargetPortId == "a"));
        Connect(add, position, "a");
        Save("Live.after.lfxp");
        graph.CreateNode(new("OnDestroy")); // explicitly unsupported side effects
        Save("Live.unsupported.lfxp");
        File.WriteAllText(Path.Combine(output, "Live.identities.json"),
            JsonSerializer.Serialize(new { position = position.Id, draw = placed.Draw.Id, before = 1, after = 3 }));
        Console.WriteLine("Live game component graph-replacement compiler fixtures: " + output);
        return;
        void Connect(GraphNodeViewModel source, GraphNodeViewModel target, string port)
        {
            if (!graph.TryConnectNodes(graph.GetNode(source.Id), graph.GetNode(target.Id), out var error, port,
                source.Definition.OutputPorts is { Count: > 0 } ? "value" : null))
                throw new InvalidOperationException(error);
        }
        void Save(string name)
        {
            var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
            File.WriteAllBytes(Path.Combine(output, name), SpawnableGroupPackageBinary.Serialize(package));
        }
    }
}
