using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// Packages for Unreal's Libera.Runtime.Rendering.RealRhiAcceptance, compiled by the current compiler:
/// OpaqueBatch.lfxp (a Cube and a /Game/LiberaTests/Transparent ModelDraw: one batch when both bind the opaque Cube) and
/// Ribbon.lfxp (a fixed two-point Ribbon, red to green, authored in host units with Z up).
/// </summary>
internal static class RealRhiFixtures
{
    public static void Run(string directory)
    {
        if (!Path.IsPathFullyQualified(directory))
            throw new ArgumentException("Supply an absolute, isolated fixture directory.");
        Directory.CreateDirectory(directory);
        WriteOpaqueBatch(Path.Combine(directory, "OpaqueBatch.lfxp"));
        WriteRibbon(Path.Combine(directory, "Ribbon.lfxp"));
        Console.WriteLine("Real RHI acceptance fixtures: " + directory);
    }

    private static void WriteOpaqueBatch(string path)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        // No material override: each draw uses its bound mesh's own material. Bound to the same opaque
        // mesh the two draws batch; binding the Transparent draw to a translucent mesh must split them.
        var cube = new EngineAsset("/Engine/BasicShapes/Cube.Cube", "Cube", "model", "Engine");
        var second = new EngineAsset("/Game/LiberaTests/Transparent.Transparent", "Transparent", "model", "Engine");
        // Effect space is Y up: offset on both horizontal axes so a side view sees two cubes.
        foreach (var (asset, x) in new[] { (cube, -1.2), (second, 1.2) })
        {
            var model = RenderNodeAuthoring.CreateModel(graph, asset, 0, x * 200);
            graph.SetParameter(model, "position", JsonSerializer.SerializeToElement(new[] { x, 0d, x }));
        }
        var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
        using (var json = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var paths = json.RootElement.GetProperty("nodes").EnumerateArray()
                .Where(draw => draw.GetProperty("kind").GetString() == "model")
                .Select(draw => draw.GetProperty("assetPath").GetString()).ToArray();
            Require(paths.Length == 2 && paths.Contains(cube.Path) && paths.Contains(second.Path),
                "Expected a Cube and a /Game/LiberaTests/Transparent ModelDraw.");
        }
        File.WriteAllBytes(path, SpawnableGroupPackageBinary.Serialize(package));
    }

    private static void WriteRibbon(string path)
    {
        var draw = Node(RibbonDrawSchema.DrawId,
            Parameter("assetPath", "string", "/Game/FX/T_Ribbon"),
            Parameter("cameraFacing", "bool", false),
            Parameter("up", "vector3", new[] { 0d, 0, 1 }));
        var list = Node(RibbonDrawSchema.ListId, Parameter("pointData", "string",
            "[{\"position\":[0,0,0],\"width\":0.5,\"color\":[1,0,0,1]}," +
            "{\"position\":[2,0,0],\"width\":0.5,\"color\":[0,1,0,1]}]"));
        var package = SpawnableGroupPackage.Compile(new GraphSnapshot([draw, list],
            [new GraphConnectionSnapshot(list.Id, draw.Id, "points")]));
        using (var json = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var ribbon = json.RootElement.GetProperty("nodes").EnumerateArray().Single();
            Require(ribbon.GetProperty("kind").GetString() == "ribbon" &&
                ribbon.GetProperty("ribbon").GetProperty("facing").GetString() == "fixedUp" &&
                ribbon.GetProperty("ribbon").GetProperty("points").GetArrayLength() == 2,
                "Expected one fixed-up two-point Ribbon.");
        }
        File.WriteAllBytes(path, SpawnableGroupPackageBinary.Serialize(package));
    }

    private static GraphNodeSnapshot Node(string id, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeId == Guid.Parse(id));
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
            definition.PortType, definition.PortCategory, Parameters: parameters);
    }

    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) =>
        new(id, type, JsonSerializer.SerializeToElement(value));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
