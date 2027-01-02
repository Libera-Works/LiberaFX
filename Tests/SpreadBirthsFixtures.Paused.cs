using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// #515 (docs/design/effect-node.md, "Pause from the graph"): paused-group.lfxp has two Spawnable Groups. The pin Paused of "held" reads the
// Input Property Hold, and that of "other" has no wire. Both have a CPU and a GPU system of spread-births.lfxp. held lives for 3 s and has in it
//   early  from 0.25 s to 0.75 s, and its last particles until 0.85 s. Half a second after that starts "late", for half a second;
//   long   from 0.5 s to 1.5 s,
// each with a CPU system. So a pause at 1 s has a Life Time, a group that runs and a start that waits.
// paused-group-fixed.lfxp is the same with a 60 Hz fixed step. The .txt has the ids. Native: liberafx_paused_group_tests.
internal static partial class SpreadBirthsFixtures
{
    internal const string Hold = "Hold";

    private static void WritePaused(string directory)
    {
        var graph = PausedGraph(wired: true, out var names);
        GraphValidator.ValidateDocument(graph);
        foreach (var (name, document) in new[] { ("paused-group.lfxp", graph), ("paused-group-fixed.lfxp", graph with { FixedStepRate = FixedRate }) })
            File.WriteAllBytes(Path.Combine(directory, name), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(document)));
        File.WriteAllLines(Path.Combine(directory, "paused-group.txt"), names.Select(node => $"{node.Name} {node.Id:D}"));
    }

    internal static GraphSnapshot PausedGraph(bool wired, out GraphNodeSnapshot[] names)
    {
        static GraphNodeSnapshot Group(string name, double life, GraphNodeSnapshot[] systems, GraphNodeSnapshot[] more, GraphConnectionSnapshot[] edges)
        {
            var owner = Node("OwnerMatrix");
            return Node("SpawnableGroup") with
            {
                Name = name,
                ChildGraph = new GraphSnapshot([Node("LifeTime", Parameter("seconds", "float", life)), owner, .. systems, .. more],
                    [.. systems.Select(system => new GraphConnectionSnapshot(owner.Id, system.Id, "emitterMatrix", "value")), .. edges])
            };
        }
        static GraphNodeSnapshot Wait(double seconds) => Node("Delay", Parameter("seconds", "float", seconds));

        GraphNodeSnapshot[] early = [Cpu("earlyCpu", .1, false)], late = [Cpu("lateCpu", .1, false)], longer = [Cpu("longCpu", .1, false)],
            held = [Cpu("heldCpu", .5, false), Gpu("heldGpu")], other = [Cpu("otherCpu", .5, false), Gpu("otherGpu")];
        GraphNodeSnapshot earlyGroup = Group("early", .5, early, [], []), lateGroup = Group("late", .5, late, [], []), longGroup = Group("long", 1, longer, [], []);
        GraphNodeSnapshot start = Node("OnStart"), first = Wait(.25), second = Wait(.25), after = Wait(.5);
        var heldGroup = Group("held", 3, held, [start, first, second, after, earlyGroup, lateGroup, longGroup],
        [
            new(start.Id, first.Id, "signal", "then"), new(first.Id, earlyGroup.Id, "spawn", "then"),
            new(earlyGroup.Id, second.Id, "signal", "then"), new(second.Id, longGroup.Id, "spawn", "then"),
            new(earlyGroup.Id, after.Id, "signal", "destroy"), new(after.Id, lateGroup.Id, "spawn", "then")
        ]);
        var otherGroup = Group("other", 10, other, [], []);
        GraphNodeSnapshot begin = Node("OnStart"), hold = Node("InputProperty", Parameter("name", "string", Hold),
            Parameter("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000001", 6));
        var edges = new List<GraphConnectionSnapshot> { new(begin.Id, heldGroup.Id, "spawn", "then"), new(heldGroup.Id, otherGroup.Id, "spawn", "then") };
        if (wired) edges.Add(new(hold.Id, heldGroup.Id, SpawnableGroupSchema.PausedPortId, "value"));
        names = [heldGroup, otherGroup, earlyGroup, lateGroup, longGroup, .. early, .. late, .. longer, .. held, .. other];
        return RibbonTestGraphs.Direct(new GraphSnapshot([begin, hold, heldGroup, otherGroup], edges));
    }
}
