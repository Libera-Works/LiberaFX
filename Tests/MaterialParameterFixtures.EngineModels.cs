using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #380 a Procedural Material on an Engine Model.
//   engine-{cpu,direct}-uv.lfxp       the material shows (U, V, 0.5) and is opaque, on the model EngineModelPath: a square of one metre
//                                     that stands, its left half on slot 0 and its right half on slot 1. The engine checks make it, with black vertex
//                                     colours, U from its left to its right edge and the image's first row at its top.
//   engine-cpu-values.lfxp            the material of values-cpu-model on that model
// Every engine must show the same picture: both halves, U = 0 at the left, V = 0 at the top, and nothing of the vertex colours.
// The model has materials of its own, which the package must not name: the Procedural Material is on every slot.
internal static partial class MaterialParameterFixtures
{
    public const string EngineModelPath = "/Game/LiberaTests/SM_TwoSlots";
    private static readonly string[] EngineModels = ["cpu-uv", "direct-uv", "cpu-values"];

    private static void WriteEngineModels(string directory)
    {
        foreach (var name in EngineModels)
            File.WriteAllBytes(Path.Combine(directory, $"engine-{name}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(EngineModelGraph(name))));
    }

    private static GraphNodeSnapshot TwoSlots() => Node("EngineModel", Parameter("assetPath", "string", EngineModelPath),
        Parameter("materialSchema", "string", RenderNodeSchema.EncodeMaterials(
            [new EngineMaterial(0, "/Game/LiberaTests/M_Own", "Own", []), new EngineMaterial(1, "/Game/LiberaTests/M_Own", "Own", [])])));

    private static GraphSnapshot EngineModelGraph(string name)
    {
        if (name.EndsWith("uv", StringComparison.Ordinal))
            return ShapeGraph(name[..^3] + "-shape", "", 0, ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), ShownUv()), TwoSlots(), white: true);
        var graph = ValuesGraph(name[..^7] + "-model");
        return graph with { Nodes = graph.Nodes.Select(node => node.Kind == Definition("ProceduralModel").Kind ? TwoSlots() with { Id = node.Id } : node).ToArray() };
    }

    private static ProceduralRecipe ShownUv()
    {
        var v = ProceduralResourceSchema.CreatePixel(28, 1);
        v.Values[0] = 1;
        var half = ProceduralResourceSchema.CreatePixel(1, 0);
        new[] { 0.5f, 0.5f, 0.5f, 0.5f }.CopyTo(half.Values, 0);
        var one = ProceduralResourceSchema.CreatePixel(1, 0);
        new[] { 1f, 1f, 1f, 1f }.CopyTo(one.Values, 0);
        var shown = ProceduralResourceSchema.CreatePixel(42, 2);
        shown.Values[0] = 4;
        shown.Values[1] = 5;
        return new ProceduralRecipe
        {
            Operations = [ProceduralResourceSchema.CreatePixel(0, 0), ProceduralResourceSchema.CreatePixel(28, 1), v, half, one, shown with { InputB = 3 }],
            OutputRegister = 6, Blend = "opaque"
        };
    }

    private static void EngineModelEntries()
    {
        foreach (var name in EngineModels)
        {
            var entry = JsonDocument.Parse(Encoding.UTF8.GetString(SpawnableGroupPackage.Compile(EngineModelGraph(name)).RootRenderConfiguration))
                .RootElement.GetProperty("cpuParticles")[0];
            bool Has(string id) => entry.TryGetProperty(id, out var value) && value.ValueKind == JsonValueKind.String;
            Require(Has("proceduralMaterial") && !Has("proceduralModel"), name + ": the Procedural Material on the engine's model");
            var model = entry.GetProperty("model");
            Require(model.GetProperty("assetPath").GetString() == EngineModelPath, name + ": the engine's model");
            Require(new[] { "materials", "textures" }.All(id => model.GetProperty(id).GetArrayLength() == 0), name + ": no material of the model's own");
            var passes = entry.TryGetProperty("materialParameters", out var list) && list.ValueKind == JsonValueKind.Array && list.GetArrayLength() > 0;
            Require(passes == name.EndsWith("values", StringComparison.Ordinal), name + ": the particle's values are passed when the material reads them");
        }
    }
}
