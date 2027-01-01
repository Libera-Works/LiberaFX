using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// GPU twins of CPU samples that #368 took out of the list; they are test graphs now.
internal static class TwinFixtures
{
    /// <summary>The GPU twin of CpuGlowTrails (#149): six heads with a Trail of 2.5 m each, drawn by a GPU Ribbon Renderer.</summary>
    internal static GraphSnapshot GpuGlowTrails()
    {
        var root = new Builder();
        var gpuHeads = GlowGpuParticle(root, "Glow heads", capacity: 16, rate: 0, burst: 6, """
            @Position = float3(0, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000000;
            @Size = float2(0.09, 0.09);
            @Color = float4(3, 2.4, 1.2, 1);
            @Number = particleId;
            """, """
            let a = time * 1.7 + @Number * 1.0472;
            let r = 1.6 + 0.4 * sin(a * 3);
            @Position = float3(cos(a) * r, 1 + 0.6 * sin(a * 2 + @Number), sin(a) * r);
            """, new LiberaFx.Converter.Gpu.AttributeDeclaration("Number", LiberaFx.Converter.Gpu.GpuType.Float));
        var gpuSparks = GlowGpuParticle(root, "Sparks", capacity: 1024, rate: 120, burst: 0, """
            let k = floor(random(@Seed + 3u) * 6);
            let a = time * 1.7 + k * 1.0472;
            let r = 1.6 + 0.4 * sin(a * 3);
            @Position = float3(cos(a) * r, 1 + 0.6 * sin(a * 2 + k), sin(a) * r);
            @Velocity = float3(random(@Seed + 5u) - 0.5, random(@Seed + 6u) - 0.2, random(@Seed + 7u) - 0.5) * 1.5;
            @Lifetime = 0.35 + random(@Seed + 8u) * 0.35;
            @Size = float2(0.03, 0.03);
            @Color = float4(2.5, 1.6, 0.6, 1);
            """, """
            @Velocity += float3(0, -2, 0) * dt;
            @Position += @Velocity * dt;
            @Color.a = clamp(1 - @Age / @Lifetime, 0, 1);
            """);
        var glow = root.AddProcedural("ProceduralMaterial", "Plain glow material", PlainGlowMaterial);
        root.WireGpu(glow, gpuSparks);
        root.WireGpu(glow, gpuHeads);
        return Place(WithTrailMaterial(WithGlowTrail(root.Graph, gpuHeads, RibbonRendererSchema.GpuKindName), gpuHeads, glow) with { AutoDestroyWhenIdle = false }, "GpuGlowTrails");
    }

    /// <summary>The GPU twin of CameraDustAhead (#128): Update moves the motes by the anchor's change (Delta Matrix) on a camera cut.</summary>
    internal static GraphSnapshot GpuCameraDustAhead()
    {
        var root = new Builder();
        var camera = root.Add("CurrentCamera", "Current Camera");
        var jump = root.Add(OwnerDiscontinuityLowering.Kind, "Owner Discontinuity");
        var anchor = root.Add(CameraFollowLowering.AnchorKind, "Follow the camera (position and yaw, 6 m ahead)",
            ("rotation", "enum:b17b0000-0000-4000-8000-000000000e10", CameraFollowLowering.FollowYaw),
            ("offset", "vector3", new double[] { 0, 0.5, 6 }));
        root.Wire(camera, anchor, "camera", "matrix");
        var dust = WeatherGpuParticle(root, "Dust", capacity: 2048, rate: 120, initialBurst: 300,
            boxHalf: [6, 1.5, 6], velocity: [1.5, 0.15, 0], life: (3, 5), size: 0.04, color: [0.9, 0.8, 0.6, 0.7],
            update: """
                @Position += @Velocity * dt;
                // On a jump, particles older than this step move with the anchor's change (the Delta Matrix input).
                let older = select(greaterthan(@Age, dt), 1.0, 0.0);
                let moved = transformPoint(discontinuityDeltaMatrix, @Position);
                @Position = lerp(@Position, moved, discontinuity * older);
                let n = @Age / max(@Lifetime, 0.000001);
                @Color.a = 0.7 * saturate(min(n, 1 - n) * 8);
                """);
        root.Wire(anchor, dust, "emitterMatrix", "matrix");
        // The anchor's change across the jump: the same Camera Anchor of the new and of the previous matrix.
        var anchorBefore = root.Add(CameraFollowLowering.AnchorKind, "Anchor before the jump",
            ("rotation", "enum:b17b0000-0000-4000-8000-000000000e10", CameraFollowLowering.FollowYaw),
            ("offset", "vector3", new double[] { 0, 0.5, 6 }));
        root.Wire(jump, anchorBefore, "camera", "previous");
        var anchorAfter = root.Add(CameraFollowLowering.AnchorKind, "Anchor after the jump",
            ("rotation", "enum:b17b0000-0000-4000-8000-000000000e10", CameraFollowLowering.FollowYaw),
            ("offset", "vector3", new double[] { 0, 0.5, 6 }));
        root.Wire(jump, anchorAfter, "camera", "next");
        var inverse = root.Add("MatrixInverse", "Inverse of the anchor before");
        root.Wire(anchorBefore, inverse, "matrix", "matrix");
        var delta = root.Add("MatrixMultiply", "Anchor change");
        root.Wire(anchorAfter, delta, "parent", "matrix");
        root.Wire(inverse, delta, "local", "value");
        root.Wire(delta, dust, GpuDiscontinuityLowering.DeltaPort, "value");
        return Place(root.Graph with { AutoDestroyWhenIdle = false }, "GpuCameraDustAhead");
    }

    // A GPU Particle spawning uniformly in the emitter's box with a constant velocity and a random life, an Emission
    // stage (rate + initial burst) and the default sprite renderer.
    private static Guid WeatherGpuParticle(Builder root, string name, uint capacity, double rate,
        double initialBurst, double[] boxHalf, double[] velocity, (double Min, double Max) life, double size, double[] color,
        string update)
    {
        var program = GpuSamples.CreateEmitter(capacity);
        var spawn = GpuDsl.Compile($$"""
            @Position = float3(0, 0, 0);
            @Velocity = float3({{velocity[0]}}, {{velocity[1]}}, {{velocity[2]}});
            @Lifetime = {{life.Min}} + random(@Seed + 7u) * {{life.Max - life.Min}};
            @Size = float2({{size}}, {{size}});
            @Color = float4({{color[0]}}, {{color[1]}}, {{color[2]}}, 0);
            """, "spawn", KernelStage.Spawn);
        var updateKernel = GpuDsl.Compile(update, "update", KernelStage.Update);
        program = program with
        {
            Id = "weather" + name, TransformEmitterShape = true, Kernels = [spawn, updateKernel],
            Flow = program.Flow.Select(flow => flow.Kind == FlowKind.Spawn
                ? flow with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Box, HalfExtents = [.. boxHalf] } } : flow).ToList()
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, initialBurst);
        var child = new GraphSnapshot([emission], []);
        state = GpuParticleEditorService.WithEmissionDefaults(state, child);
        return root.AddChild("GpuParticle", name, child,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
    }
}
