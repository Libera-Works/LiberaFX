using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #122: a model renderer's Material pin input driven by a graph value must reach every engine as a sourced
// input, so the renderer updates the material parameter every frame. The fixture's GPU Model Renderer draws
// the Cube with an Engine Material (builtin:unlit-color) whose Color is (frac(Time), 0.25, 0.5, 1).
public static class DrivenModelMaterialTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static GraphSnapshot GpuSample(out Guid colorSource)
    {
        var graph = GpuModelRendererTests.Sample(out var gpu);
        GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == name);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 300, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        static NodeParameterSnapshot Value<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
        var schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "builtin:unlit-color", "Unlit color",
            [new EngineMaterialParameter("Color", "vector", JsonSerializer.SerializeToElement(new[] { 1d, 1, 1, 1 }))])]);
        var material = Node("EngineMaterial", Value("materialSchema", "string", schema));
        var colorInput = RenderNodeSchema.Describe(schema).Single().Id;
        var time = Node("Time");
        var fraction = Node("Fraction");
        var compose = Node("ComposeVector4", Value("g", "float", 0.25), Value("b", "float", 0.5), Value("a", "float", 1.0));
        colorSource = compose.Id;
        return graph with
        {
            Nodes = [.. graph.Nodes, material, time, fraction, compose],
            Connections = [.. graph.Connections,
                new(time.Id, fraction.Id, "a"),
                new(fraction.Id, compose.Id, "r", "value"),
                new(compose.Id, material.Id, colorInput, "value"),
                new(material.Id, gpu.Id, GpuRenderGraph.RendererPin(gpu).Pin, "value")]
        };
    }

    public static void Run()
    {
        var graph = GpuSample(out var source);
        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
        var binding = JsonNode.Parse(payload.RootElement.GetProperty("programs")[0].GetProperty("delivery")
            .GetProperty("rendererBindings")[0].GetRawText())!;
        var model = binding["model"]!;
        Require((string)model["materials"]![0]!["path"]! == "builtin:unlit-color",
            "The GPU model's Material pin replaces the model's material slots: " + model.ToJsonString());
        var color = model["inputs"]!.AsArray().SingleOrDefault(input => (string?)input?["materialParameter"]?["name"] == "Color");
        Require(color is not null && (Guid)color["sourceNodeId"]! == source && (int)color["width"]! == 4 &&
            (string)color["materialParameter"]!["kind"]! == "vector",
            "The GPU model's driven Material pin input reaches the engines with its graph source: " + model.ToJsonString());
    }

    public static void WriteFixture(string path) =>
        File.WriteAllBytes(path, SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(GpuSample(out _))));
}
