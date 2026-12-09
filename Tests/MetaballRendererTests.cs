using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// CPU & GPU Metaball Renderer: fused 3D Marching Cubes surface with Render Graph outputs
// (position, radius, weight, color) and material support.
public static class MetaballRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static GraphSnapshot CpuSample(out GraphNodeSnapshot system)
    {
        var particleDef = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticle");
        var metaballDef = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleMetaballRenderer");
        var spawnDef = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleSpawn");
        var updateDef = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleUpdate");

        var spawn = new GraphNodeSnapshot(Guid.NewGuid(), spawnDef.Kind, spawnDef.Name, 80, 80, spawnDef.PortType, spawnDef.PortCategory, ChildGraph: new([], []));
        var update = new GraphNodeSnapshot(Guid.NewGuid(), updateDef.Kind, updateDef.Name, 80, 220, updateDef.PortType, updateDef.PortCategory, ChildGraph: new([], []));
        var draw = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), metaballDef.Kind,
            metaballDef.Card(RendererCardContext.CpuParticle)!.Name, 400, 140, metaballDef.PortType, metaballDef.PortCategory));
        system = new GraphNodeSnapshot(Guid.NewGuid(), particleDef.Kind, particleDef.Name, 80, 80,
            particleDef.PortType, particleDef.PortCategory, ChildGraph: new([spawn, update, draw], []));
        return new([system], []) { AutoDestroyWhenIdle = false };
    }

    public static GraphSnapshot GpuSample(out GraphNodeSnapshot gpu)
    {
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var state = GpuParticleEditorService.ReadState(gpu);
        var program = state.Program;
        var flow = program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        program.Flow[program.Flow.IndexOf(flow)] = flow with { Resource = null };
        state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: GpuSpriteRenderer.Metaball);
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, state, gpu.Id);
        gpu = gpu with
        {
            ChildGraph = child,
            Parameters = [.. (gpu.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]
        };
        return new([gpu], []) { AutoDestroyWhenIdle = false };
    }

    public static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "cpu-metaball.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(CpuSample(out _))));
        File.WriteAllBytes(Path.Combine(directory, "gpu-metaball.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(GpuSample(out _))));
    }

    public static void Run()
    {
        // 1. CPU Metaball Renderer
        var cpuGraph = CpuSample(out var system);
        var cpuDef = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleMetaballRenderer");
        Require(cpuDef.Card(RendererCardContext.CpuParticle)?.Name == "CPU Metaball Renderer",
            "CPU Metaball Renderer declares its cpuParticle card.");
        Require(cpuDef.Card(RendererCardContext.DirectDraw)?.Name == "Direct Metaball Renderer",
            "CPU Metaball Renderer declares its directDraw card.");

        var cpuPkg = SpawnableGroupPackage.Compile(cpuGraph);
        using var cpuScene = JsonDocument.Parse(cpuPkg.RootRenderConfiguration);
        var cpuDraw = cpuScene.RootElement.GetProperty("cpuParticles")[0];
        Require(cpuDraw.GetProperty("kind").GetString() == "metaball" &&
            cpuDraw.GetProperty("isoLevel").GetDouble() > 0 &&
            cpuDraw.GetProperty("voxelSize").GetDouble() > 0 &&
            cpuDraw.GetProperty("maxGridResolution").GetInt32() == 48,
            "CPU Metaball Renderer compiles to a 'metaball' draw descriptor.");

        // 2. GPU Metaball Renderer
        var gpuGraph = GpuSample(out var gpu);
        var renderer = gpu.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
        Require(GraphNodeDefinition.Find(renderer.Kind)!.TypeName == GpuRenderGraph.MetaballRendererName &&
            renderer.Name == "GPU Metaball Renderer", "The Metaball step has a GPU Metaball Renderer node.");

        var gpuPkg = SpawnableGroupPackage.Compile(gpuGraph);
        using var payload = JsonDocument.Parse(gpuPkg.RootGpuPrograms);
        var binding = JsonNode.Parse(payload.RootElement.GetProperty("programs")[0].GetProperty("delivery")
            .GetProperty("rendererBindings")[0].GetRawText())!;
        Require((string)binding["renderer"]! == "builtin:metaball" &&
            (double)binding["metaball"]!["isoLevel"]! > 0 &&
            (double)binding["metaball"]!["voxelSize"]! > 0 &&
            (int)binding["metaball"]!["maxGridResolution"]! == 48 &&
            binding["renderGraph"]!["outputs"]!.AsArray().Select(output => (string)output!["id"]!).Order()
                .SequenceEqual(["color", "position", "radius", "weight"]),
            "GPU Metaball Renderer packages its metaball settings and Render Graph outputs: " + binding.ToJsonString());
    }
}
