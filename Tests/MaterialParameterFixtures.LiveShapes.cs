using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #380 an Engine Material on a Procedural Model that changes while it plays.
//   shape-live-{cpu,direct,gpu}.lfxp   LIBERA FX's own box of one metre with its pivot at the base. In the first second it grows upward to three
//                                      metres (the scale of a Transform is wired), and the material's Color goes from red to green
//                                      (wired too). The material's texture Albedo is TexturePath, which the checks give in blue; a
//                                      material without it shows black.
// The material shows Color + Albedo. So after the first second every pixel is (0, 1, 1), no box is less than three metres high, and
// the lowest stands on its place: at the effect for the Direct Draw, one metre a second over it for a particle. The first mesh shows
// a low box, the first pivot a box that is a metre too low, and a material without its inputs red.
internal static partial class MaterialParameterFixtures
{
    public const string TexturePath = "/Game/LiberaTests/T_Blue";
    private static readonly string[] LiveShapes = ["cpu", "direct", "gpu"];
    private const int Box = 15, PivotAtBase = 1, Transform = 8, ScaleY = 7;

    private static void WriteLiveShapes(string directory)
    {
        foreach (var renderer in LiveShapes)
            File.WriteAllBytes(Path.Combine(directory, $"shape-live-{renderer}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(LiveShapeGraph(renderer))));
    }

    private static GraphSnapshot LiveShapeGraph(string renderer)
    {
        var schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "M_Parameters",
        [
            new EngineMaterialParameter("Color", "vector", JsonSerializer.SerializeToElement(new[] { 1d, 0, 0, 1 })),
            new EngineMaterialParameter("Albedo", "texture", JsonSerializer.SerializeToElement(TexturePath))
        ])]);
        var material = Node("EngineMaterial", Parameter("materialSchema", "string", schema));
        var grow = new ProceduralModifier { Kind = Transform, Exposed = 1u << ScaleY, Values = [0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0] };
        var shape = ProceduralGraph.WithRecipe(Node("ProceduralModel"), new ProceduralRecipe { Shape = Box, PivotMode = PivotAtBase, Modifiers = [grow] });
        var stage = ProceduralResourceSchema.ReadEffective(shape).Modifiers.Single().Id;
        var time = Node("Time");
        var second = Node("Saturate");
        var twice = Node("Multiply", Parameter("b", "float", 2d));
        var height = Node("Add", Parameter("b", "float", 1d));
        var red = Node("Subtract", Parameter("a", "float", 1d));
        var color = Node("ComposeVector4", Parameter("b", "float", 0d), Parameter("a", "float", 1d));
        return ShapeGraph(renderer + "-shape", "", 0, material, shape, new GraphSnapshot([time, second, twice, height, red, color],
        [
            new(time.Id, second.Id, "a"), new(second.Id, twice.Id, "a", "value"), new(twice.Id, height.Id, "a"),
            new(height.Id, shape.Id, ProceduralResourceSchema.ScalarPort(stage, ScaleY)),
            new(second.Id, red.Id, "b", "value"), new(red.Id, color.Id, "r"), new(second.Id, color.Id, "g", "value"),
            new(color.Id, material.Id, RenderNodeSchema.Describe(schema).Single(item => item.Name == "Color").Id, "value")
        ]));
    }

    private static void LiveShapeEntries()
    {
        foreach (var renderer in LiveShapes)
        {
            var package = SpawnableGroupPackage.Compile(LiveShapeGraph(renderer));
            var render = JsonDocument.Parse(Encoding.UTF8.GetString(package.RootRenderConfiguration)).RootElement;
            var entry = renderer == "gpu"
                ? JsonDocument.Parse(package.RootGpuPrograms).RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].GetProperty("model")
                : render.GetProperty("cpuParticles")[0];
            var texture = entry.GetProperty("textures").EnumerateArray().Single();
            Require(texture.GetProperty("name").GetString() == "Albedo" && texture.GetProperty("path").GetString() == TexturePath, renderer + ": the material's texture");
            var input = entry.GetProperty("inputs").EnumerateArray().Single(item => item.TryGetProperty("materialParameter", out var parameter) &&
                parameter.ValueKind == JsonValueKind.Object && parameter.GetProperty("name").GetString() == "Color");
            Require(input.GetProperty("sourceNodeId").ValueKind == JsonValueKind.String, renderer + ": the material's Color is wired");
            var model = render.GetProperty("proceduralResources").EnumerateArray().Single(item => item.GetProperty("kind").GetString() == "ProceduralModel");
            Require(model.GetProperty("inputs").EnumerateArray().Any(item => item.GetProperty("sourceNodeId").ValueKind == JsonValueKind.String), renderer + ": the box's height is wired");
        }
    }
}
