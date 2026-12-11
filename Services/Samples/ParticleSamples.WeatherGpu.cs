using System.Text.Json;
using LiberaGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #128 GPU twins of CameraSnowFollow and CameraDustAhead (docs/design/camera-views.md "Owner discontinuity"): the same
// Camera Anchor emission and the same reaction to an Owner Discontinuity, with the reaction inside the GPU Update
// program. The GPU Particle's discontinuity inputs carry the Effect Graph values to the GPU every frame:
//   GpuCameraSnowFollow  Happened = the far-jump gate (jump further than 5 m); Update zeroes Lifetime, the
//                        Emission's external Burst prefills the new place.
//   GpuCameraDustAhead   Delta Matrix = the anchor's change (Camera Anchor of the new matrix x the inverse of the
//                        anchor of the previous one), the CPU twin's Emitter Delta Matrix on a camera cut; Update moves
//                        the motes by it.
// Particles born this step are spared as on the CPU: Update ages a particle by dt before its program runs, so a
// newborn one has Age == dt (older ones have more).
public static partial class ParticleSamples
{
    public const string GpuCameraSnowFollow = "GpuCameraSnowFollow";
    public const string GpuCameraDustAhead = "GpuCameraDustAhead";

    private static GraphSnapshot WeatherGpu(string name)
    {
        var root = new Builder();
        var camera = root.Add("CurrentCamera", "Current Camera");
        var jump = root.Add(OwnerDiscontinuityLowering.Kind, "Owner Discontinuity");
        if (name == GpuCameraSnowFollow)
        {
            var anchor = root.Add(CameraFollowLowering.AnchorKind, "Follow the camera (position)",
                ("offset", "vector3", new double[] { 0, 2, 0 }));
            root.Wire(camera, anchor, "camera", "matrix");
            var (snow, burst) = WeatherGpuParticle(root, "Snow", capacity: 4096, rate: 150, initialBurst: 1200,
                boxHalf: [15, 6, 15], velocity: [0.2, -0.8, 0], life: (6, 12), halfSize: 0.03, color: [1, 1, 1, 0.9],
                update: """
                    @Position += @Velocity * dt;
                    // A far jump (the discontinuity input is the far-jump gate) kills every particle older than this step.
                    let older = select(greaterthan(@Age, dt), 1.0, 0.0);
                    @Lifetime = lerp(@Lifetime, 0.0, discontinuity * older);
                    let n = @Age / max(@Lifetime, 0.000001);
                    @Color.a = 0.9 * saturate(min(n, 1 - n) * 8);
                    """, burst: SnowPrefill);
            root.Wire(anchor, snow, "emitterMatrix", "matrix");
            var far = root.Add("Step", "Further than 5 m?", ("b", "float", SnowFarJump));
            root.Wire(jump, far, "a", "distance");
            var farJump = root.Add("Multiply", "Far jump this frame");
            root.Wire(jump, farJump, "a", "active");
            root.Wire(far, farJump, "b", "value");
            var signal = root.Add("Compare", "On a far jump", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5),
                ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
            root.Wire(farJump, signal, "a");
            root.Wire(root.Add("Float", "Half", ("value", "float", 0.5)), signal, "b");
            root.Wire(farJump, snow, GpuDiscontinuityLowering.HappenedPort);
            root.Wire(signal, snow, burst!, "event");
            root.Comment("GPU Camera Snow Follow · the GPU twin of Camera Snow Follow\n" +
                "Camera Anchor (Follow: Position) keeps the 30 × 12 × 30 m emitter box around the camera. The far-jump gate " +
                "(Owner Discontinuity: Happened × Distance over 5 m) goes into the GPU Particle's Discontinuity: Happened " +
                "input; the GPU Update reads it as 'discontinuity' and zeroes Lifetime (older particles only), and the " +
                "Emission's Burst prefills 1,200 flakes at the new place.\n" +
                "CPU 版と同じ雪を GPU パーティクルで。遠くへの跳びの判定を GPU Particle の不連続の入力に渡し、Update で寿命を 0 にします。");
        }
        else
        {
            var anchor = root.Add(CameraFollowLowering.AnchorKind, "Follow the camera (position and yaw, 6 m ahead)",
                ("rotation", "enum:b17b0000-0000-4000-8000-000000000e10", CameraFollowLowering.FollowYaw),
                ("offset", "vector3", new double[] { 0, 0.5, 6 }));
            root.Wire(camera, anchor, "camera", "matrix");
            var (dust, _) = WeatherGpuParticle(root, "Dust", capacity: 2048, rate: 120, initialBurst: 300,
                boxHalf: [6, 1.5, 6], velocity: [1.5, 0.15, 0], life: (3, 5), halfSize: 0.02, color: [0.9, 0.8, 0.6, 0.7],
                update: """
                    @Position += @Velocity * dt;
                    // On a jump, particles older than this step move with the anchor's change (the Delta Matrix input).
                    let older = select(greaterthan(@Age, dt), 1.0, 0.0);
                    let p = float4(@Position.x, @Position.y, @Position.z, 1);
                    let moved = float3(dot(discontinuityDeltaRow0, p), dot(discontinuityDeltaRow1, p), dot(discontinuityDeltaRow2, p));
                    @Position = lerp(@Position, moved, discontinuity * older);
                    let n = @Age / max(@Lifetime, 0.000001);
                    @Color.a = 0.7 * saturate(min(n, 1 - n) * 8);
                    """, burst: null);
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
            root.Comment("GPU Camera Dust Ahead · the GPU twin of Camera Dust Ahead\n" +
                "Camera Anchor (Follow: Position and yaw, 6 m ahead). Happened (Owner Discontinuity, wired automatically) and " +
                "the anchor's change (the anchor of the new matrix × the inverse of the anchor of the previous one) go to the " +
                "GPU Particle's discontinuity inputs; the GPU Update moves the motes by it, so the view keeps them.\n" +
                "CPU 版と同じ塵を GPU パーティクルで。跳ぶ前後のアンカーの差を GPU に渡し、Update で置き直します。");
        }
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // A GPU Particle spawning uniformly in the emitter's box with a constant velocity and a random life, an Emission
    // stage (rate + initial burst, plus an external Burst when burst is set) and the default sprite renderer.
    private static (Guid Node, string? Burst) WeatherGpuParticle(Builder root, string name, uint capacity, double rate,
        double initialBurst, double[] boxHalf, double[] velocity, (double Min, double Max) life, double halfSize, double[] color,
        string update, double? burst)
    {
        var program = GpuSamples.CreateEmitter(capacity);
        var spawn = GpuDsl.Compile($$"""
            @Position = float3(0, 0, 0);
            @Velocity = float3({{velocity[0]}}, {{velocity[1]}}, {{velocity[2]}});
            @Lifetime = {{life.Min}} + random(@Seed + 7u) * {{life.Max - life.Min}};
            @Size = float2({{halfSize}}, {{halfSize}});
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
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, initialBurst, burst ?? 0, externalBurst: burst is not null);
        var child = new GraphSnapshot([emission], []);
        state = GpuParticleEditorService.WithEmissionDefaults(state, child);
        var node = root.AddChild("GpuParticle", name, child,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        var burstSignal = emission.ChildGraph!.Nodes.FirstOrDefault(item => item.Kind.Value == "GroupInputSignal");
        return (node, burstSignal is null ? null : ParticleEmission.PortId(burstSignal.Id));
    }
}
