using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #654, #347 (docs/design/shared-trail.md section 4): an effect or a group is drawn on until the Trail of its last particle is gone. What its end
// starts, and what the game hears, comes as if it had no Trail. Each case plays twice: with the Trail that the package names, and with none.
internal static class TrailEndTests
{
    private const double TrailSeconds = .5;
    private const int TrailSteps = 30, Steps = 240;
    private const uint Spawned = 1, Stopped = 2, Destroyed = 3;

    public static void Run(string library)
    {
        Group(library);
        Owner(library);
        Root(library);
        Package();
        Console.WriteLine("Trail ends passed.");
    }

    // A group with a Trail, whose natural Destroy starts another group.
    private static void Group(string library)
    {
        var (start, puff) = (FinishFixtures.Node("OnStart"), Node("puff", Flier()));
        var next = Node("next", new GraphSnapshot([Life(.1)], []));
        var package = Compile(new GraphSnapshot([start, puff, next],
            [new(start.Id, puff.Id, "spawn", "then"), new(puff.Id, next.Id, "spawn", "destroy")]));
        Require(package.Templates.Single(item => item.ContainerId == puff.Id).TrailSeconds == TrailSeconds && package.Templates.Single(item => item.ContainerId == next.Id).TrailSeconds == 0 &&
            package.RootTrailSeconds == 0, "The package names the Trail of the group that has it.");
        var (with, without) = (Play(package, library), Play(Bare(package), library));
        Require(with.At(next.Id, Spawned) == without.At(next.Id, Spawned), $"What the end of the group starts: step {with.At(next.Id, Spawned)}, without a Trail {without.At(next.Id, Spawned)}.");
        foreach (var kind in new[] { Destroyed, Stopped }) // an engine takes the group away at the first of them
            Require(with.At(puff.Id, kind) - without.At(puff.Id, kind) is TrailSteps or TrailSteps + 1,
                $"The group is drawn {with.At(puff.Id, kind) - without.At(puff.Id, kind)} steps longer, its Trail is {TrailSteps} steps long.");
        Require(with.Over >= with.At(puff.Id, Stopped), $"The effect is over at step {with.Over}, before the Trail of its group is gone.");
    }

    // The owner of a group with a Trail does not wait for the Trail.
    private static void Owner(string library)
    {
        var (start, inner) = (FinishFixtures.Node("OnStart"), Node("inner", Flier()));
        var outer = Node("outer", new GraphSnapshot([start, inner, Life(.1)], [new(start.Id, inner.Id, "spawn", "then")]));
        var begin = FinishFixtures.Node("OnStart");
        var package = Compile(new GraphSnapshot([begin, outer], [new(begin.Id, outer.Id, "spawn", "then")]));
        var (with, without) = (Play(package, library), Play(Bare(package), library));
        Require(with.At(outer.Id, Destroyed) == without.At(outer.Id, Destroyed), $"The owner ends at step {with.At(outer.Id, Destroyed)}, without a Trail at {without.At(outer.Id, Destroyed)}.");
        Require(with.At(inner.Id, Stopped) > with.At(outer.Id, Stopped), "The Trail outlives the owner of its group.");
    }

    // The effect's own particles: On Destroy comes as today, the effect is over when the Trail is gone; Finish(0) does not wait.
    private static void Root(string library)
    {
        var (destroy, signal, flier) = (FinishFixtures.Node("OnDestroy"), FinishFixtures.Signal("over"), Flier());
        var package = Compile(flier with
        {
            Nodes = [.. flier.Nodes, destroy, signal], Connections = [.. flier.Connections, new(destroy.Id, signal.Id, "signal", "then")]
        });
        Require(package.RootTrailSeconds == TrailSeconds, "The package names the Trail of the root.");
        var (with, without) = (Play(package, library), Play(Bare(package), library));
        Require(with.Signal == without.Signal && with.Signal >= 0, $"On Destroy comes at step {with.Signal}, without a Trail at {without.Signal}.");
        Require(with.Over - without.Over is TrailSteps or TrailSteps + 1, $"The effect is there {with.Over - without.Over} steps longer, its Trail is {TrailSteps} steps long.");
        var cut = Play(package, library, finishAt: 10);
        Require(cut.Over is 10 or 11, $"Finish(0) at step 10 ends the effect at {cut.Over}.");
    }

