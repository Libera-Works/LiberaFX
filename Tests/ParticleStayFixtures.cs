using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #465 (docs/design/particle-stay.md): particles that stay until the effect ends, beside others that die, in one effect. Each
// system has a burst of 8 particles; particle n lives 0.05 + 0.05 n seconds. Update writes (Age, Age / Lifetime, Lifetime)
// into the Color.
//   part   stays, the Age stops at 0.6 of the Lifetime;   full  stays, at 1;   short  disappears.
// Each is there as a CPU and as a GPU system; the GPU ones differ in their capacity (8, 16, 32). Finish waits for the longest
// life that a GPU particle can have, 0.45 s here: without the min, that of the last slot.
// Engine checks: Unreal Libera.Runtime.ParticleStay, Unity LiberaParticleStayVerification, Godot particle_stay_smoke.
// --particle-stay-fixtures DIR writes particle-stay.lfxp and particle-stay.txt ("<role> <node id>").
internal static class ParticleStayFixtures
{
    internal const int Count = 8;
    internal const double Part = 0.6;
    internal static double Life(int id) => 0.05 + 0.05 * id;
    private static readonly (string Role, double? StopsAt)[] Roles = [("part", Part), ("full", 1), ("short", null)];

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "particle-stay.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "particle-stay.txt"), graph.Nodes.Select(node => $"{node.Name} {node.Id:D}"));
        Console.WriteLine($"Particle stay fixtures written to {directory}.");
    }

    internal static GraphSnapshot Graph() => new GraphSnapshot([.. Roles.Select(role => Cpu("cpu-" + role.Role, role.StopsAt)),
        .. Roles.Select((role, index) => Gpu("gpu-" + role.Role, role.StopsAt, (uint)(Count << index)))], []) with { AutoDestroyWhenIdle = false };

    internal static GraphNodeSnapshot With(GraphNodeSnapshot system, double? stopsAt) => system with
    {
        Parameters = [.. (system.Parameters ?? []).Where(item => item.Id is not (ParticleStaySetting.ParameterId or ParticleStaySetting.StopsAtId)),
            .. stopsAt is { } part ? new[]
            {
                FinishFixtures.Parameter(ParticleStaySetting.ParameterId, ParticleStaySetting.ParameterType, ParticleStaySetting.Stay),
                FinishFixtures.Parameter(ParticleStaySetting.StopsAtId, "float", part)
            } : []]
    };

    /// <param name="ownAge">Update writes the Age itself, at twice the speed.</param>
    internal static GraphNodeSnapshot Cpu(string name, double? stopsAt, bool ownAge = false)
    {
        var system = FinishFixtures.Cpu(rate: 0);
        return With(system with
        {
            Name = name,
            Parameters = [.. system.Parameters!.Where(item => item.Id != "burst"), FinishFixtures.Parameter("burst", "int", Count)],
            ChildGraph = system.ChildGraph! with
            {
                Nodes = system.ChildGraph.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleSpawn" => node with { ChildGraph = Spawn(node.ChildGraph!) },
                    "CpuParticleUpdate" => node with { ChildGraph = Update(ownAge) },
                    _ => node
                }).ToArray()
            }
        }, stopsAt);
    }

    private static GraphSnapshot Spawn(GraphSnapshot stage)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var id = FinishFixtures.Node("CpuParticleId");
        var life = FinishFixtures.Node("Mad", FinishFixtures.Parameter("b", "float", 0.05), FinishFixtures.Parameter("c", "float", 0.05));
        return stage with
        {
            Nodes = [.. stage.Nodes, id, life],
            Connections = [.. stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "life")),
                new(id.Id, life.Id, "a", "value"), new(life.Id, output.Id, "life", "value")]
        };
    }

    private static GraphSnapshot Update(bool ownAge)
    {
        GraphNodeSnapshot entry = FinishFixtures.Node("CpuParticleStageEvent"), input = FinishFixtures.Node("CpuParticleAttributesInput"),
            output = FinishFixtures.Node("CpuParticleAttributesOutput"), part = FinishFixtures.Node("Divide"), four = FinishFixtures.Node("ComposeVector4"),
            color = FinishFixtures.Node("Vector4ToColor"), twice = FinishFixtures.Node("Mad", FinishFixtures.Parameter("b", "float", 2d));
        GraphConnectionSnapshot[] own = [new(input.Id, twice.Id, "a", "stepDelta"), new(input.Id, twice.Id, "c", "age"), new(twice.Id, output.Id, "age", "value")];
        return new GraphSnapshot([entry, input, output, part, four, color, .. ownAge ? new[] { twice } : []],
        [
            new(entry.Id, output.Id, "signal", "then"), new(input.Id, part.Id, "a", "age"), new(input.Id, part.Id, "b", "life"),
            new(input.Id, four.Id, "r", "age"), new(part.Id, four.Id, "g"), new(input.Id, four.Id, "b", "life"),
            new(four.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color"), .. ownAge ? own : []
        ]);
    }

    internal static GraphNodeSnapshot Gpu(string name, double? stopsAt, uint capacity)
    {
        var node = FinishFixtures.Gpu(1, rate: 0);
        var state = GpuParticleEditorService.ReadState(node);
        var spawn = GpuDsl.Compile("""
            @Position = float3(0, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = min(0.1 + 0.05 * spawnIndex, 0.45);
            @Size = float2(0.5, 0.5);
            @Color = float4(1, 1, 1, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("@Color = float4(@Age, @Age / @Lifetime, @Lifetime, 1);", "update", KernelStage.Update);
        state = state with { Program = state.Program with { Id = name, Capacity = capacity, InitialBurst = Count, Kernels = [spawn, update] } };
        var emission = ParticleEmission.Create(node.Id, 0, Count);
        return With(GpuParticleEditorService.WithState(node, state) with
        {
            Name = name,
            ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(item => item.Kind == emission.Kind ? emission : item).ToArray() }
        }, stopsAt);
    }
}
