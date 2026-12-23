using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

using LiberaFx.Tests;

// #377: a bundled effect looks the same in an Effect node as alone. For two seconds, the CPU particles of every scope of the
// effect: as many, and in the same place in the world, with the owner turned and away from the origin, and twice in one parent.
// GPU particles run in the engines only; an effect without CPU particles is counted apart. A system placed by its Draw Matrix
// is compared in its own space.
internal static class EffectNodePlayTests
{
    private static readonly int[] Steps = [30, 60, 90, 120];
    // A quarter turn around Y, away from the origin.
    internal static readonly double[] Away = [0, 0, 1, 30, 0, 1, 0, 2, -1, 0, 0, -20];
    internal static readonly double[][] Places = [[10, 0, 5], [-7, 3, 0]];

    // effect-node.md, Limits: a placed effect reads its Fields one step after its start, so particles born in the first step on a
    // topology of what a Field remembers differ from the effect alone. Its copies are still compared with each other.
    private static readonly string[] LateTopology = ["CpuPointSetFieldTopology"];

    /// <summary>How many particles there are, their middle and how far they spread on each axis.</summary>
    internal sealed record Cloud(int Count, double[] Middle, double[] Spread)
    {
        public static Cloud Of(IReadOnlyCollection<double[]> points)
        {
            double Average(Func<double[], double> value) => points.Count == 0 ? 0 : points.Average(value);
            double[] middle = [Average(p => p[0]), Average(p => p[1]), Average(p => p[2])];
            return new(points.Count, middle, [.. middle.Select((at, axis) => Math.Sqrt(Average(p => (p[axis] - at) * (p[axis] - at))))]);
        }

        // Another order of the same float operations.
        public bool Is(Cloud other) => Count == other.Count && Middle.Zip(other.Middle).Concat(Spread.Zip(other.Spread))
            .All(pair => Math.Abs(pair.First - pair.Second) <= 2e-3 + 1e-4 * Math.Abs(pair.First));

        public override string ToString() => FormattableString.Invariant(
            $"{Count} at ({Middle[0]:F3}, {Middle[1]:F3}, {Middle[2]:F3}) spread ({Spread[0]:F3}, {Spread[1]:F3}, {Spread[2]:F3})");
    }

    public static void Run(string library)
    {
        var different = new List<string>();
        var (compared, unseen, refused) = (0, 0, 0);
        foreach (var path in Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal))
        {
            var name = Path.GetFileNameWithoutExtension(path);
            if (Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_ONLY") is { Length: > 0 } only && !name.Contains(only, StringComparison.Ordinal)) continue;
            var effect = EffectNodeAssets.Load(path);
            effect = effect with { Root = effect.Root with { WarmupTime = 0, FixedSeed = 1 } };
            GraphSnapshot once, twice, nested;
            bool fields;
            try
            {
                once = Parent(effect);
                twice = Parent(effect, Places);
                nested = Parent(new(Path.GetFullPath("nested.lfxproj"), once, "1", []));
                fields = SpawnableGroupPackage.Compile(once).Templates.Any(template => template.OwnFields);
            }
            catch (Exception exception) when (exception is InvalidDataException) { refused++; continue; } // EffectNodeEndTests knows the reasons
            try
            {
                // #377: the Fields of an effect stand at its origin, so with Fields it starts as in an engine: the origin at the owner.
                var alone = Play(effect.Root, Away, library, fields);
                if (alone.All(cloud => cloud.Count == 0)) unseen++;
                else compared++;
                if (LateTopology.Contains(name)) alone = Play(once, Away, library, fields);
                Compare(name, "in an Effect node", alone, Play(once, Away, library, fields));
                Compare(name, "in a node of a placed effect", alone, Play(nested, Away, library, fields));
                // Both copies together: the sum of the effect alone at either place. With Fields: of one copy at either place, and so
                // far apart that a Collect of one does not reach the other's Fields, as it does for any two effects.
                double[][] places = fields ? [.. Places.Select(place => place.Select(value => value * 100).ToArray())] : Places;
                if (fields) twice = Parent(effect, places);
                var points = places.Select(place => fields ? Points(Parent(effect, [place]), Translation([0, 0, 0]), library)
                    : Points(effect.Root, Translation(place), library)).ToArray();
                Compare(name, "twice in one parent", Steps.Select((_, step) => Cloud.Of([.. points.SelectMany(at => at[step])])).ToArray(),
                    Play(twice, Translation([0, 0, 0]), library));
            }
            catch (Exception exception) when (exception is NativeHostException or InvalidDataException) { different.Add($"{name}: {exception.Message}"); }
        }
        if (different.Count != 0)
            throw new InvalidOperationException($"{different.Count} differences ({compared} effects compared, {unseen} without CPU particles, {refused} cannot be placed):\n" + string.Join("\n", different));
        Console.WriteLine($"Effect node plays passed ({compared} effects look the same alone, in an Effect node away from the origin, in a node of a placed effect and twice; {unseen} have no CPU particles, {refused} cannot be placed).");

        void Compare(string name, string where, Cloud[] alone, Cloud[] inside)
        {
            for (var step = 0; step < Steps.Length; step++)
                if (!alone[step].Is(inside[step]))
                {
                    different.Add($"{name}: step {Steps[step]}, alone {alone[step]}, {where} {inside[step]}");
                    return;
                }
        }
    }

