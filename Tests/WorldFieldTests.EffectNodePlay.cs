using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    private const string OwnTag = "Placed.Push";

    /// <summary>#377, played: a placed effect reads its Fields as when it is played alone.</summary>
    private static void PlacedFieldsPlay()
    {
        // Two particles, 1 and 2 m along x from the system's Draw Matrix; they read Push, which stands at the effect's origin.
        static GraphSnapshot Effect(bool owner)
        {
            var graph = Reader("Leaf", WithField(new GraphSnapshot([], []), Field("WorldFieldPublishAttractor", "Push", [OwnTag], ("radius", 5d))), "Push",
                ("inside", null), ("distance", null), ("influence", null), ("count", null));
            return (owner ? OwnerPlaced(graph) : graph) with { FixedSeed = 1 };
        }
        OwnFieldBits(Effect);
        FirstStep();
        double[] at = [4, 2, -3];
        foreach (var owner in new[] { true, false })
        {
            var effect = Effect(owner);
            var alone = Values(effect, "Leaf", at).Single();
            Near(alone, [[1, 1], [1, 2]], $"Alone (Owner Matrix: {owner}): the Field stands at the {(owner ? "owner" : "world origin")}");
            foreach (var values in Values(EffectNodePlayTests.Parent(Asset(effect), [at]), "Leaf"))
                Near(values, alone, $"Placed (Owner Matrix: {owner}): the distances that it has alone");
        }

        // Two copies: each has a Push of its own, and another effect's is found by its tag only.
        double[] other = [40, 0, 0];
        var both = Collecting(Effect(true));
        var own = Values(both, "Leaf", at).Single();
        var none = Values(both, "Air", at).Single();
        Near(none, [[0, 0], [0, 0]], "Alone: Exclude this effect leaves its own Push out");
        void Copies(string what, GraphSnapshot graph, int copies, double seen)
        {
            var (leaf, air) = (Values(graph, "Leaf"), Values(graph, "Air"));
            Require(leaf.Count == copies && air.Count == copies, $"{what}: {copies} copies play ({leaf.Count}, {air.Count}).");
            foreach (var values in leaf) Near(values, own, $"{what}: each copy reads its own Push");
            foreach (var values in air) Require(Math.Abs(values[0][1] - seen) < 1e-4, $"{what}: each finds {seen} Fields of others, got {Show(values)}.");
        }
        Copies("Two copies far apart", EffectNodePlayTests.Parent(Asset(both), [at, other]), 2, 0);
        Copies("Two copies at one place", EffectNodePlayTests.Parent(Asset(both), [at, at]), 2, 1);
        // Placed in an effect that is placed itself: the inner one is another effect than the one around it.
        var middle = Asset(EffectNodePlayTests.Parent(Asset(both), [at]), "middle");
        Copies("In a placed effect", EffectNodePlayTests.Parent(middle), 1, 0);
        Copies("Twice in a placed effect", EffectNodePlayTests.Parent(Asset(EffectNodePlayTests.Parent(Asset(both), [at, at]), "middle")), 2, 1);

        // One ends, the other goes on: its own Push stays, the ended one's is gone.
        var parent = EffectNodePlayTests.Parent(Asset(both), [at, at]);
        var first = parent.Nodes.First(EffectNodeSchema.IsEffect).Id;
        var rest = (Leaf: Values(parent, "Leaf", ends: first), Air: Values(parent, "Air", ends: first));
        Require(rest.Leaf.Count == 1 && rest.Air.Count == 1, "One of two copies ended.");
        Near(rest.Leaf[0], own, "The copy that goes on keeps its Push");
        Near(rest.Air[0], none, "It no longer finds the Push of the copy that ended");

        // The parent's Collect Libera Particles: the placed effect's tagged particles are another effect's.
        foreach (var exclude in new[] { true, false })
        {
            var tagged = Tagged(Reader("Mote", WithField(new GraphSnapshot([], []), Field("WorldFieldPublishAttractor", "Push", [])), "Push",
                ("inside", null), ("distance", null), ("influence", null), ("count", null)), "Mote");
            var around = WithField(EffectNodePlayTests.Parent(Asset(tagged)), WithFlag(Field("WorldFieldCollectParticles", "Near", ["Placed.Mote"], ("radius", 50d)), exclude));
            around = Tagged(Reader("Own", around, "Near", ("inside", null), ("influence", null), ("distance", null), ("count", null)), "Own");
            var count = Values(around, "Own").Single()[0][3];
            Require(count == (exclude ? 2 : 4), $"A parent's Collect with Exclude this effect {exclude}: the placed effect's 2 particles{(exclude ? "" : " and its own 2")}, got {count}.");
        }
    }

    // effect-node.md, Limits: an instance that starts inside a step reads its Fields from the next step on, in an ordinary
    // Spawnable Group as in an Effect node; the root of an effect played alone has them in its first step.
    private static void FirstStep()
    {
        var push = Field("WorldFieldPublishAttractor", "Push", [OwnTag], ("radius", 5d));
        var body = Reader("Leaf", new GraphSnapshot([], []), "Push", ("inside", null), ("distance", null), ("influence", null), ("count", null));
        var effect = WithField(body, push) with { FixedSeed = 1 };
        var model = EffectNodePlayTests.Parent(Asset(effect));
        var (start, placed) = (model.Nodes.Single(node => node.Kind.Value == "OnStart"), model.Nodes.Single(EffectNodeSchema.IsEffect));
        var group = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.SpawnableGroup, "Group", 0, 0, placed.PortType, placed.PortCategory, ChildGraph: body);
        var grouped = WithField(new GraphSnapshot([start, group], [new(start.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false, FixedSeed = 1 }, push);
        double[][] read = [[1, 1, .8, 1], [1, 2, .6, 1]], none = [[0, 5, 0, 0], [0, 5, 0, 0]];
        foreach (var (what, graph, first) in new[] { ("alone", effect, read), ("in an Effect node", model, none), ("in a Spawnable Group", grouped, none) })
        {
            Near(Values(graph, "Leaf", steps: 1).Single(), first, $"A Field in the step of the start, {what}");
            Near(Values(graph, "Leaf", steps: 2).Single(), read, $"A Field in the next step, {what}");
        }
    }

    // The package's byte: 4 (Fields of its own), 8 (they stand at the node's Matrix) only with 4; every other bit is refused, by
    // Core too (SpawnablePackageVersionTests).
    private static void OwnFieldBits(Func<bool, GraphSnapshot> effect)
    {
        var plain = SpawnableGroupPackage.Compile(EffectNodePlayTests.Parent(Asset(new GraphSnapshot([], []))));
        Require(!plain.Templates[0].OwnFields, "A placed effect without Fields and tags has no bit.");
        foreach (var owner in new[] { true, false })
        {
            var package = SpawnableGroupPackage.Compile(EffectNodePlayTests.Parent(Asset(effect(owner))));
            Require(package.Templates.Single() is { OwnFields: true } template && template.FieldsAtMatrix == owner, $"The bits of an effect with a Field (Owner Matrix: {owner}).");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            var without = SpawnableGroupPackageBinary.Serialize(package with { Templates = [package.Templates[0] with { FieldsAtMatrix = !owner }] });
            Require(bytes.Length == without.Length, "The second bit takes no place.");
            var at = Enumerable.Range(0, bytes.Length).Where(index => bytes[index] != without[index]).ToArray();
            Require(at.Length == 1 && bytes[at[0]] == (owner ? 12 : 4) && without[at[0]] == (owner ? 4 : 12), "One byte says it: 4, or 4 and 8.");
            Require(SpawnableGroupPackageBinary.Deserialize(bytes).Templates[0] is { OwnFields: true } read && read.FieldsAtMatrix == owner, "The bits survive the package.");
            foreach (var bits in new byte[] { 0, 8, 16, 20, 128 })
            {
                var wrong = bytes.ToArray();
                wrong[at[0]] = bits;
                Expect(() => SpawnableGroupPackageBinary.Deserialize(wrong), "Invalid template life metadata.");
            }
        }
        // #396: an effect with a Field, which only holds an effect that reads its owner. With a Matrix wired to that one, the
        // effect around it stands at the world origin, as alone; without, its owner is the one that is read.
        double[] outside = [4, 2, -3], inside = [40, 0, 0];
        foreach (var wired in new[] { true, false })
        {
            var (field, holds) = (effect(false), EffectNodePlayTests.Parent(Asset(effect(true), "inner"), wired ? [inside] : null));
            var around = field with { Nodes = [.. field.Nodes, .. holds.Nodes], Connections = [.. field.Connections, .. holds.Connections], AutoDestroyWhenIdle = false };
            var model = EffectNodePlayTests.Parent(Asset(around), [outside]);
            var container = model.Nodes.Single(EffectNodeSchema.IsEffect).Id;
            var origins = new Dictionary<bool, double[]>();
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(model), PreviewNativeLibrary.ResolveLibraryPath());
            for (var step = 0; step < 3; step++) session.Advance(step * .1, step == 0 ? 0 : .1);
            foreach (var instance in session.ActiveInstances)
            {
                var origin = new double[3];
                Require(session.FieldOrigin(instance.Container, instance.Instance, origin) == 0, "An instance's Fields have a place.");
                origins[instance.Container == container] = origin;
            }
            Require(origins.Count == 2 && origins[true].SequenceEqual(wired ? [0, 0, 0] : outside) && origins[false].SequenceEqual(wired ? inside : outside),
                $"An effect with a Field around an effect with a Matrix (wired: {wired}): the Fields stand at {string.Join(" / ", origins.Select(item => string.Join(", ", item.Value)))}.");
        }
    }

    // A second system at the same place that reads what other effects publish with the tag.
    private static GraphSnapshot Collecting(GraphSnapshot effect) => OwnerPlaced(Reader("Air", WithField(effect, WithFlag(Field("WorldFieldCollectFields", "Others", [OwnTag]), true)),
        "Others", ("inside", null), ("count", null), ("distance", null), ("influence", null))) with { FixedSeed = 1 };

    private static GraphNodeSnapshot WithFlag(GraphNodeSnapshot field, bool excludeSelf) =>
        field with { Parameters = [.. field.Parameters!, Parameter("excludeSelf", "bool", excludeSelf)] };

    private static GraphSnapshot Tagged(GraphSnapshot graph, string system) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Name == system ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Placed.Mote"]) } : node)]
    };

    private static EffectNodeAssets.LoadedEffect Asset(GraphSnapshot effect, string name = "placed") => new(Path.GetFullPath(name + ".lfxproj"), effect, "1", []);

    /// <summary>The colour that a system's particles have after some steps, by instance in the order of their start.</summary>
    private static List<double[][]> Values(GraphSnapshot graph, string system, double[]? owner = null, int steps = 5, Guid? ends = null,
        Action<EditorNativeHostSession>? first = null, int? end = null)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var session = new EditorNativeHostSession(package, PreviewNativeLibrary.ResolveLibraryPath());
        if (owner is not null && package.GameIoPorts.Any(port => port.Kind == GameIoPortKind.OwnerMatrix))
            session.StartAt([1, 0, 0, owner[0], 0, 1, 0, owner[1], 0, 0, 1, owner[2]], atOwner: true);
        for (var step = 0; step < steps; step++)
        {
            session.Advance(step * .1, step == 0 ? 0 : .1);
            if (step == 0) first?.Invoke(session);
        }
        if (end is { } index) ends = session.ActiveInstances.ElementAt(index).Container;
        if (ends is { } ended)
        {
            session.ForceTerminate(ended, session.ActiveInstances.Single(item => item.Container == ended).Instance);
            for (var step = steps; step < steps + 3; step++) session.Advance(step * .1, .1);
        }
        var ids = new List<Guid>();
        void Visit(GraphSnapshot current)
        {
            foreach (var node in current.Nodes)
                if (node.Name == system) ids.Add(node.Id);
                else if (node.ChildGraph is { } child) Visit(child);
        }
        Visit(graph);
        return [.. session.ActiveInstances.Prepend((Guid.Empty, 0ul)).SelectMany(scope => ids.Select(id => session.CpuParticles(scope.Item1, scope.Item2, id)))
            .Where(found => found.Count != 0).Select(found => found.Select(particle => particle[3..]).ToArray())];
    }

    private static void Near(double[][] values, double[][] expected, string what) =>
        Require(values.Length == expected.Length && values.Zip(expected).All(pair => pair.Second.Zip(pair.First).All(lane => Math.Abs(lane.First - lane.Second) < 1e-4)),
            $"{what}: expected {Show(expected)}, got {Show(values)}.");

    private static string Show(double[][] values) => string.Join(" ", values.Select(lanes => $"({string.Join(", ", lanes.Select(lane => lane.ToString("0.####")))})"));
}
