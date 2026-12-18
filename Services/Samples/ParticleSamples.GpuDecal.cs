using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    /// <summary>
    /// #175 (#171 on the GPU): a GPU Decal Renderer. Sixteen GPU particles sit in a row on the ground and drift
    /// slowly forward; the GPU runs the decal Render Graph and the engine reads the rows back (2-3 frames late) and
    /// projects one engine decal per particle downward onto the ground.
    /// </summary>
    public const string GpuDecalSplats = "GpuDecalSplats";
    public const int GpuDecalCount = 16;

    private static LiberaFx.Models.Graph.GraphSnapshot GpuDecal()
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
        var program = GpuSamples.CreateEmitter(GpuDecalCount) with
        {
            Id = "decalSplats", InitialBurst = GpuDecalCount, SpawnRate = 0, Kernels = [spawn, update],
            Flow = GpuSamples.CreateEmitter(GpuDecalCount).Flow.Select(step => step.Kind == FlowKind.RenderSprite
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
        return root.Graph;
    }
}
