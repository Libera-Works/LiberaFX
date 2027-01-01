using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using static ValueLogicTests;

/// <summary>#464: wires with types in the graph of a Procedural Texture or Material.</summary>
internal static class PictureTypesTests
{
    public static void Run()
    {
        Maths();
        Wires();
        RealPictures();
        Console.WriteLine("Types of picture values: node files, maths, constants, tooltips, refused wires and all pictures of the samples and groups passed.");
    }

    private static IEnumerable<(string File, GraphSnapshot Graph, NodePlace Place)> Pictures()
    {
        IEnumerable<(GraphSnapshot, NodePlace)> Inside(GraphSnapshot graph, NodePlace place)
        {
            if (place is NodePlace.ProceduralTexture or NodePlace.ProceduralMaterial || PictureTypes.IsPicture(graph.Nodes)) yield return (graph, place);
            foreach (var node in graph.Nodes)
                if (node.ChildGraph is { } child)
                    foreach (var found in Inside(child, NodeAvailability.ChildPlace(node, place))) yield return found;
        }
        var assets = Path.Combine(AppContext.BaseDirectory, "Assets");
        foreach (var path in Directory.GetFiles(Path.Combine(assets, "Samples"), "*.lfxproj").Order(StringComparer.Ordinal))
        {
            using var stream = new MemoryStream(File.ReadAllBytes(path));
            foreach (var (graph, place) in Inside(ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph, NodePlace.Effect)) yield return (Path.GetFileNameWithoutExtension(path), graph, place);
        }
        foreach (var path in Directory.GetFiles(Path.Combine(assets, "Modules"), "*.lfxgroup").Order(StringComparer.Ordinal))
        {
            using var stream = new MemoryStream(File.ReadAllBytes(path));
            var asset = GroupAssetLibrary.ReadAsset(stream);
            foreach (var (graph, place) in Inside(asset.Graph, NodePlace.Effect)) yield return (asset.Name, graph, place);
        }
    }

    private static string? Gives(string kind, (string Id, string Type, object Value)[] values, params (string Port, GraphNodeSnapshot Source)[] inputs)
    {
        var node = Node(kind, values);
        var graph = new GraphSnapshot([node, .. inputs.Select(input => input.Source).Distinct()], [.. inputs.Select(input => new GraphConnectionSnapshot(input.Source.Id, node.Id, input.Port, "value"))]);
        return GraphPolymorphism.Resolve(graph)[node.Id].GetOutputPortType("value");
    }

    private static void Maths()
    {
        var (uv, ring, texture, normal) = (Node("ImageUV"), Node("ImageRing"), Node("ImageTextureSample"), Node("ImageSurfaceNormal"));
        foreach (var (kind, expected, inputs) in new (string, string, (string, GraphNodeSnapshot)[])[]
        {
            ("ImageUV", "FloatX2", []), ("ImageRing", "Float", []), ("ImageTextureSample", "Color", []), ("ImageSurfaceNormal", "FloatX3", []),
            ("ImageMultiply", "Float", [("a", ring), ("b", ring)]), ("ImageMultiply", "FloatX2", [("a", uv), ("b", ring)]),
            ("ImageMultiply", "Color", [("a", ring), ("b", texture)]), ("ImageMultiply", "FloatX3", [("a", normal), ("b", uv)]),
            ("ImageSin", "FloatX2", []), ("ImageRemap", "Float", [("a", ring)]), ("ImageClamp", "Color", [("a", texture)]), ("ImageLength", "Float", [("a", uv)])
        })
            Require(Gives(kind, [], inputs) is var type && type == expected, $"{kind} of {string.Join(", ", inputs.Select(input => input.Item2.Name))} gives {type}, not {expected}.");
        Require(Gives("ImageConstant", []) == "Float", "A constant of four equal numbers is one number.");
        Require(Gives("ImageConstant", [("red", "float", .5)]) == "FloatX4", "A constant of different numbers is four numbers.");
        for (var width = 1; width <= 4; width++)
            Require(Gives("ImageParticleParam", [("parameterWidth", "int", width)]) == (width == 1 ? "Float" : "FloatX" + width), $"A particle value {width} wide says so.");
    }

    private static void Wires()
    {
        foreach (var (source, refused) in new[] { ("ImageRing", true), ("ImageUV", true), ("ImageNormalMap", false), ("ImageTextureSample", false), ("ImageComposeVector3", false) })
        {
            var (from, result) = (Node(source), Node("ImageResult"));
            var wrong = GraphTypeDiagnostics.Analyze(new([from, result], [new(from.Id, result.Id, "normal", "value")]), place: NodePlace.ProceduralMaterial);
            Require(wrong.Count == (refused ? 1 : 0), $"{source} -> Normal is {(refused ? "refused: a direction has three numbers" : "taken")}.");
            Require(GraphTypeDiagnostics.Analyze(new([from, result], [new(from.Id, result.Id, "color", "value")]), place: NodePlace.ProceduralMaterial).Count == 0, $"Any value joined to Color is shown: {source}.");
        }
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var ring = new GraphNodeViewModel(workspace, GraphNodeDefinition.Find(new("ImageRing"))!, "Ring", 0, 0);
        Require(ring.InputPorts.Single().ToolTip.Contains("Vector2", StringComparison.Ordinal) && ring.OutputPorts.Single().ToolTip.Contains("Scalar", StringComparison.Ordinal),
            $"The tooltips of the pins say the type: {ring.InputPorts.Single().ToolTip}, {ring.OutputPorts.Single().ToolTip}.");
    }

    // No picture that exists may have a wire that is refused now.
    private static void RealPictures()
    {
        var wires = 0;
        foreach (var (file, graph, _) in Pictures())
        {
            wires += graph.Connections.Count;
            var wrong = GraphTypeDiagnostics.Analyze(graph, includeChildren: false, place: NodePlace.ProceduralMaterial);
            Require(wrong.Count == 0, $"{file}: {GraphTypeDiagnostics.Describe(wrong)}");
        }
        Require(wires > 5000, $"Only {wires} wires of pictures were looked at.");
    }
}