    internal static double[] Translation(double[] at) => [1, 0, 0, at[0], 0, 1, 0, at[1], 0, 0, 1, at[2]];

    /// <summary>An effect that plays <paramref name="effect"/> from its start: once at its own owner, or once at each place.</summary>
    internal static GraphSnapshot Parent(EffectNodeAssets.LoadedEffect effect, double[][]? places = null)
    {
        var start = FinishFixtures.Node("OnStart");
        var each = FinishFixtures.Node("Sequence", FinishFixtures.Parameter("outputs", "int", 2));
        var nodes = new List<GraphNodeSnapshot> { start, each };
        var edges = new List<GraphConnectionSnapshot> { new(start.Id, each.Id, "signal", "then") };
        for (var index = 0; index < (places?.Length ?? 1); index++)
        {
            var node = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
            nodes.Add(node);
            edges.Add(new(each.Id, node.Id, "spawn", "then_" + index));
            if (places is null) continue;
            var place = FinishFixtures.Node("Transform", FinishFixtures.Parameter("position", "vector3", places[index]));
            nodes.Add(place);
            edges.Add(new(place.Id, node.Id, SpawnableGroupSchema.PortId(EffectNodeSchema.MatrixInput(node.ChildGraph)!.Id), "value"));
        }
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false, FixedSeed = 1 };
    }

    private static Cloud[] Play(GraphSnapshot graph, double[] owner, string library, bool atOwner = false) => [.. Points(graph, owner, library, atOwner).Select(Cloud.Of)];

    /// <summary>The particles of every scope at each of <see cref="Steps"/>.</summary>
    internal static List<double[]>[] Points(GraphSnapshot graph, double[] owner, string library)
    {
        return Points(graph, owner, library, atOwner: false);
    }

    internal static List<double[]>[] Points(GraphSnapshot graph, double[] owner, string library, bool atOwner)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var session = new EditorNativeHostSession(package, library);
        if (package.GameIoPorts.Any(port => port.Kind == GameIoPortKind.OwnerMatrix)) session.StartAt(owner, atOwner);
        var result = new List<List<double[]>>();
        for (var step = 0; step <= Steps[^1]; step++)
        {
            if (session.RootVisible) session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            if (!Steps.Contains(step)) continue;
            result.Add(!session.RootVisible ? [] : [.. session.ActiveInstances.Prepend((Guid.Empty, 0ul)).SelectMany(scope =>
                session.ReadStatistics().SystemList.SelectMany(system => session.CpuParticlePositions(scope.Item1, scope.Item2, system.SystemId)))]);
        }
        return [.. result];
    }
}
