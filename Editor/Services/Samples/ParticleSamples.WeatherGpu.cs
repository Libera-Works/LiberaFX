using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #128 GPU twin of CameraSnowFollow (docs/design/camera-views.md "Owner discontinuity"; the twin of CameraDustAhead is a
// test graph since #368, Tests/TwinFixtures.cs): the same
// Camera Anchor emission and the same reaction to an Owner Discontinuity, with the reaction inside the GPU Update
// program. The GPU Particle's discontinuity inputs carry the Effect Graph values to the GPU every frame:
//   GpuCameraSnowFollow  Happened = the far-jump gate (jump further than 5 m); Update zeroes Lifetime, the
//                        Emission's external Burst prefills the new place.
// Particles born this step are spared as on the CPU: Update ages a particle by dt before its program runs, so a
// newborn one has Age == dt (older ones have more).
public static partial class ParticleSamples
{
    public const string GpuCameraSnowFollow = "GpuCameraSnowFollow";

    private static GraphSnapshot WeatherGpu()
    {
        var root = new Builder();
        var camera = root.Add("CurrentCamera", "Current Camera");
        var jump = root.Add(OwnerDiscontinuityLowering.Kind, "Owner Discontinuity");
        var anchor = root.Add(CameraFollowLowering.AnchorKind, "Follow the camera (position)",
            ("offset", "vector3", new double[] { 0, 2, 0 }));
        root.Wire(camera, anchor, "camera", "matrix");
        var (snow, burst) = WeatherGpuParticle(root, "Snow", capacity: 4096, rate: 150, initialBurst: 1200,
            boxHalf: [15, 6, 15], velocity: [0.2, -0.8, 0], life: (6, 12), size: 0.06, color: [1, 1, 1, 0.9],
            update: """
                @Position += @Velocity * dt;
                // A far jump (the discontinuity input is the far-jump gate) kills every particle older than this step.
                let older = select(greaterthan(@Age, dt), 1.0, 0.0);
                @Lifetime = lerp(@Lifetime, 0.0, discontinuity * older);
                let n = @Age / max(@Lifetime, 0.000001);
                @Color.a = 0.9 * saturate(min(n, 1 - n) * 8);
                """, burst: SnowPrefill);
        root.Wire(anchor, snow, "emitterMatrix", "matrix");
        // The same soft round flake as the CPU twin; without a material a GPU sprite is a square.
        var texture = root.Add("ProceduralTexture", "Snow texture");
        var flake = ProceduralNode(root, "ProceduralMaterial", "Snow material", SnowflakeMaterial);
        root.Wire(texture, flake, "texture0", "value");
        root.WireGpu(flake, snow);
        // The flakes stay around the camera and fall up to 10 m: the box goes with it, or the snow is culled away from the effect.
        GpuBounds(root, snow, RendererBounds.Camera, [0, -3, 0], [18, 11, 18]);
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
            "Emission's Burst prefills 1,200 flakes at the new place. Camera Fade in the material fades flakes nearer than 2.5 m.\n" +
            "CPU 版と同じ雪を GPU パーティクルで。遠くへの跳びの判定を GPU Particle の不連続の入力に渡し、Update で寿命を 0 にします。" +
            "マテリアルの Camera Fade が、カメラから 2.5 m より近い雪を薄くします。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // The bounds of every renderer of a GPU Particle, whose positions the CPU never sees (docs/site/draw-order.md "Bounds").
    private static void GpuBounds(Builder root, Guid system, string mode, double[] center, double[] half)
    {
        var particle = root.Node(system);
        if (particle.ChildGraph?.Nodes.Any(node => GpuRenderGraph.IsRenderer(node.Kind)) != true) particle = GpuRenderGraph.RendererPin(particle).Node; // its cards
        var inside = particle.ChildGraph!;
        root.Replace(system, particle with
        {
            ChildGraph = inside with
            {
                Nodes = [.. inside.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind) is { } definition && RendererBounds.IsGpuOnly(definition.RendererCards)
                    ? node with
                    {
                        Parameters = [.. (node.Parameters ?? []).Where(item => !RendererBounds.ParameterIds.Contains(item.Id)),
                            new(RendererBounds.ModeParameterId, "string", JsonSerializer.SerializeToElement(mode)),
                            new(RendererBounds.CenterParameterId, "vector3", JsonSerializer.SerializeToElement(center)),
                            new(RendererBounds.ExtentParameterId, "vector3", JsonSerializer.SerializeToElement(half))]
                    }
                    : node)]
            }
        });
    }

    // A GPU Particle spawning uniformly in the emitter's box with a constant velocity and a random life, an Emission
    // stage (rate + initial burst, plus an external Burst when burst is set) and the default sprite renderer.
    internal static (Guid Node, string? Burst) WeatherGpuParticle(Builder root, string name, uint capacity, double rate,
        double initialBurst, double[] boxHalf, double[] velocity, (double Min, double Max) life, double size, double[] color,
        string update, double? burst)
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
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, initialBurst, burst ?? 0, externalBurst: burst is not null);
        var child = new GraphSnapshot([emission], []);
        state = GpuParticleEditorService.WithEmissionDefaults(state, child);
        var node = root.AddChild("GpuParticle", name, child,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        var burstSignal = emission.ChildGraph!.Nodes.FirstOrDefault(item => item.Kind.Value == "GroupInputSignal");
        return (node, burstSignal is null ? null : ParticleEmission.PortId(burstSignal.Id));
    }
}
