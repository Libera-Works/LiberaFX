using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

// #534: Point Set nodes in the Effect Graph, a Spawnable Group and an Emission give what the same nodes give in the Update stage of a
// particle at the same step (HostPointSetFixtures), and an effect without them stays as it was.
internal static class HostPointSetTests
{
    private const double Step = 1 / 60.0;

    public static void Run()
    {
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        SameAsParticles(library, 0);
        SameAsParticles(library, 30);  // a frame has no step or one
        SameAsParticles(library, 120); // a frame has two
        AheadAndAtTheEnd(library);
        Unchanged(library);
        SeveralInstances(library);
        PlacedEffect(library);
        MatrixFromLetter(library);
        RandomPicks(library);
        Refusals();
        LiveChanges();
        Console.WriteLine("Point Sets in host graphs: passed.");
    }

    private static void SameAsParticles(string library, int rate)
    {
        var graph = HostPointSetFixtures.Create() with { FixedStepRate = rate };
        using var played = new Played(graph, library);
        for (var frame = 0; frame <= 40; frame++)
        {
            if (frame == 20) played.Hand([1, 2, 3], [4, 5, 6]);
            played.Advance(frame == 31 ? 30 * Step : frame * Step, frame is 0 or 31 ? 0 : Step); // 31: a pause
            Alike(played, $"{rate} steps, frame {frame}");
        }
        Require(played.Seen["wave"].Count > 15 && played.Seen["sweep"].Count > 15 && played.Seen["trail"].Count > 15, "The probes that move do move.");
        Require(played.Seen["letter"].Single()[0] > 1, "The last letter stands to the right of the middle.");
        Require(played.Seen["empty"].Single().SequenceEqual([0d, 0, 0]), "An empty set gives zeros.");
        Require(played.Seen["handed"].Count == 2 && played.Seen["handed"].First().SequenceEqual([0d, 0, 0]) && played.Seen["handed"].Last().SequenceEqual([4d, 5, 6]),
            "Points that the game has not given yet are zeros, then they are its points.");
    }

    // A Warmup runs many steps in the first advance; a finishing effect goes on until its particles are gone.
    private static void AheadAndAtTheEnd(string library)
    {
        using var played = new Played(HostPointSetFixtures.Create() with { WarmupTime = .25 }, library);
        for (var frame = 0; frame <= 20; frame++)
        {
            if (frame == 10) played.Session.Finish(5);
            played.Advance(frame * Step, frame == 0 ? 0 : Step);
            Alike(played, $"after a Warmup, frame {frame}", frame < 10);
        }
    }

    private static void Alike(Played played, string when, bool births = true)
    {
        var (height, letter) = (0.0, 0.0);
        foreach (var (scope, container, instance) in played.Scopes())
            foreach (var probe in HostPointSetFixtures.Probes)
            {
                var particle = played.Session.CpuParticles(container, instance, played.Ids[scope + "." + probe]).Single();
                Require(particle[..3].SequenceEqual(particle[3..6]),
                    $"{when}: {scope}.{probe}: the particle reads ({string.Join(", ", particle[..3])}), its owner ({string.Join(", ", particle[3..6])}).");
                if (scope != "root") continue;
                if (probe == "wave") height = particle[1];
                if (probe == "letter") letter = particle[0];
                if (!played.Seen.TryGetValue(probe, out var seen)) played.Seen[probe] = seen = new(Comparer<double[]>.Create((a, b) => a.AsSpan().SequenceCompareTo(b)));
                seen.Add(particle[..3]);
            }
        var born = played.Session.CpuParticles(Guid.Empty, 0, played.Ids["births"]).Count;
        Require(!births || born == (int)HostPointSetFixtures.Requested(height, letter), $"{when}: {born} particles are born, and the wave of this step asks for {HostPointSetFixtures.Requested(height, letter)}.");
    }

    // The particles of an effect are the same, bit for bit, with and without the nodes in its graphs, and the converter does nothing without them.
    private static void Unchanged(string library)
    {
        var with = HostPointSetFixtures.Create();
        var without = HostPointSetFixtures.Create(host: false);
        var (lowered, table) = HostPointSetLowering.Lower(without, PointSetTable.Empty);
        Require(ReferenceEquals(lowered, without) && ReferenceEquals(table, PointSetTable.Empty), "An effect without the nodes is not touched.");
        using var reads = new Played(with, library);
        using var plain = new Played(without, library);
        for (var frame = 0; frame <= 40; frame++)
            foreach (var played in new[] { reads, plain })
            {
                played.Advance(frame * Step, frame == 0 ? 0 : Step);
                if (played == reads) continue;
                foreach (var ((scope, container, instance), (_, other, otherInstance)) in reads.Scopes().Zip(plain.Scopes()))
                    foreach (var probe in HostPointSetFixtures.Probes)
                        Require(reads.Session.CpuParticles(container, instance, reads.Ids[scope + "." + probe]).Single()[..3].SequenceEqual(
                            plain.Session.CpuParticles(other, otherInstance, plain.Ids[scope + "." + probe]).Single()[..3]), $"Frame {frame}: {scope}.{probe} reads another place when its owner reads one too.");
            }
    }

