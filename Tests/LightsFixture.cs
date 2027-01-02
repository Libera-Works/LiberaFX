using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// #150 the Light Renderer (docs/site/light-renderer.md), written by --visual-check-fixtures for Core's liberafx_lights_tests and the
/// engines: five still white particles at x = -3 to 1 m, each a light of brightness 2 and radius 3 m, of which 3 are lights at once.
/// lights.lfxp asks for engine lights, lights-fake.lfxp for fake ones, lights-gpu.lfxp and lights-gpu-fake.lfxp are the same with GPU
/// particles; lights.nodes.txt has the particle's node id.
/// </summary>
internal static class LightsFixture
{
    public const int Count = 5, Maximum = 3;
    public const double Brightness = 2;

    public static void Write(string directory)
    {
        foreach (var (file, type, gpu) in new[]
                 {
                     ("lights", LightRenderer.Engine, false), ("lights-fake", LightRenderer.Fake, false),
                     ("lights-gpu", LightRenderer.Engine, true), ("lights-gpu-fake", LightRenderer.Fake, true)
                 })
        {
            var graph = gpu ? GpuGraph(type, out var particle) : Graph(type, out particle);
            GraphValidator.ValidateDocument(graph);
            File.WriteAllBytes(Path.Combine(directory, file + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            File.WriteAllLines(Path.Combine(directory, file + ".nodes.txt"), [$"Lights {particle:D}"]);
        }
    }

    public static GraphSnapshot Graph(string type, out Guid particle, int maximum = Maximum)
    {
        var owner = FinishFixtures.Node("OwnerMatrix");
        var lights = ScopeDrawsFixture.Cpu("Lights", "CpuParticleLightRenderer", 0, Count, 1);
        var child = lights.ChildGraph!;
        var card = child.Nodes.Single(node => LightRenderer.Is(node.Kind));
        var changed = Card(card, type, maximum);
        lights = lights with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => node.Id == card.Id ? changed : node)] } };
        particle = lights.Id;
        return new GraphSnapshot([owner, lights], [new(owner.Id, lights.Id, "emitterMatrix", "value")]) { AutoDestroyWhenIdle = false }.Alike();
    }

    /// <summary>The same five lights from GPU particles.</summary>
    public static GraphSnapshot GpuGraph(string type, out Guid particle, int maximum = Maximum)
    {
        var state = new GpuEditorState();
        var flow = state.Program.Flow.Single(step => step.Kind == FlowKind.RenderSprite);
        state = state with
        {
            Program = state.Program with
            {
                Capacity = 8, InitialBurst = Count, SpawnRate = 0, Flow = [.. state.Program.Flow.Select(step => step.Id == flow.Id ? step with { Resource = null } : step)],
                Kernels =
                [
                    GpuDsl.Compile("""
                        @Position = emitterPosition + float3(spawnIndex - 3, 0, 0);
                        @Velocity = float3(0, 0, 0);
                        @Lifetime = 1000;
                        @Size = float2(1, 1);
                        @Color = float4(1, 1, 1, 1);
                        """, "spawn", KernelStage.Spawn),
                    GpuDsl.Compile("@Velocity = float3(0, 0, 0);", "update", KernelStage.Update)
                ]
            }
        };
        state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: GpuSpriteRenderer.Light);
        var lights = FinishFixtures.Node("GpuParticle",
            new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        var child = GpuRenderGraph.Synchronize(new GraphSnapshot([ParticleEmission.Create(lights.Id, 0, Count)], []), state, lights.Id);
        lights = lights with
        {
            Name = "Lights", ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => LightRenderer.Is(node.Kind) ? Card(node, type, maximum) : node)] }
        };
        particle = lights.Id;
        var owner = FinishFixtures.Node("OwnerMatrix"); // it stands where its owner stands, like the CPU one
        return new GraphSnapshot([owner, lights], [new(owner.Id, lights.Id, "emitterMatrix", "value")]) { AutoDestroyWhenIdle = false }.Alike();
    }

    private static GraphNodeSnapshot Card(GraphNodeSnapshot card, string type, int maximum)
    {
        string[] own = [LightRenderer.TypeParameter, LightRenderer.MaximumParameter];
        var changed = card with
        {
            Parameters = [.. (card.Parameters ?? []).Where(item => !own.Contains(item.Id)), FinishFixtures.Parameter(LightRenderer.TypeParameter, "string", type),
                FinishFixtures.Parameter(LightRenderer.MaximumParameter, "int", maximum)]
        };
        changed = ScopeDrawsFixture.Output(changed, "color", FinishFixtures.Node("Color", FinishFixtures.Parameter("value", "color", new[] { 1.0, 1, 1, 1 })));
        return ScopeDrawsFixture.Output(changed, "brightness", FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", Brightness)));
    }
}
