using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// --unity-gpu-fixtures DIR: GPU Particle programs for the low-level Unity GPU checks
/// (LiberaGpuVerification, LiberaGpuScopedVerification, LiberaGpuPlayModeVerification).
/// Each file is the GPU block of a package's scope (.lfge) that has one GPU Particle.
/// </summary>
internal static class UnityGpuFixtureExport
{
    internal static void Run(string directory)
    {
        Directory.CreateDirectory(directory);
        var sample = GpuSamples.CreateEmitter(128);
        Write("Emitter", sample);
        Write("BlueEmitter", sample with
        {
            Id = "blueEmitter",
            Kernels = sample.Kernels.Select(k => k.Stage == KernelStage.Spawn
                ? GpuDsl.Compile("@Position = emitterPosition; @Velocity = float3(0, 3, 0); @Lifetime = 2; @Size = float2(0.5, 0.5); @Color = float4(0, 0, 1, 1);", "spawn", KernelStage.Spawn)
                : k).ToList()
        });
        Console.WriteLine($"Unity GPU programs written to {directory}.");

        void Write(string name, GpuProgram program) => File.WriteAllBytes(Path.Combine(directory, name + ".lfge"), Block(name, program));
    }

    /// <summary>The GPU block of a scope whose containers are the programs and fluids of the manifest.</summary>
    internal static byte[] ScopeBlock(byte[] programs)
    {
        using var manifest = JsonDocument.Parse(programs);
        var containers = new[] { "programs", "fluidPrograms", "fluid3DPrograms" }
            .SelectMany(kind => manifest.RootElement.TryGetProperty(kind, out var items) ? items.EnumerateArray() : [])
            .Select(item => new GraphNodeSnapshot(item.GetProperty("nodeId").GetGuid(), new("GpuParticle"), "", 0, 0, "", default)).ToArray();
        return SpawnableGroupPackageBinary.GpuBlock(containers, programs);
    }

    /// <summary>The GPU block of a scope that has one GPU Particle with this program.</summary>
    internal static byte[] Block(string name, GpuProgram program) => ScopeBlock(Payload(name, program));

    internal static byte[] Payload(string name, GpuProgram program)
    {
        var state = new GpuEditorState { Program = program };
        state = state with { ResourceAssetPaths = program.Resources.ToDictionary(r => r.Id, _ => "builtin:white") };
        var definition = GraphNodeDefinition.Find(new("GpuParticle"))!;
        var node = RenderGraphSchema.WithDefault(new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]));
        return GpuProgramDeliveryService.CreateExecutablePayload(PlainMaterials.Lower(new GraphSnapshot([node], [])));
    }
}
