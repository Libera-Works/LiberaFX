using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): GPU fireworks with no CPU in between. 8 GPU rockets rise
// from a row (x = id × 0.5 − 1.75) and die at 0.3 + id × 0.05 s; "Rocket deaths" are their Event Points. GPU Sparks
// count them in their Emission (Events so far × 24), so each death spawns 24 sparks on the GPU in the next frame, and
// each spark starts at its rocket's death (Point Set Sample, index = Floor(Spawn Index ÷ 24)).
public static partial class ParticleSamples
{
    public const string GpuFireworksRockets = "Rockets", GpuFireworksDeaths = "Rocket deaths", GpuFireworksSparks = "Sparks";
    public const int GpuFireworksRocketCount = 8, GpuFireworksPerEvent = 24;

    public static GraphSnapshot GpuFireworks()
    {
        var root = new Builder();
        root.Comment("GPU fireworks (#212) · GPU Rockets die → Rocket deaths (GPU Event Points) → GPU Sparks: Events so far × 24, born on the GPU\n" +
            "GPU のロケット 8 本が上がって死に、その死（GPU の Event Points「Rocket deaths」）1 つにつき 24 個の火花が CPU を通さずに GPU で生まれます。火花は Emission で「Events so far × 24」を数え、Spawn Index ÷ 24 番目の死の位置から出ます。");
        var rockets = root.AddChild("GpuParticle", GpuFireworksRockets,
            new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, GpuFireworksRocketCount)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuFireworksState("rockets", 64, GpuFireworksRocketCount, """
                @Position = float3(particleId * 0.5 - 1.75, 0, 0);
                @Velocity = float3(0, 2, 0);
                @Lifetime = 0.3 + particleId * 0.05;
                @Size = float2(0.16, 0.16);
                @Color = float4(1, 0.8, 0.3, 1);
                """, """
                @Position = @Position + @Velocity * deltaTime;
                """), GpuParticleEditorService.Json)));
        root.SetParameter(rockets, TopologyLayer.ProducerParameter, "string", GpuFireworksRockets);
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 0) with { ChildGraph = Emission(0, GpuFireworksDeaths, GpuFireworksPerEvent) };
        root.AddChild("GpuParticle", GpuFireworksSparks, new GraphSnapshot([emission], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuFireworksState("sparks", 512, 0, $$"""
                let at = pointSetSample("{{GpuFireworksDeaths}}:vertex", floor(spawnIndex / {{GpuFireworksPerEvent}}));
                @Position = pointSetRead("Position", at);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 100;
                @Size = float2(0.08, 0.08);
                @Color = float4(1, 0.4, 0.1, 1);
                """, """
                @Velocity = float3(0, 0, 0);
                """), GpuParticleEditorService.Json)));
        var attributes = new Builder();
        var events = attributes.Add(PointSetTable.EventsKind, GpuFireworksDeaths, ("system", "string", GpuFireworksRockets), ("events", "string", "death"));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", GpuFireworksDeaths));
        attributes.Wire(events, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return root.Graph;
    }

    private static GpuEditorState GpuFireworksState(string id, int capacity, int burst, string spawnCode, string updateCode)
    {
        var spawn = GpuDsl.Compile(spawnCode, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile(updateCode, "update", KernelStage.Update);
        var program = GpuSamples.CreateEmitter((uint)capacity) with { Id = id, InitialBurst = (uint)burst, SpawnRate = 0, Kernels = [spawn, update] };
        return new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
    }
}
