using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#527: a copied Procedural Material has new node ids and keeps the links of its particle parameters. Every renderer draws it.</summary>
internal static class CopiedMaterialTests
{
    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }

    private static bool IsMaterial(GraphNodeSnapshot node) => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial";

    /// <summary>The graph with its material copied and pasted in the editor, and wired in place of the first one.</summary>
    internal static GraphSnapshot Copied(GraphSnapshot graph)
    {
        var material = graph.Nodes.Single(IsMaterial);
        var editor = new GraphWorkspaceViewModel(new UndoRedoManager());
        editor.InitializeFromSnapshot(new GraphSnapshot([material], []));
        editor.SelectNode(editor.GetNode(material.Id));
        editor.PasteSnapshot(editor.CreateSelectionSnapshot(), 200, 200);
        var copy = editor.CreateSnapshot().Nodes.Single(node => node.Id != material.Id);
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == material.Id ? copy : node)],
            Connections = [.. graph.Connections.Select(edge => edge.SourceNodeId == material.Id ? edge with { SourceNodeId = copy.Id } : edge)]
        };
    }

    // The whole effect pasted into an empty document.
    private static GraphSnapshot Pasted(GraphSnapshot graph)
    {
        var editor = new GraphWorkspaceViewModel(new UndoRedoManager());
        editor.InitializeFromSnapshot(new GraphSnapshot([], []));
        editor.PasteDocument(graph, 0, 0);
        return editor.CreateSnapshot();
    }

    internal static void Run()
    {
        var failures = new List<string>();
        var parameter = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Custom0" };
        var recipe = new ProceduralRecipe { Operations = [parameter], OutputRegister = 1 };
        foreach (var (name, graph) in MaterialParameterFixtures.WithParticleValue(recipe))
            foreach (var (way, change) in new (string, Func<GraphSnapshot, GraphSnapshot>)[]
            {
                ("as made", item => item), ("material copied", Copied), ("effect copied", Pasted),
                ("effect placed", item => GroupCompilationResolver.Clone(item, Guid.NewGuid(), out _))
            })
                try { Check(change(graph), name.EndsWith("-ribbon", StringComparison.Ordinal)); }
                catch (Exception error) { failures.Add($"{name}, {way}: {error.Message}"); }
        Require(failures.Count == 0, string.Join(Environment.NewLine, failures));

        // A metaball has no single particle to read from: a copied material is refused with the same words, and one without a value draws.
        foreach (var engine in new[] { "cpu", "gpu" })
        {
            Named(SpawnableGroupPackage.Compile(Copied(MaterialParameterFixtures.RendererGraph(engine + "-metaball", MaterialParameterFixtures.Pixel(37)))));
            var graph = MaterialParameterFixtures.RendererGraph(engine + "-metaball", recipe);
            Require(Refusal(graph) is { Length: > 0 } words && words == Refusal(Copied(graph)), engine + ": a metaball refuses a particle value of a copied material as it does the first one's.");
        }
        VerifyGuard(recipe);
        Console.WriteLine("Copied materials: sprites, models and ribbons on CPU and GPU draw their particle values; a material that the package lacks stops the build.");
    }

    private static string? Refusal(GraphSnapshot graph)
    {
        try { SpawnableGroupPackage.Compile(graph); return null; }
        catch (InvalidDataException error) { return error.Message; }
    }

    // ribbon: the particles have a sprite card without a material too, which gets the plain one (PlainMaterials), white and without a particle value.
    private static void Check(GraphSnapshot graph, bool ribbon)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        var drawn = Named(package).Where(resource => (string)resource["kind"]! == "ProceduralMaterial").ToArray();
        Require(drawn.Length == (ribbon ? 2 : 1), $"{drawn.Length} materials are drawn, not {(ribbon ? 2 : 1)}");
        var values = drawn.SelectMany(material => PixelProgramCompilerTests.ParticleParams(Convert.FromBase64String((string)material["definition"]!))).Single();
        Require(values[3] == 1 && values[4] >= 8, $"the material does not read the linked value ({string.Join(" ", values)})");
    }

    // The resources that draws and programs name; each must be in the package.
    private static JsonNode[] Named(SpawnableGroupPackage package)
    {
        var render = Encoding.UTF8.GetString(package.RootRenderConfiguration);
        var resources = JsonNode.Parse(render)!["proceduralResources"]!.AsArray();
        var names = System.Text.RegularExpressions.Regex.Matches(render + Encoding.UTF8.GetString(package.RootGpuPrograms), "\"proceduralM(?:aterial|odel)\":\"([0-9a-f-]{36})\"")
            .Select(match => Guid.Parse(match.Groups[1].Value)).Distinct().ToArray();
        Require(names.Length != 0, "nothing names a material");
        return [.. names.Select(id => resources.SingleOrDefault(resource => resource!["nodeId"]!.GetValue<Guid>() == id)
            ?? throw new InvalidOperationException($"the material {id} is not in the package"))];
    }

    private static void VerifyGuard(ProceduralRecipe recipe)
    {
        foreach (var (name, graph) in MaterialParameterFixtures.WithParticleValue(recipe))
        {
            var package = SpawnableGroupPackage.Compile(graph);
            var gpu = name.StartsWith("gpu", StringComparison.Ordinal);
            PackageReferences.Require(package.RootRenderConfiguration, package.RootGpuPrograms, graph);
            var render = JsonNode.Parse(package.RootRenderConfiguration)!;
            render["proceduralResources"] = new JsonArray();
            var system = graph.Nodes.Single(node => node.ChildGraph is not null && (CpuParticleSchema.IsContainer(node.Kind) || LiberaFx.Services.Gpu.GpuParticleEditorService.IsGpu(node.Kind)));
            var named = graph with { Nodes = [.. graph.Nodes.Select(node => Renamed(node, node.Id == system.Id ? "Sparks" : null))] };
            foreach (var bytes in new[] { JsonSerializer.SerializeToUtf8Bytes(render), gpu ? [] : JsonSerializer.SerializeToUtf8Bytes(render) })
                try
                {
                    PackageReferences.Require(bytes, package.RootGpuPrograms, named);
                    throw new InvalidOperationException(name + ": a package without the material that it names was made.");
                }
                catch (InvalidDataException error) { Require(error.Message.Contains("'Sparks", StringComparison.Ordinal), $"{name}: the message does not name the node: {error.Message}"); }
        }
    }

    // The particles, and their renderer cards behind them ("Sparks card").
    private static GraphNodeSnapshot Renamed(GraphNodeSnapshot node, string? name) => name is null ? node : node with
    {
        Name = name, ChildGraph = node.ChildGraph is { } child ? child with { Nodes = [.. child.Nodes.Select(item => item with { Name = name + " card" })] } : null
    };
}
