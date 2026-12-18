using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// --unity-gpu-fixtures DIR: GPU Particle deliveries for the low-level Unity GPU checks
/// (LiberaGpuVerification, LiberaGpuScopedVerification, LiberaGpuPlayModeVerification).
/// Each file is one program's executable delivery: canonical IR, metadata, the Spawn/Update LGPK
/// packets and the sprite's compiled Render Graph, exactly as a package carries it.
/// </summary>
internal static class UnityGpuFixtureExport
{
    internal static void Run(string directory)
    {
        Directory.CreateDirectory(directory);
        var sample = GpuSamples.CreateEmitter(128);
        Write(directory, "Emitter", sample);
        Write(directory, "BlueEmitter", sample with
        {
            Id = "blueEmitter",
            Kernels = sample.Kernels.Select(k => k.Stage == KernelStage.Spawn
                ? GpuDsl.Compile("@Position = emitterPosition; @Velocity = float3(0, 3, 0); @Lifetime = 2; @Size = float2(0.5, 0.5); @Color = float4(0, 0, 1, 1);", "spawn", KernelStage.Spawn)
                : k).ToList()
        });
        Console.WriteLine($"Unity GPU deliveries written to {directory}.");
    }

    private static void Write(string directory, string name, GpuProgram program)
    {
        var state = new GpuEditorState { Program = program };
        state = state with { ResourceAssetPaths = program.Resources.ToDictionary(r => r.Id, _ => "builtin:white") };
        var definition = GraphNodeDefinition.Find(new("GpuParticle"))!;
        var node = RenderGraphSchema.WithDefault(new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]));
        using var payload = JsonDocument.Parse(GpuProgramDeliveryService.CreateExecutablePayload(new GraphSnapshot([node], [])));
        var delivery = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery");
        File.WriteAllText(Path.Combine(directory, name + ".delivery.json"), delivery.GetRawText());
    }
}
