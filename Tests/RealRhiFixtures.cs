using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// Packages for Unreal's Libera.Runtime.Rendering.RealRhiAcceptance, compiled by the current compiler:
/// OpaqueBatch.lfxp (Direct Draw models of a Cube and /Game/LiberaTests/Transparent: one batch when both bind the opaque Cube) and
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
        // Two Direct Draws with a Model card each. No material override: each draw uses its bound mesh's
        // own material. Bound to the same opaque mesh the two draws batch; binding the Transparent draw to
        // a translucent mesh must split them.
        var cube = "/Engine/BasicShapes/Cube.Cube";
        var second = "/Game/LiberaTests/Transparent.Transparent";
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        // Effect space is Y up: offset on both horizontal axes so a side view sees two cubes.
        foreach (var (asset, x) in new[] { (cube, -1.2), (second, 1.2) })
        {
            var draw = Named(DirectDrawSchema.KindName) with { ChildGraph = DirectDrawSchema.CreateModelChild(out var modelPin, out _) };
            var model = Named("EngineModel") with { Parameters = [Parameter("assetPath", "string", asset)] };
            var matrix = Named("MatrixCompose") with
            {
                Parameters = [Parameter("row0", "vector4", new[] { 1, 0, 0, x }),
                    Parameter("row1", "vector4", new[] { 0d, 1, 0, 0 }),
                    Parameter("row2", "vector4", new[] { 0, 0, 1, x })]
            };
            nodes.AddRange([draw, model, matrix]);
            edges.AddRange([new(matrix.Id, draw.Id, "drawMatrix", "value"), new(model.Id, draw.Id, modelPin, "value")]);
        }
        var package = SpawnableGroupPackage.Compile(LiberaFx.Tests.RibbonTestGraphs.Direct(new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false }));
        using (var json = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var paths = json.RootElement.GetProperty("cpuParticles").EnumerateArray()
                .Where(draw => draw.GetProperty("kind").GetString() == "model")
                .Select(draw => draw.GetProperty("model").GetProperty("assetPath").GetString()).ToArray();
            Require(paths.Length == 2 && paths.Contains(cube) && paths.Contains(second),
                "Expected a Cube and a /Game/LiberaTests/Transparent Direct Draw model.");
        }
        File.WriteAllBytes(path, SpawnableGroupPackageBinary.Serialize(package));
    }

    private static GraphNodeSnapshot Named(string typeName)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static void WriteRibbon(string path)
    {
        var draw = Node(RibbonRendererCompiler.CpuTypeId,
            Parameter("assetPath", "string", "/Game/FX/T_Ribbon"),
            Parameter("cameraFacing", "bool", false),
            Parameter("up", "vector3", new[] { 0d, 0, 1 }));
        var list = Node(RibbonRendererCompiler.ListId, Parameter("pointData", "string",
            "[{\"position\":[0,0,0],\"width\":0.5,\"color\":[1,0,0,1]}," +
            "{\"position\":[2,0,0],\"width\":0.5,\"color\":[0,1,0,1]}]"));
        var package = SpawnableGroupPackage.Compile(LiberaFx.Tests.RibbonTestGraphs.Direct(new GraphSnapshot([draw, list],
            [new GraphConnectionSnapshot(list.Id, draw.Id, "points")])));
        using (var json = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var ribbon = json.RootElement.GetProperty("cpuParticles").EnumerateArray().Single();
            Require(ribbon.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon" &&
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
