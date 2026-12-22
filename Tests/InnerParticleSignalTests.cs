using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Tests;

// #369: Signals that go into the particles of a Spawnable Group's running instances: the game's, and those of the group's own
// graph (a Delay, Owner Destroy, On Destroy of a group in it), also when the group's Life Time is over.
internal static class InnerParticleSignalTests
{
    private const int Particles = 3; // CpuParticleCompilationTests.Fixture's burst
    private const double Fired = 0.3;

    public static void Run(string library)
    {
        var wrong = new List<string>();
        foreach (var (name, graph) in new[]
                 {
                     ("a Delay", Around(1, (start, _) => ([], start))),
                     ("On Destroy of an inner group", Around(1, (_, held) => ([held], null))),
                     ("On Destroy of an inner group after the Life Time", Around(Fired / 2, (_, held) => ([held], null))),
                     ("Owner Destroy", Owned())
                 })
        {
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
            var counts = new List<ulong>();
            for (var step = 0; step <= 30; step++)
            {
                session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
                counts.Add((ulong)session.ReadStatistics().CpuParticles);
            }
            if (counts[15] != Particles || counts[21] != 0) wrong.Add($"{name}: {counts[15]} particles before the Signal, {counts[21]} after it");
        }
        if (wrong.Count != 0) throw new InvalidOperationException(string.Join(Environment.NewLine, wrong));
        FromTheGame(library);
        Console.WriteLine("Signals into a group's particles passed.");
    }

    private static void FromTheGame(string library)
    {
        var (cpu, pin) = System();
        var hit = FinishFixtures.Node("SpawnInputSignal") with { Name = "Hit" };
        var group = Group("group", new([hit, cpu], [new(hit.Id, cpu.Id, pin, "then")]));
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
    }

    // A group with particles; after 0.3 s a Delay of its graph, or On Destroy of a group in it, ends them.
    private static GraphSnapshot Around(double life, Func<GraphNodeSnapshot, GraphNodeSnapshot, (GraphNodeSnapshot[] Held, GraphNodeSnapshot? Start)> source)
    {
        var (cpu, pin) = System();
        var begin = FinishFixtures.Node("OnStart");
        var (ended, output) = (FinishFixtures.Node("OnDestroy"), FinishFixtures.Node("SpawnOutputSignal") with { Name = "ended" });
        var inner = Group("inner", new([Seconds("LifeTime", Fired), ended, output], [new(ended.Id, output.Id, "signal", "then")]));
        var (held, start) = source(begin, inner);
        var delay = Seconds("Delay", Fired);
        GraphSnapshot graph = start is null
            ? new([Seconds("LifeTime", life), begin, cpu, .. held], [new(begin.Id, inner.Id, "spawn", "then"), new(inner.Id, cpu.Id, pin, SpawnableGroupSchema.OutputPortId(output.Id))])
            : new([Seconds("LifeTime", life), begin, cpu, delay], [new(begin.Id, delay.Id, "signal", "then"), new(delay.Id, cpu.Id, pin, "then")]);
        return Started(Group("group", graph));
    }

    // The group's owner is over after 0.3 s: Owner Destroy ends the particles.
    private static GraphSnapshot Owned()
    {
        var (cpu, pin) = System();
        var owner = FinishFixtures.Node("OwnerDestroy");
        var inner = Group("inner", new([Seconds("LifeTime", 1), owner, cpu], [new(owner.Id, cpu.Id, pin, "then")]));
        var begin = FinishFixtures.Node("OnStart");
        return Started(Group("group", new([Seconds("LifeTime", Fired), begin, inner], [new(begin.Id, inner.Id, "spawn", "then")])));
    }

    private static GraphSnapshot Started(GraphNodeSnapshot group)
    {
        var start = FinishFixtures.Node("OnStart");
        return new([start, group], [new(start.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };
    }

    // The fixture's particles with an Input Signal that sets the age past every life.
    private static (GraphNodeSnapshot Node, string Pin) System()
    {
        var (input, over) = (FinishFixtures.Node("CpuParticleInputSignal"), FinishFixtures.Node("CpuParticleSetAge", FinishFixtures.Parameter("value", "float", 1000d)));
        var cpu = CpuParticleCompilationTests.Fixture().Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticle");
        var update = cpu.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var entry = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        var move = FinishFixtures.Node("CpuParticleMove");
        update = update with { ChildGraph = new([entry, move, input, over], [new(entry.Id, move.Id, "signal", "then"), new(input.Id, over.Id, "signal")]) };
        return (cpu with { ChildGraph = cpu.ChildGraph with { Nodes = [.. cpu.ChildGraph.Nodes.Select(node => node.Id == update.Id ? update : node)] } },
            CpuParticleSchema.PortId(input.Id));
    }

    private static GraphNodeSnapshot Group(string name, GraphSnapshot graph) => FinishFixtures.Node("SpawnableGroup") with { Name = name, ChildGraph = graph };
    private static GraphNodeSnapshot Seconds(string kind, double seconds) => FinishFixtures.Node(kind, FinishFixtures.Parameter("seconds", "float", seconds));
    private static GraphNodeSnapshot Input(string name) => FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", name));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
