using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

using LiberaFx.Tests;

// #377: a bundled effect looks the same in an Effect node as alone. For two seconds, the CPU particles of every scope of the
// effect: as many, and in the same place in the world, with the owner turned and away from the origin, and twice in one parent.
// #396: also when its formulas and shapes never read the Matrix. A place is where the engine draws: the Draw Matrix x the position,
// counted from the effect's origin. GPU particles run in the engines only; an effect without CPU particles is counted apart.
internal static class EffectNodePlayTests
{
    private static readonly int[] Steps = [30, 60, 90, 120];
    // A quarter turn around Y, away from the origin.
    internal static readonly double[] Away = [0, 0, 1, 30, 0, 1, 0, 2, -1, 0, 0, -20];
    // Far from the parent, turned around X and half as large again.
    private static readonly double[] Far = [1.5, 0, 0, 100, 0, 0, -1.5, -30, 0, 1.5, 0, 60];
    internal static readonly double[][] Places = [[10, 0, 5], [-7, 3, 0]];

    // effect-node.md, Limits: a placed effect reads its Fields one step after its start, so particles born in the first step on a
    // topology of what a Field remembers differ from the effect alone. Its copies are still compared with each other.
    internal static readonly string[] LateTopology = ["CpuPointSetTopology"];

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

    private const int Parts = 3;

