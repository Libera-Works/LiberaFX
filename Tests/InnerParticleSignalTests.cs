using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Tests;

// #369: a Signal of the game that goes into the particles of a Spawnable Group's running instances.
internal static class InnerParticleSignalTests
{
    private const int Particles = 3; // CpuParticleCompilationTests.Fixture's burst

    public static void Run(string library)
    {
        // The Signal sets the age past every life.
        var (input, over) = (FinishFixtures.Node("CpuParticleInputSignal"), FinishFixtures.Node("CpuParticleSetAge", FinishFixtures.Parameter("value", "float", 1000d)));
        var cpu = CpuParticleCompilationTests.Fixture().Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticle");
        var update = cpu.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var entry = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        var move = FinishFixtures.Node("CpuParticleMove");
        update = update with { ChildGraph = new([entry, move, input, over], [new(entry.Id, move.Id, "signal", "then"), new(input.Id, over.Id, "signal")]) };
        cpu = cpu with { ChildGraph = cpu.ChildGraph with { Nodes = [.. cpu.ChildGraph.Nodes.Select(node => node.Id == update.Id ? update : node)] } };
        var hit = FinishFixtures.Node("SpawnInputSignal") with { Name = "Hit" };
        var group = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "group", ChildGraph = new([hit, cpu], [new(hit.Id, cpu.Id, CpuParticleSchema.PortId(input.Id), "then")])
        };
        var (spawn, fire) = (Input("spawn"), Input("hit"));
        var graph = new GraphSnapshot([spawn, fire, group],
            [new(spawn.Id, group.Id, "spawn", "then"), new(fire.Id, group.Id, SpawnableGroupSchema.PortId(hit.Id), "then")]) { AutoDestroyWhenIdle = false };
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        session.Advance(0, 0);
        session.SendSignal(spawn.Id);
        session.SendSignal(spawn.Id);
        session.Advance(0.1, 0.1);
        Require(session.ReadStatistics().CpuParticles == 2 * Particles, "Both instances have their particles.");
        session.SendSignal(fire.Id);
        for (var step = 2; step < 5; step++) session.Advance(step * 0.1, 0.1);
        Require(session.ReadStatistics().CpuParticles == 0, $"Every particle of both instances takes the Signal: {session.ReadStatistics().CpuParticles} are left.");
        Console.WriteLine("A Signal into a group's particles passed.");
    }

    private static GraphNodeSnapshot Input(string name) => FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", name));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
