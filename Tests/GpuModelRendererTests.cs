using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// GPU Model Renderer: an engine model at each live GPU particle, drawn with engine instancing and placed
// by the renderer's GPU Render Graph. Its textures come only through its materials.
public static class GpuModelRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    // A GPU Particle whose render step is a Model step drawing the engine Cube.
    public static GraphSnapshot Sample(out GraphNodeSnapshot gpu)
    {
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var state = GpuParticleEditorService.ReadState(gpu);
        var program = state.Program;
        var flow = program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        program.Flow[program.Flow.IndexOf(flow)] = flow with { Resource = null };
        state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: GpuSpriteRenderer.Model);
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, state, gpu.Id);
        child = child with
        {
            Nodes = child.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind)
                ? node with { Parameters = [.. node.Parameters ?? [], new("assetPath", "string", JsonSerializer.SerializeToElement(DirectDrawTests.Cube))] }
                : node).ToArray()
        };
        gpu = gpu with
        {
            ChildGraph = child,
            Parameters = [.. (gpu.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]
        };
        return new([gpu], []) { AutoDestroyWhenIdle = false };
    }

    public static void Run()
    {
        var graph = Sample(out var gpu);
        var renderer = gpu.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
        Require(GraphNodeDefinition.Find(renderer.Kind)!.TypeName == GpuRenderGraph.ModelRendererName &&
            renderer.Name == "GPU Model Renderer", "The Model step has a GPU Model Renderer node.");
        Require(GraphNodeDefinition.Find(renderer.Kind)!.Card(RendererCardContext.GpuParticle)?.Name == "GPU Model Renderer",
            "The GPU Model Renderer declares its GPU particle card.");

        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
        var binding = JsonNode.Parse(payload.RootElement.GetProperty("programs")[0].GetProperty("delivery")
            .GetProperty("rendererBindings")[0].GetRawText())!;
        Require((string)binding["renderer"]! == "builtin:model" && (string)binding["model"]!["assetPath"]! == DirectDrawTests.Cube &&
            binding["renderGraph"]!["outputs"]!.AsArray().Select(output => (string)output!["id"]!).Order()
                .SequenceEqual(["color", "position", "scale", "xAxis", "yAxis", "zAxis"]),
            "The Model step packages its model and its Render Graph outputs: " + binding.ToJsonString());

        // Textures come only through materials: a Model step never references a texture.
        var state = GpuParticleEditorService.ReadState(gpu);
        var flow = state.Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        var textured = state.Program with { Flow = [.. state.Program.Flow.Select(item => item.Id == flow.Id ? item with { Resource = "billboardTexture" } : item)] };
        var bad = graph with
        {
            Nodes = [gpu with
            {
                Parameters = [.. gpu.Parameters!.Where(p => p.Id != GpuParticleEditorService.ParameterId),
                    new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state with { Program = textured }, GpuParticleEditorService.Json))]
            }]
        };
        try
        {
            SpawnableGroupPackage.Compile(bad);
            throw new InvalidOperationException("A Model step with its own texture was packaged.");
        }
        catch (Exception error) when (error is InvalidDataException or GpuValidationException) { }
        Console.WriteLine("GPU Model Renderer tests passed.");
    }
}
