using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// --unity-gpu-fixtures DIR: GPU Particle programs for the low-level Unity GPU checks
/// (LiberaGpuVerification, LiberaGpuScopedVerification, LiberaGpuPlayModeVerification).
/// Each file is a .lfxgpu bundle: one program with its metadata, the Spawn/Update LGPK packets and the sprite's compiled Render Graph,
/// as the GPU block of a package has it.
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
        Console.WriteLine($"Unity GPU programs written to {directory}.");
    }

    /// <summary>The .lfxgpu file of one program of a scope.</summary>
    internal static byte[] Bundle(JsonElement delivery) => PackageBlock.WriteProgram(JsonSerializer.SerializeToUtf8Bytes(delivery));

    /// <summary>The GPU block of a scope whose containers are the programs and fluids of the manifest.</summary>
    internal static byte[] ScopeBlock(byte[] programs)
    {
        using var manifest = JsonDocument.Parse(programs);
        var containers = new[] { "programs", "fluidPrograms", "fluid3DPrograms" }
            .SelectMany(kind => manifest.RootElement.TryGetProperty(kind, out var items) ? items.EnumerateArray() : [])
            .Select(item => new GraphNodeSnapshot(item.GetProperty("nodeId").GetGuid(), new("GpuParticle"), "", 0, 0, "", default)).ToArray();
        return SpawnableGroupPackageBinary.GpuBlock(containers, programs);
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
        File.WriteAllBytes(Path.Combine(directory, name + ".lfxgpu"), Bundle(delivery));
    }
}
