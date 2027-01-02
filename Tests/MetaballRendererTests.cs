using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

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
        foreach (var (sample, file) in new[] { ("CpuMetaball", "cpu-metaball"), ("GpuMetaball", "gpu-metaball"), ("DirectMetaball", "direct-metaball") })
        {
            File.WriteAllBytes(Path.Combine(directory, sample + ".lfxproj"), TestGraphs.Bytes(BundledSamples.Open(sample)));
            File.WriteAllBytes(Path.Combine(directory, file + ".lfxp"), EffectBinary.Compile(BundledSamples.Open(sample)));
        }
        File.WriteAllBytes(Path.Combine(directory, "shared-metaball.lfxp"), EffectBinary.Compile(SharedSample()));
        File.WriteAllBytes(Path.Combine(directory, "gpu-metaball-engine.lfxp"), EffectBinary.Compile(GpuEngineMaterialSample()));
        MetaballShapeTests.WriteFixtures(directory);
    }

    // #499: two CPU Metaball Renderers with the same values on one system: an engine builds and sends one surface for both.
    public static GraphSnapshot SharedSample()
    {
        var graph = BundledSamples.Open("CpuMetaball");
        var system = graph.Nodes.Single(node => node.ChildGraph?.Nodes.Any(IsRenderer) == true);
        var second = GroupCompilationResolver.Clone(new([system.ChildGraph!.Nodes.Single(IsRenderer)], []), Guid.NewGuid(), out _).Nodes[0];
        var child = system.ChildGraph with { Nodes = [.. system.ChildGraph.Nodes, second with { X = second.X + 320 }] };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == system.Id ? node with { ChildGraph = child } : node)] };

        static bool IsRenderer(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.TypeName == "CpuParticleMetaballRenderer";
    }

    /// <summary>The material path the engine smokes bind for <see cref="GpuEngineMaterialSample"/>.</summary>
    public const string GpuEngineMaterialPath = "/Game/LiberaTests/M_MetaballSurface";

    // The GpuMetaball sample with an Engine Material on the GPU Particle's Material pin.
    public static GraphSnapshot GpuEngineMaterialSample()
    {
        var graph = BundledSamples.Open("GpuMetaball");
        var gpu = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "EngineMaterial");
        var material = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, gpu.X - 320, gpu.Y + 200,
            definition.PortType, definition.PortCategory, Parameters:
            [new("materialSchema", "string", JsonSerializer.SerializeToElement(
                RenderNodeSchema.EncodeMaterials([new(0, GpuEngineMaterialPath, "M_MetaballSurface", [])])))]);
        var synchronized = gpu with { ChildGraph = GraphBuilder.WithRendererInputs(gpu.ChildGraph!) };
        var pin = RendererInputs.OuterPin(synchronized.ChildGraph, synchronized.ChildGraph!.Nodes.Single(node => node.Name == "GPU Metaball Renderer").Id, RendererInputs.MaterialPort)!;
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == gpu.Id ? synchronized : node), material],
            Connections = [.. graph.Connections.Where(edge => !(edge.TargetNodeId == gpu.Id && edge.TargetPortId == pin)),
                new(material.Id, gpu.Id, pin, "value")]
        };
    }

    public static void Run()
    {
        MetaballShapeTests.Run();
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

        Require((string)binding["material"]! == SpriteMaterial.Procedural && binding["proceduralMaterial"] is not null &&
            cpuDraw.TryGetProperty("proceduralMaterial", out _), "A metaball without a material gets the plain Procedural Material.");

        // The style that the MCP tool puts into a graph draws its droplets too.
        using var styled = JsonDocument.Parse(SpawnableGroupPackage.Compile(BundledSamples.Open("GpuMetaball")).RootGpuPrograms);
        Require(styled.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].GetProperty("renderer").GetString() == "builtin:metaball",
            "The style GpuMetaball has its GPU Metaball Renderer.");

        // 2b. An Engine Material on the GPU Metaball Renderer packages as the engine material (Godot draws it
        // when its shader includes libera_metaball.gdshaderinc; engine-differences.md).
        var enginePkg = SpawnableGroupPackage.Compile(GpuEngineMaterialSample());
        using var enginePayload = JsonDocument.Parse(enginePkg.RootGpuPrograms);
        var engineBinding = enginePayload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0];
        Require(engineBinding.GetProperty("renderer").GetString() == "builtin:metaball" &&
            engineBinding.GetProperty("material").GetString() == SpriteMaterial.Engine &&
            engineBinding.GetProperty("materials").GetRawText().Contains(GpuEngineMaterialPath, StringComparison.Ordinal),
            "GPU Metaball Renderer packages its Engine Material: " + engineBinding.GetRawText());

        // 3. Particle material links: a fused surface has no single particle to read, so both renderers
        // reject them with a diagnostic instead of dropping them.
        var link = new ParticleMaterialBinding(Guid.NewGuid(), "Age");
        var cpuDrawNode = system.ChildGraph!.Nodes.Single(node => node.Kind == cpuDef.Kind);
        var linkedDraw = cpuDrawNode with
        {
            Parameters = [.. (cpuDrawNode.Parameters ?? []).Where(p => p.Id != ParticleMaterialBindings.ParameterId),
                new(ParticleMaterialBindings.ParameterId, "Particle material links", ParticleMaterialBindings.Write(cpuDrawNode.Parameters, [link]))]
        };
        var linkedSystem = system with
        {
            ChildGraph = system.ChildGraph with
            {
                Nodes = [.. system.ChildGraph.Nodes.Select(node => node.Id == linkedDraw.Id ? linkedDraw : node)]
            }
        };
        RequireMetaballLinksRejected(() => SpawnableGroupPackage.Compile(new GraphSnapshot([linkedSystem], []) { AutoDestroyWhenIdle = false }),
            "CPU Metaball Renderer");
        var flowId = GpuParticleEditorService.ReadState(gpu).Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite).Id;
        var linkedGpu = ParticleMaterialBindingTests.WithGpuLinks(gpu, [link], flowId);
        RequireMetaballLinksRejected(() => SpawnableGroupPackage.Compile(new GraphSnapshot([linkedGpu], []) { AutoDestroyWhenIdle = false }),
            "GPU Metaball Renderer");
    }

    private static void RequireMetaballLinksRejected(Action compile, string renderer)
    {
        try
        {
            compile();
        }
        catch (Exception error) when (error.ToString().Contains(CpuParticleCompilation.MetaballMaterialLinksUnsupported, StringComparison.Ordinal))
        {
            return;
        }
        throw new InvalidOperationException($"{renderer} must reject particle material links with a diagnostic.");
    }
}
