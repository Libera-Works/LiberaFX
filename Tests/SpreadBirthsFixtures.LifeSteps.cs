using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using System.Text.Json;

namespace LiberaFx.Tests;

// #562: life-steps.lfxp has a CPU and a GPU system, each with one burst whose particle n lives n steps of 1/60 s, a number that
// a float mostly cannot hold. life-steps.txt has the id of the CPU system.
internal static partial class SpreadBirthsFixtures
{
    internal const int LifeSteps = 240;

    private static void WriteLifeSteps(string directory)
    {
        var cpu = Cpu("cpu", 1, false);
        cpu = cpu with
        {
            ChildGraph = cpu.ChildGraph! with
            {
                Nodes = cpu.ChildGraph.Nodes.Select(node => node.Kind.Value == "ParticleEmission" ? Emission(cpu.Id, 0, LifeSteps, false)
                    : CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn" ? node with { ChildGraph = LivesBySteps(node.ChildGraph!) } : node).ToArray()
            }
        };
        var gpu = Gpu();
        var state = GpuParticleEditorService.ReadState(gpu);
        var spawn = GpuDsl.Compile("""
            @Position = float3(birthNumber, 0, 0);
            @Lifetime = birthNumber / 60;
            @Size = float2(0.1, 0.1);
            """, "spawn", KernelStage.Spawn);
        state = state with { Program = state.Program with { InitialBurst = LifeSteps, SpawnRate = 0, Kernels = [spawn, GpuDsl.Compile("@Color = float4(1, 1, 1, 1);", "update", KernelStage.Update)] } };
        gpu = gpu with
        {
            Parameters = gpu.Parameters!.Select(item => item.Id == GpuParticleEditorService.ParameterId
                ? item with { Value = JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json) } : item).ToArray(),
            ChildGraph = gpu.ChildGraph! with
            {
                Nodes = gpu.ChildGraph.Nodes.Select(node => node.Kind.Value == "ParticleEmission" ? Emission(gpu.Id, 0, LifeSteps, false) : node).ToArray()
            }
        };
        var graph = new GraphSnapshot([cpu, gpu], []);
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "life-steps.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, "life-steps.txt"), $"cpu {cpu.Id:D}\n");
    }

    private static GraphSnapshot LivesBySteps(GraphSnapshot stage)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        GraphNodeSnapshot number = Node("CpuParticleId"), seconds = Node("Divide", Parameter("b", "float", 60d));
        return stage with
        {
            Nodes = [.. stage.Nodes, number, seconds],
            Connections = [.. stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "life")),
                new(number.Id, seconds.Id, "a", "value"), new(seconds.Id, output.Id, "life")]
        };
    }
}