    /// <summary>The bundled effects of one part; the parts together are all of them (#649: one suite of four minutes was as long as a whole run).</summary>
    internal static IEnumerable<string> Samples(int part) =>
        Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal).Where((_, index) => index % Parts == part);

    public static void Run(string library, int part)
    {
        var different = new List<string>();
        var (compared, unseen, refused) = (0, 0, 0);
        foreach (var path in Samples(part))
        {
            var name = Path.GetFileNameWithoutExtension(path);
            if (Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_ONLY") is { Length: > 0 } only && !name.Contains(only, StringComparison.Ordinal)) continue;
            var effect = EffectNodeAssets.Load(path);
            effect = effect with { Root = WithoutChance(effect.Root with { WarmupTime = 0 }).Alike() };
            GraphSnapshot once, twice, nested, far, farFromOwner, nestedFar;
            bool fields;
            try
            {
                once = Parent(effect);
                twice = Parent(effect, Places);
                nested = Parent(new(Path.GetFullPath("nested.lfxproj"), once, "1", []));
                far = At(effect, Far);
                farFromOwner = At(effect, Far, fromOwner: true);
                nestedFar = At(new(Path.GetFullPath("nested.lfxproj"), far, "2", []), Away);
                fields = SpawnableGroupPackage.Compile(once).Templates.Any(template => template.OwnFields);
            }
            catch (InvalidDataException) { refused++; continue; } // EffectNodeEndTests knows the reasons
            try
            {
                GraphValidator.Validate(once); // the editor checks the graph with the effects' content on Undo, for example
                var alone = Play(effect.Root, Away, library);
                if (alone.All(cloud => cloud.Count == 0)) unseen++;
                else compared++;
                var late = LateTopology.Contains(name);
                if (late) alone = Play(once, Away, library);
                Compare(name, "in an Effect node", alone, Play(once, Away, library));
                Compare(name, "in a node of a placed effect", alone, Play(nested, Away, library));
                // Points of the game do not move with the node (PointsOfTheGame).
                if (PointSetTable.ReadsGivenPoints(effect.Root)) continue;
                Cloud[] Alone(double[] place) => late ? Play(once, place, library) : Play(effect.Root, place, library);
                Compare(name, "far from the parent, turned and scaled", Alone(Far), Play(far, Away, library));
                Compare(name, "far from a parent that is turned", Alone(Product(Away, Far)), Play(farFromOwner, Away, library));
                // The effect in between never reads its owner, so it stands at the world origin.
                Compare(name, "far away in a placed effect", Alone(Far), Play(nestedFar, Away, library));
                // Both copies together: the sum of the effect alone at either place. With Fields so far
                // apart that a Collect of one does not reach the other's Fields, as it does for any two effects.
                double[][] places = fields ? [.. Places.Select(place => place.Select(value => value * 100).ToArray())] : Places;
                if (fields) twice = Parent(effect, places);
                var points = places.Select(place => late ? Points(Parent(effect, [place]), Translation([0, 0, 0]), library)
                    : Points(effect.Root, Translation(place), library)).ToArray();
                Compare(name, "twice in one parent", Steps.Select((_, step) => Cloud.Of([.. points.SelectMany(at => at[step])])).ToArray(),
                    Play(twice, Translation([0, 0, 0]), library));
            }
            catch (Exception exception) when (exception is NativeHostException or InvalidDataException) { different.Add($"{name}: {exception.Message}"); }
        }
        EffectNodeLateTests.Run(library, different, part);
        if (part == 0)
        {
            EffectNodeLateTests.Hints(different);
            PointsOfTheGame(library, different);
            TaggedPointSet();
            Unwired(different);
        }
        if (different.Count != 0)
            throw new InvalidOperationException($"{different.Count} differences ({compared} effects compared, {unseen} without CPU particles, {refused} cannot be placed):\n" + string.Join("\n", different));
        Console.WriteLine($"Effect node plays, part {part + 1} of {Parts}, passed ({compared} effects look the same alone, in an Effect node away from the origin, in a node of a placed effect and twice; {unseen} have no CPU particles, {refused} cannot be placed).");

        // An unconnected Emitter Matrix is the world origin (WorldOriginLowering), also when the runtime puts the Point Set at the
        // owner because it is tagged.
        void TaggedPointSet()
        {
            var alone = Play(WithoutOwner(false), Far, library);
            if (alone.All(cloud => cloud.Count == 0)) different.Add("CpuMeshSurface without Owner Matrix has no particles");
            Compare("CpuMeshSurface without Owner Matrix", "alone with its Point Set tagged (#414)", alone, Play(WithoutOwner(true), Far, library));
            foreach (var tagged in new[] { false, true })
                Compare("CpuMeshSurface without Owner Matrix" + (tagged ? ", its Point Set tagged" : ""), "in an Effect node", alone,
                    Play(At(new(Path.GetFullPath("tagged.lfxproj"), WithoutOwner(tagged), "4", []), Far), Away, library));
        }

        static GraphSnapshot WithoutOwner(bool tagged)
        {
            var sample = ParticleSamples.Create("CpuMeshSurface");
            var owners = sample.Nodes.Where(node => OwnerMatrixLowering.IsNode(node.Kind)).Select(node => node.Id).ToHashSet();
            return (sample with
            {
                WarmupTime = 0,
                Connections = [.. sample.Connections.Where(edge => !owners.Contains(edge.SourceNodeId))],
                Nodes = [.. sample.Nodes.Where(node => !owners.Contains(node.Id)).Select(node => !tagged || node.Kind != GraphLayers.AttributeKind ? node : node with
                {
                    ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(item => item.Kind.Value == PointSetTable.OutputKind ? item with { Parameters = GraphLayers.WithTags(item.Parameters, ["Ki"]) } : item)] }
                })]
            }).Alike();
        }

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

    // A Random node of the effect itself (the angle of CpuWaterMagic and CpuToonSmoke), or in a group of a particle's stage, draws its
    // number from its id too, and a placed effect has ids of its own, so that two copies differ. Here these give their lower end.
    internal static GraphSnapshot WithoutChance(GraphSnapshot graph, bool own = true) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node =>
            node.ChildGraph is { } child ? node with { ChildGraph = WithoutChance(child, node.Kind == GraphNodeKind.GraphGroup) }
            : own && node.Kind.Value == "RandomFloat" && node.Parameters?.FirstOrDefault(value => value.Id == "min") is { } low
                ? node with { Parameters = [.. node.Parameters.Select(value => value.Id == "max" ? value with { Value = low.Value } : value)] } : node)]
    };

    // Every bundled effect without the wires of its Draw and Emitter Matrices: what compiles alone also compiles in an Effect
    // node, and in one of a placed effect. So this does not hang on how the samples happen to be wired today.
    private static void Unwired(List<string> different)
    {
        static GraphSnapshot Cut(GraphSnapshot graph) => graph with
        {
            Connections = [.. graph.Connections.Where(edge => edge.TargetPortId is not ("drawMatrix" or "emitterMatrix"))],
            Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Cut(child) } : node)]
        };
        var compiled = 0;
        foreach (var path in Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal))
        {
            var effect = EffectNodeAssets.Load(path);
            effect = effect with { Root = Cut(effect.Root) };
            try { SpawnableGroupPackage.Compile(effect.Root); }
            catch (InvalidDataException) { continue; }
            try
            {
                var placed = At(effect, Far);
                SpawnableGroupPackage.Compile(placed);
                SpawnableGroupPackage.Compile(At(new(Path.GetFullPath("nested.lfxproj"), placed, "5", []), Far));
                compiled++;
            }
            catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or KeyNotFoundException or ArgumentException)
            {
                different.Add($"{Path.GetFileNameWithoutExtension(path)} without its matrix wires does not compile in an Effect node: {exception.GetType().Name} {exception.Message}");
            }
        }
        if (compiled < 70) different.Add($"Only {compiled} effects without their matrix wires were compiled in an Effect node.");
    }

    // Points of the game are places in its world: BulletHell draws a bullet where the bullet is, wherever its node stands.
    private static void PointsOfTheGame(string library, List<string> different)
    {
        const string name = ParticleSamples.BulletHellName;
        double[][] bullets = [[1, 2, 3], [4, 5, 6], [-7, 8, 9]];
        var vertices = new float[bullets.Length * 18]; // LiberaProceduralModelVertex
        for (var bullet = 0; bullet < bullets.Length; bullet++)
        {
            for (var axis = 0; axis < 3; axis++) vertices[bullet * 18 + axis] = (float)bullets[bullet][axis];
            for (var lane = 14; lane < 18; lane++) vertices[bullet * 18 + lane] = 1;
        }
        var module = NativeLibrary.Load(library);
        try
        {
            var send = Marshal.GetDelegateForFunctionPointer<SetPoints>(NativeLibrary.GetExport(module, "libera_spawnable_host_set_point_set_points"));
            var effect = EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj"));
            var placed = At(effect, Far, fromOwner: true);
            Check("alone", effect.Root);
            Check("in an Effect node far away", At(effect, Far));
            Check("in an Effect node far from its parent", placed);
            // The effect in between has a place of its own.
            Check("in a node of an effect that is placed far away", At(new(Path.GetFullPath("nested.lfxproj"), placed, "3", []), Far));

            void Check(string where, GraphSnapshot graph)
            {
                var drawn = Points(graph, Translation([0, 0, 0]), library, host =>
                {
                    if (send(host, ParticleSamples.BulletHellSlot, vertices, (uint)bullets.Length) != 0) throw new InvalidOperationException($"{name}: the host takes no bullets {where}.");
                }, [30])[0];
                bool At(double[] point, double[] bullet) => point.Zip(bullet).All(pair => Math.Abs(pair.First - pair.Second) < 1e-3);
                if (!bullets.All(bullet => drawn.Any(point => At(point, bullet))) || drawn.Any(point => !bullets.Any(bullet => At(point, bullet))))
                    different.Add($"{name}: {where}, its particles are not at the bullets: {Cloud.Of(drawn)}");
            }
        }
        finally { NativeLibrary.Free(module); }
    }

    private static void SetCamera(ulong host, string library)
    {
        var module = NativeLibrary.Load(library);
        try
        {
            var set = Marshal.GetDelegateForFunctionPointer<SetProperty>(NativeLibrary.GetExport(module, "libera_spawnable_host_set_game_property"));
            if (set(host, GameIoSchema.CurrentCameraProperty, [1, 0, 0, 3, 0, 1, 0, 2, 0, 0, 1, -5, 0, 0, 0, 1], 16) != 0) throw new InvalidOperationException("The camera is not taken.");
        }
        finally { NativeLibrary.Free(module); }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetPoints(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot, float[] vertices, uint count);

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
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false }.Alike();
    }

    /// <summary>An effect that plays <paramref name="effect"/> at a place in the world, or counted from its own owner.</summary>
    internal static GraphSnapshot At(EffectNodeAssets.LoadedEffect effect, double[] place, bool fromOwner = false)
    {
        var parent = Parent(effect);
        var node = parent.Nodes.Single(item => item.ChildGraph is not null);
        var nodes = parent.Nodes.ToList();
        var edges = parent.Connections.ToList();
        var matrix = FinishFixtures.Node("MatrixCompose", [.. Enumerable.Range(0, 3).Select(row => FinishFixtures.Parameter("row" + row, "vector4", place[(row * 4)..(row * 4 + 4)]))]);
        nodes.Add(matrix);
        if (fromOwner)
        {
            var owner = FinishFixtures.Node("OwnerMatrix");
            var product = FinishFixtures.Node("MatrixMultiply");
            nodes.AddRange([owner, product]);
            edges.AddRange([new(owner.Id, product.Id, "parent", "value"), new(matrix.Id, product.Id, "local", "value")]);
            matrix = product;
        }
        edges.Add(new(matrix.Id, node.Id, SpawnableGroupSchema.PortId(EffectNodeSchema.MatrixInput(node.ChildGraph)!.Id), "value"));
        return parent with { Nodes = nodes, Connections = edges };
    }

    // Of two 3x4 matrices.
    private static double[] Product(double[] a, double[] b) => [.. Enumerable.Range(0, 12).Select(at =>
        Enumerable.Range(0, 3).Sum(k => a[at / 4 * 4 + k] * b[k * 4 + at % 4]) + (at % 4 == 3 ? a[at] : 0))];

    private static Cloud[] Play(GraphSnapshot graph, double[] owner, string library) => [.. Points(graph, owner, library).Select(Cloud.Of)];

    /// <summary>The particles of every scope at each of <see cref="Steps"/>.</summary>
    /// <param name="prepare">What an engine does with the new host before its first step.</param>
    /// <param name="atOwner">False: the effect started at the world origin, and its owner has gone to <paramref name="owner"/>.</param>
    /// <param name="from">The step from which <paramref name="steps"/> count.</param>
    /// <param name="seen">Called at each of the steps, with its index.</param>
    internal static List<double[]>[] Points(GraphSnapshot graph, double[] owner, string library, Action<ulong>? prepare = null, int[]? steps = null, bool atOwner = true,
        int from = 0, Action<EditorNativeHostSession, int>? seen = null)
    {
        steps ??= Steps;
        var package = SpawnableGroupPackage.Compile(graph);
        using var session = new EditorNativeHostSession(package, library);
        // As in an engine: the origin is where the owner is at the start.
        double[] origin = [0, 0, 0];
        if (package.GameIoPorts.Any(port => port.Kind == GameIoPortKind.OwnerMatrix))
        {
            session.StartAt(owner, atOwner);
            if (atOwner) origin = [owner[3], owner[7], owner[11]];
        }
        prepare?.Invoke(session.Host);
        // The camera is in the world, the same for every play.
        if (package.GameIoPorts.Any(port => port.Name == GameIoSchema.CurrentCameraProperty)) SetCamera(session.Host, library);
        IEnumerable<double[]> Drawn(Guid container, ulong instance, Guid system)
        {
            var points = session.CpuParticlePositions(container, instance, system);
            if (points.Count == 0) return points;
            var rows = CpuEmitterMatrixLowering.RowIds(system, "draw").Take(3).Select(row => Row(container, instance, row)).ToArray();
            return points.Select(point => rows[0] is null ? point.Zip(origin, (at, from) => at + from).ToArray()
                : rows.Select((row, axis) => row![0] * point[0] + row[1] * point[1] + row[2] * point[2] + row[3] + origin[axis]).ToArray());
        }
        // Null: the system has no Draw Matrix.
        double[]? Row(Guid container, ulong instance, Guid row)
        {
            try { return [.. (container == Guid.Empty ? session.ReadRoot(row) : session.Read(container, instance, row)).Lanes]; }
            catch (NativeHostException) { return null; }
        }
        var result = new List<List<double[]>>();
        for (var step = 0; step <= from + steps[^1]; step++)
        {
            if (session.RootVisible) session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            if (!steps.Contains(step - from)) continue;
            seen?.Invoke(session, result.Count);
            result.Add(!session.RootVisible ? [] : [.. session.ActiveInstances.Prepend((Guid.Empty, 0ul)).SelectMany(scope =>
                session.ReadStatistics().SystemList.SelectMany(system => Drawn(scope.Item1, scope.Item2, system.SystemId)))]);
        }
        return [.. result];
    }
}
