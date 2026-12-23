using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using static LiberaFx.Services.Samples.ParticleSamples;

internal static class GpuDecalRowFixture
{
    /// <summary>
    /// #175 (#171 on the GPU): sixteen GPU particles in a row on the ground, 0.5 m apart, that drift along +Z. The engine checks of the GPU Decal
    /// Renderer measure their boxes (gpu-decal.lfxp). It was the sample GpuDecalSplats before #368.
    /// </summary>
    public const int Count = 16;

    public static LiberaFx.Models.Graph.GraphSnapshot Create()
    {
        var root = new Builder();
        var spawn = GpuDsl.Compile("""
            @Position = float3(particleId * 0.5 - 3.75, 0, 0);
            @Velocity = float3(0, 0, 0.1);
            @Lifetime = 1000;
            @Size = float2(2, 2);
            @Color = float4(0.2, 0.05, 0.02, 0.8);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Position += @Velocity * dt;
            """, "update", KernelStage.Update);
        var program = GpuSamples.CreateEmitter(Count) with
        {
            Id = "decalSplats", InitialBurst = Count, SpawnRate = 0, Kernels = [spawn, update],
            Flow = GpuSamples.CreateEmitter(Count).Flow.Select(step => step.Kind == FlowKind.RenderSprite
                ? step with { Resource = null } : step).ToList()
        };
        var render = program.Flow.Single(step => step.Kind == FlowKind.RenderSprite);
        var state = new GpuEditorState
        {
            Program = program,
            RendererSettings = new() { [render.Id] = new(Renderer: GpuSpriteRenderer.Decal) }
        };
        root.Add("GpuParticle", "Scorch marks under GPU particles", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        return Place(root.Graph, "GpuDecalLights");
    }
}
