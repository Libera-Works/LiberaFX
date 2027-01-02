using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #647 how many, for the engines, written by --effect-node-fixtures. Seen from above, all still, orange squares of 1 m.
/// many-groups.lfxp: <see cref="Groups"/> Spawnable Groups of one sprite. On Start spawns the first at (-2, 0, 0) and the last at (2, 0, 0); the others wait
/// for the Signal "others", at (0, 0, 3).
/// many-draws.lfxp: On Start spawns one group <see cref="Instances"/> times at once; an instance has <see cref="Draws"/> CPU Particles of one sprite at (-2, 0, 0).
/// many-decals.lfxp: <see cref="Decals"/> CPU particles at (-2, 0, 0), each a decal on the ground.
/// many-instances.lfxp (#652): the Signal "place" spawns an instance of a group there, a square that covers what is below it. Its place is its color, and x the
/// seconds that it lives: at (1, 0, 0) it is red and lives one second.
/// many-signals.lfxp: the Signal "a" is answered with "told a", "b" with "told b".
/// </summary>
internal static class ManyGroupsFixture
{
    public const string GroupsFile = "many-groups.lfxp", DrawsFile = "many-draws.lfxp", DecalsFile = "many-decals.lfxp", SignalsFile = "many-signals.lfxp", InstancesFile = "many-instances.lfxp";
    public const int Groups = 600, Draws = 64, Instances = 70, Decals = 65_600;
    private const string Sprite = "CpuParticleSpriteDraw";

    public static void Write(string directory)
    {
        foreach (var (file, graph) in new[] { (GroupsFile, ManyGroups()), (DrawsFile, ManyDraws()), (DecalsFile, ManyDecals()), (SignalsFile, ManySignals()), (InstancesFile, ManyInstances()) })
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    public static GraphSnapshot ManyGroups()
    {
        var start = FinishFixtures.Node("OnStart");
        var others = FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", "others"));
        var groups = Enumerable.Range(0, Groups).Select(index => index == 0 ? Group(index, -2, 0) : index == Groups - 1 ? Group(index, 2, 0) : Group(index, 0, 3)).ToArray();
        var (nodes, edges) = (new List<GraphNodeSnapshot> { start, others }, new List<GraphConnectionSnapshot>());
        nodes.AddRange(groups);
        Spawn(start.Id, "then", [groups[0].Id, groups[^1].Id], nodes, edges);
        Spawn(others.Id, "then", [.. groups[1..^1].Select(group => group.Id)], nodes, edges);
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false }.Alike();
    }

    public static GraphSnapshot ManyDraws()
    {
        var start = FinishFixtures.Node("OnStart");
        var group = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "Many draws", ChildGraph = new([.. Enumerable.Range(0, Draws).Select(index => ScopeDrawsFixture.Cpu("Sprite " + index, Sprite, 0, 1, middle: -2))], [])
        };
        var (nodes, edges) = (new List<GraphNodeSnapshot> { start, group }, new List<GraphConnectionSnapshot>());
        Spawn(start.Id, "then", [.. Enumerable.Repeat(group.Id, Instances)], nodes, edges);
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false }.Alike();
    }

    public static GraphSnapshot ManyDecals()
    {
        var system = ScopeDrawsFixture.Cpu("Decals", "CpuParticleDecalRenderer", 0, Decals, middle: -2);
        system = system with
        {
            Parameters = [.. system.Parameters!.Where(item => item.Id != "capacity"), FinishFixtures.Parameter("capacity", "int", Decals)]
        };
        return new GraphSnapshot([system], []) { AutoDestroyWhenIdle = false }.Alike();
    }

    public static GraphSnapshot ManyInstances()
    {
        var square = ScopeDrawsFixture.Cpu("Square", Sprite, 0, 1, middle: 0);
        var read = FinishFixtures.Node(InstanceMatrixLowering.KindName);
        var (lanes, four, color) = (FinishFixtures.Node("BreakVector3"),
            FinishFixtures.Node("ComposeVector4", FinishFixtures.Parameter("a", "float", 1d)), FinishFixtures.Node("Vector4ToColor"));
        square = square with
        {
            ChildGraph = square.ChildGraph! with
            {
                Nodes = [.. square.ChildGraph.Nodes.Select(node => node.Kind.Value != "CpuParticleSpawn" ? node : node with { ChildGraph = Colored(node.ChildGraph!) })]
            }
        };
        var group = FinishFixtures.Node("SpawnableGroup") with { Name = "One", ChildGraph = new([read, square], [new(read.Id, square.Id, "emitterMatrix", "value")]) };
        var signal = FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", ScopeDrawsFixture.Signal),
            FinishFixtures.Parameter("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000002", 7));
        var at = FinishFixtures.Node("Transform");
        return new GraphSnapshot([signal, at, group],
        [
            new(signal.Id, group.Id, "spawn", "then"), new(signal.Id, at.Id, "position", "value"), new(at.Id, group.Id, InstanceMatrixLowering.PortId, "value")
        ]) { AutoDestroyWhenIdle = false }.Alike();

        GraphSnapshot Colored(GraphSnapshot stage)
        {
            var born = stage.Nodes.Single(node => node.Kind.Value == "CpuParticleAttributesOutput");
            var from = stage.Connections.Single(wire => wire.TargetNodeId == born.Id && wire.TargetPortId == "position");
            return new([.. stage.Nodes, lanes, four, color],
            [
                .. stage.Connections.Where(wire => wire.TargetNodeId != born.Id || wire.TargetPortId is not ("color" or "life")),
                new(from.SourceNodeId, lanes.Id, "a", from.SourcePortId), new(lanes.Id, four.Id, "r", "x"), new(lanes.Id, four.Id, "g", "y"),
                new(lanes.Id, four.Id, "b", "z"), new(four.Id, color.Id, "a", "value"), new(color.Id, born.Id, "color"), new(lanes.Id, born.Id, "life", "x")
            ]);
        }
    }

    public static GraphSnapshot ManySignals()
    {
        var (nodes, edges) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        foreach (var name in new[] { "a", "b" })
        {
            var (asked, told) = (FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", name)), FinishFixtures.Signal("told " + name));
            nodes.AddRange([asked, told]);
            edges.Add(new(asked.Id, told.Id, "signal", "then"));
        }
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false }.Alike();
    }

    private static GraphNodeSnapshot Group(int index, double x, double z) => FinishFixtures.Node("SpawnableGroup") with
    {
        Name = "Group " + index, ChildGraph = new([ScopeDrawsFixture.Cpu("Sprite", Sprite, z, 1, middle: x)], [])
    };

    // One Signal spawns them all: a Sequence has 32 outputs, the last one leads to the next Sequence.
    private static void Spawn(Guid from, string port, Guid[] targets, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        while (targets.Length > 0)
        {
            var here = targets.Length > SequenceSchema.MaximumOutputs ? SequenceSchema.MaximumOutputs - 1 : targets.Length;
            var each = FinishFixtures.Node("Sequence", FinishFixtures.Parameter("outputs", "int", SequenceSchema.MaximumOutputs));
            nodes.Add(each);
            edges.Add(new(from, each.Id, "signal", port));
            edges.AddRange(targets.Take(here).Select((target, index) => new GraphConnectionSnapshot(each.Id, target, "spawn", "then_" + index)));
            (from, port, targets) = (each.Id, "then_" + here, targets[here..]);
        }
    }
}
