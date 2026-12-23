using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    /// <summary>
    /// #175, #368: a GPU Decal Renderer. Forty GPU particles lie on the ground in rows and light up one ring after the other. The GPU runs the decal
    /// Render Graph, the engine reads the rows back (2-3 frames late) and projects one engine decal per particle downward onto the ground.
    /// </summary>
    public const string GpuDecalLights = "GpuDecalLights";
    public const int GpuDecalCount = 40;

    private static GraphSnapshot GpuDecal()
    {
        var root = new Builder();
        // Without an Engine Material a decal is a square of one colour: a floor of lights.
        var spawn = GpuDsl.Compile("""
            let column = particleId - floor(particleId / 8) * 8;
            @Position = float3((column - 3.5) * 1.05, 0, (floor(particleId / 8) - 2) * 1.05);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2(1.9, 1.9);
            @Color = float4(0, 0, 0, 0);
            """, "spawn", KernelStage.Spawn);
        // Color is linear: its squares make the lights look about as `shown` is written.
        var update = GpuDsl.Compile("""
            let away = length(@Position);
            let turn = @Age * 0.45 - away * 0.16;
            let part = turn - floor(turn);
            let light = part * part * part * saturate((1 - part) * 9);
            let shown = lerp(float4(0.05, 0.75, 1, 1), float4(1, 0.15, 0.65, 1), saturate(away * 0.22));
            @Color = shown * shown * float4(1, 1, 1, 0.08 + light * 0.92);
            """, "update", KernelStage.Update);
        var program = GpuSamples.CreateEmitter(GpuDecalCount) with
        {
            Id = "decalLights", InitialBurst = GpuDecalCount, SpawnRate = 0, Kernels = [spawn, update],
            Flow = GpuSamples.CreateEmitter(GpuDecalCount).Flow.Select(step => step.Kind == FlowKind.RenderSprite
                ? step with { Resource = null } : step).ToList()
        };
        var render = program.Flow.Single(step => step.Kind == FlowKind.RenderSprite);
        var state = new GpuEditorState
        {
            Program = program,
            RendererSettings = new() { [render.Id] = new(Renderer: GpuSpriteRenderer.Decal) }
        };
        var id = root.Add("GpuParticle", "Lights on the floor", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        // With its cards, so that they are arranged with the graph.
        var graph = ParticleEmission.Migrate(root.Graph);
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == id ? node with { ChildGraph = GpuRenderGraph.Synchronize(node.ChildGraph, state, id) } : node)] };
    }
}