    // Each instance reads its own sets.
    private static void SeveralInstances(string library)
    {
        using var first = new Played(HostPointSetFixtures.Create("AB"), library);
        using var second = new Played(HostPointSetFixtures.Create("LIBERA"), library);
        for (var frame = 0; frame < 5; frame++)
        {
            if (frame == 2) second.Hand([7, 7, 7], [8, 8, 8]);
            foreach (var played in new[] { first, second })
            {
                played.Advance(frame * Step, frame == 0 ? 0 : Step);
                Alike(played, "several, frame " + frame);
            }
        }
        Require(first.Seen["letter"].Single()[0] < second.Seen["letter"].Single()[0], "The last letter of the longer word stands further to the right.");
        Require(first.Seen["counts"].Single()[0] < second.Seen["counts"].Single()[0], "The longer word has more points.");
        Require(first.Seen["handed"].Count == 1 && second.Seen["handed"].Count == 2, "Only one of them was given points.");
    }

    // An Effect node reads the Point Sets of the effect that it plays, not those of the one it stands in.
    private static void PlacedEffect(string library)
    {
        var parent = EffectNodePlayTests.Parent(new EffectNodeAssets.LoadedEffect(Path.GetFullPath("word.lfxproj"), HostPointSetFixtures.Create(), "1", []));
        var node = parent.Nodes.Single(item => item.ChildGraph is not null);
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(parent), library);
        for (var frame = 0; frame < 10; frame++)
        {
            session.Advance(frame * Step, frame == 0 ? 0 : Step);
            var instance = session.ActiveInstances.First(item => item.Container == node.Id).Instance;
            foreach (var probe in HostPointSetFixtures.Probes)
            {
                var system = node.ChildGraph!.Nodes.Single(item => item.Name == probe).Id;
                var particle = session.CpuParticles(node.Id, instance, system).Single();
                Require(particle[..3].SequenceEqual(particle[3..6]), $"In an Effect node, frame {frame}, {probe}: ({string.Join(", ", particle)}).");
            }
        }
    }

    // The use that the node reference promises: the place of a letter builds a Matrix, and an emitter stands there.
    private static void MatrixFromLetter(string library)
    {
        foreach (var text in new[] { "AB", "LIBERA" })
        {
            var graph = HostPointSetFixtures.Create(text);
            var nodes = graph.Nodes.ToList();
            var edges = graph.Connections.ToList();
            var there = HostPointSetFixtures.Read("letter", nodes, edges);
            var place = Node("Transform");
            var child = CpuParticleSchema.CreateChild(Node("CpuParticle").Kind);
            var robot = Node("CpuParticle", Parameter("capacity", "int", 1)) with { Name = "robot" };
            robot = robot with { ChildGraph = child with { Nodes = [.. child.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind)), ParticleEmission.Create(robot.Id, 0, 1)] } };
            nodes.AddRange([place, robot]);
            edges.AddRange([there with { TargetNodeId = place.Id, TargetPortId = "position" }, new(place.Id, robot.Id, "emitterMatrix", "value")]);
            using var played = new Played(graph with { Nodes = nodes, Connections = edges }, library);
            played.Advance(0, 0);
            var letter = played.Session.CpuParticles(Guid.Empty, 0, played.Ids["root.letter"]).Single();
            var stands = played.Session.CpuParticles(Guid.Empty, 0, robot.Id).Single();
            Require(letter[..3].Zip(stands).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5), $"{text}: the emitter stands at ({string.Join(", ", stands[..3])}), the letter at ({string.Join(", ", letter[..3])}).");
        }
    }

    // Without an Index the effect picks one place for the whole play, by the seed of the instance and the Random stream.
    private static void RandomPicks(string library)
    {
        var graph = HostPointSetFixtures.Create();
        var edges = graph.Connections.ToList();
        var probes = graph.Nodes.Where(node => node.Name is "letter" or "wave" or "curve").ToArray();
        var nodes = graph.Nodes.ToList();
        for (var stream = 0; stream < probes.Length; stream++)
        {
            var sample = Node("PointSetSample", Parameter("pointSet", "string", HostPointSetFixtures.Word), Parameter("domain", "string", "vertex"), Parameter("stream", "int", stream));
            var read = Node("PointSetRead");
            nodes.AddRange([sample, read]);
            var wire = edges.FindIndex(edge => edge.TargetNodeId == probes[stream].Id);
            edges[wire] = edges[wire] with { SourceNodeId = read.Id, SourcePortId = "Position" };
            edges.Add(new(sample.Id, read.Id, "location", "location"));
        }
        var package = SpawnableGroupPackage.Compile(graph with { Nodes = nodes, Connections = edges });
        var picked = Play();
        Require(picked.Distinct().Count() == picked.Length, "Every Random stream has a place of its own.");
        Require(picked.SequenceEqual(Play()), "Another play with the same seed picks the same places.");

        string[] Play()
        {
            using var session = new EditorNativeHostSession(package, library);
            string[]? first = null;
            for (var frame = 0; frame < 4; frame++)
            {
                session.Advance(frame * Step, frame == 0 ? 0 : Step);
                var now = probes.Select(probe => string.Join(", ", session.CpuParticles(Guid.Empty, 0, probe.Id).Single()[3..6])).ToArray();
                Require((first ??= now).SequenceEqual(now), "The place stays for the whole play.");
            }
            return first!;
        }
    }

    // What cannot be there says what to do instead.
    private static void Refusals()
    {
        GraphSnapshot With(params NodeParameterSnapshot[] values)
        {
            var graph = HostPointSetFixtures.Create();
            return graph with { Nodes = [.. graph.Nodes, Node("PointSetSample", values)] };
        }
        Refused(With(Parameter("pointSet", "string", ParticleSamples.CurvePointSet), Parameter("domain", "string", "uniform")), "this graph has no particles");
        Refused(With(Parameter("pointSet", "string", "No such set")), "'No such set' is not in the Attribute Graph");
        Refused(With(), "needs a Point Set");

        static void Refused(GraphSnapshot graph, string why)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (InvalidDataException error)
            {
                Require(error.Message.Contains(why, StringComparison.Ordinal), $"The refusal says '{error.Message}', not '{why}'.");
                return;
            }
            throw new InvalidOperationException($"The export takes a node that it should refuse: {why}.");
        }
    }

    // The editor's live preview: the runtime node has other inputs than the card, so a changed Index is a new compile and not a change of one number.
    private static void LiveChanges()
    {
        var before = HostPointSetFixtures.Create();
        var card = before.Nodes.First(node => node.Kind.Value == "PointSetSample");
        var after = before with { Nodes = [.. before.Nodes.Select(node => node.Id != card.Id ? node : node with
        {
            Parameters = [.. node.Parameters!.Where(item => item.Id != "index"), Parameter("index", "float", 3d)]
        })] };
        Require(!PackageParameterDelta.TryCreatePayload(before, after, 1, out _), "A changed Index compiles the effect again.");
    }

    private sealed class Played : IDisposable
    {
        private readonly nint _library;
        private readonly Guid _child;
        public EditorNativeHostSession Session { get; }
        public Dictionary<string, Guid> Ids { get; }
        public Dictionary<string, SortedSet<double[]>> Seen { get; } = [];

        public Played(GraphSnapshot graph, string library)
        {
            GraphValidator.ValidateDocument(graph);
            Ids = HostPointSetFixtures.Names(graph).Select(line => line.Split(' ')).GroupBy(item => item[0]).ToDictionary(item => item.Key, item => Guid.Parse(item.First()[1]));
            _child = Ids["child"];
            Session = new(SpawnableGroupPackage.Compile(graph), library);
            _library = NativeLibrary.Load(library);
            // The particles of the last step itself, not a mix of the last two (fixed step), so that every value can be compared exactly.
            Require(Marshal.GetDelegateForFunctionPointer<SetInterpolation>(NativeLibrary.GetExport(_library, "libera_spawnable_host_set_render_interpolation"))(Session.Handle, 0) == 0,
                "The host reads its last step.");
        }

        public void Advance(double time, double delta) => Session.Advance(time, delta);

        public IEnumerable<(string Name, Guid Container, ulong Instance)> Scopes()
        {
            yield return ("root", Guid.Empty, 0);
            yield return ("child", _child, Session.ActiveInstances.Single(item => item.Container == _child).Instance);
        }

        // What an engine gives for the name of the External Points: positions, in metres.
        public void Hand(params double[][] points)
        {
            var vertices = new float[points.Length * 18];
            for (var point = 0; point < points.Length; point++)
            {
                for (var lane = 0; lane < 3; lane++) vertices[point * 18 + lane] = (float)points[point][lane];
                vertices[point * 18 + 4] = vertices[point * 18 + 6] = vertices[point * 18 + 9] = 1;
                for (var lane = 14; lane < 18; lane++) vertices[point * 18 + lane] = 1;
            }
            var result = Marshal.GetDelegateForFunctionPointer<SetPoints>(NativeLibrary.GetExport(_library, "libera_spawnable_host_set_point_set_points"))(Session.Handle, "Hits", vertices, (uint)points.Length);
            Require(result == 0, $"The host does not take the points ({result}).");
        }

        public void Dispose()
        {
            Session.Dispose();
            NativeLibrary.Free(_library);
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetInterpolation(ulong host, int on);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetPoints(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot, float[] vertices, uint count);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