    // The two numbers survive the file, and an effect without a Trail has neither.
    private static void Package()
    {
        var package = Compile(Flier());
        Require(SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package)).RootTrailSeconds == TrailSeconds, "The file keeps the Trail of the root.");
        Require(SpawnableGroupPackageBinary.Serialize(package).Length == SpawnableGroupPackageBinary.Serialize(Bare(package)).Length + sizeof(double), "The Trail of the root is one number in the file.");
        Require(SpawnableGroupPackage.Compile(WorldFieldTests.Keeper()).RootTrailSeconds == 0, "A Trail of other effects' particles does not hold the effect.");
    }

    private sealed record Played(List<(Guid Group, uint Kind, int Step)> Events, int Signal, int Over)
    {
        public int At(Guid group, uint kind) => Events.Where(item => item.Group == group && item.Kind == kind).Select(item => item.Step).DefaultIfEmpty(-1000).First();
    }

    private static Played Play(SpawnableGroupPackage package, string library, int finishAt = -1)
    {
        using var session = new EditorNativeHostSession(package, library);
        var events = new List<(Guid, uint, int)>();
        var (signal, over) = (-1, -1000);
        for (var step = 0; step <= Steps && over < 0; step++)
        {
            session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            if (step == finishAt) session.Finish(0);
            events.AddRange(session.Events.Skip(events.Count).Select(item => (item.ContainerId, item.Kind, step)));
            if (signal < 0 && session.GameIoEvents.Any(item => item.PortName == "over")) signal = step;
            if (!session.RootVisible) over = step;
        }
        return new(events, signal, over);
    }

    private static SpawnableGroupPackage Bare(SpawnableGroupPackage package) =>
        package with { RootTrailSeconds = 0, Templates = [.. package.Templates.Select(item => item with { TrailSeconds = 0 })] };

    // One particle that lives 0.5 s, and the ribbon that draws its Trail (Compile adds that).
    private static GraphSnapshot Flier()
    {
        var root = new GraphBuilder();
        var (system, _) = root.System(true, 1, 0, .5, [1, 1, 1, 1], name: "Flier", spread: 0);
        root.SetParameter(system, TopologyLayer.ProducerParameter, "string", "Flier");
        root.DirectRibbon("Tail", (TopologyLayer.DrawParameter, "string", "Tail"), ("width", "float", .1d));
        return root.Graph;
    }

    // The World Topology graph belongs to the whole effect; a ribbon in a group finds the particles that are beside it.
    private static SpawnableGroupPackage Compile(GraphSnapshot effect)
    {
        var topology = new GraphBuilder();
        var source = topology.Add("TopologySource", "Flier", (TopologyLayer.SourceParameter, "string", "Flier"));
        var rule = topology.Add("TopologyTrail", "Trail", ("points", "int", 32), ("maxAge", "float", TrailSeconds));
        var output = topology.Add("TopologyOutput", "Tail", (TopologyLayer.OutputParameter, "string", "Tail"));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output, TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(effect with { AutoDestroyWhenIdle = true }, GraphLayer.Topology, out var layer);
        return SpawnableGroupPackage.Compile(graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() });
    }

    private static GraphNodeSnapshot Life(double seconds) => FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", seconds));

    // In a group the particles end its life: a Life Time of theirs.
    private static GraphNodeSnapshot Node(string name, GraphSnapshot graph) => FinishFixtures.Node("SpawnableGroup") with
    {
        Name = name, ChildGraph = graph.Nodes.Any(node => node.Kind.Value == "LifeTime") ? graph : graph with { Nodes = [.. graph.Nodes, Life(.1)] }
    };

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
