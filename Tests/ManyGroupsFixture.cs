using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #647 how many, for the engines, written by --effect-node-fixtures. Seen from above, all still, orange squares of 1 m.
/// many-groups.lfxp: <see cref="Groups"/> Spawnable Groups of one sprite. On Start spawns the first at (-2, 0, 0) and the last at (2, 0, 0); the others wait
/// for the Signal "others", at (0, 0, 3).
/// many-draws.lfxp: On Start spawns one group <see cref="Instances"/> times at once; an instance has <see cref="Draws"/> CPU Particles of one sprite at (-2, 0, 0).
/// many-decals.lfxp: <see cref="Decals"/> CPU particles at (-2, 0, 0), each a decal on the ground.
/// many-signals.lfxp: the Signal "a" is answered with "told a", "b" with "told b".
/// </summary>
internal static class ManyGroupsFixture
{
    public const string GroupsFile = "many-groups.lfxp", DrawsFile = "many-draws.lfxp", DecalsFile = "many-decals.lfxp", SignalsFile = "many-signals.lfxp";
    public const int Groups = 600, Draws = 64, Instances = 70, Decals = 65_600;
    private const string Sprite = "CpuParticleSpriteDraw";

    public static void Write(string directory)
    {
        foreach (var (file, graph) in new[] { (GroupsFile, ManyGroups()), (DrawsFile, ManyDraws()), (DecalsFile, ManyDecals()), (SignalsFile, ManySignals()) })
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
