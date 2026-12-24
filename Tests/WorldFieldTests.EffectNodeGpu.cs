using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using Source = LiberaFx.Services.Preview.EditorNativeHostSession.FieldSource;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    private const int NotReady = 7, InvalidHandle = 13;
    private const string PlacedSpark = "Placed.Spark";

    /// <summary>For the engines: a parent whose Crystal counts what a placed effect 2 m away writes to the World Field, but nothing of
    /// its own (Exclude this effect). There, GPU particles stay at the effect's origin, and a CPU Mote .3 m beside them flies off when
    /// the effect's Particle Field of the GPU particles reaches it. So at the end the Crystal counts 1 particle, 2 m away, only if the
    /// engine names the scope of both sources and moves the box of the Particle Field to the placed effect.</summary>
    internal static GraphSnapshot PlacedGpuFixture()
    {
        var gpu = GpuKi();
        gpu = gpu with { Nodes = [.. gpu.Nodes.Select(node => GraphLayers.IsLayer(node.Kind) ? node with { Parameters = GraphLayers.WithTags(node.Parameters, [PlacedSpark]) } : node)] };
        var crowd = Kind(WorldFieldTable.GatherKind, "Crowd", ("system", "GpuSparks"), ("channel", 0d), ("extent", new[] { 4d, 4, 4 }), ("cell", 1d), ("fullDensity", .05));
        var mote = System("Mote", (_, output, nodes, edges) =>
        {
            var place = Node("AddVector3", Parameter("b", "vector3", new[] { .3, 0, 0 }));
            nodes.Add(place);
            edges.Add(new(place.Id, output.Id, "position"));
        }, (_, output, nodes, edges) =>
        {
            var self = Node("CpuParticleAttributesInput");
            var read = Node("CpuParticleWorldField", Parameter("field", "string", "Crowd"));
            var wide = Node("ScalarToVector3");
            var kick = Node("MultiplyVector3", Parameter("b", "vector3", new[] { 0d, 1000, 0 }));
            var velocity = Node("AddVector3");
            var move = Node("CpuParticleIntegrateMotion", Parameter("acceleration", "vector3", new[] { 0d, 0, 0 }));
            nodes.AddRange([self, read, wide, kick, velocity, move]);
            edges.AddRange([new(read.Id, wide.Id, "a", "influence"), new(wide.Id, kick.Id, "a"), new(self.Id, velocity.Id, "a", "velocity"), new(kick.Id, velocity.Id, "b"),
                new(self.Id, move.Id, "position", "position"), new(velocity.Id, move.Id, "velocity"), new(self.Id, move.Id, "delta", "stepDelta"),
                new(move.Id, output.Id, "position", "position"), new(move.Id, output.Id, "velocity", "velocity")]);
        });
        var effect = OwnerPlaced(Staying(WithField(gpu with { Nodes = [.. gpu.Nodes, mote] }, crowd))).Alike();
        var near = WithFlag(Field("WorldFieldCollectParticles", "Ki", ["Placed"], ("radius", 4.5d)), excludeSelf: true);
        var crystal = Staying(Crystal()).Nodes.Single(node => node.Name == "Crystal");
        var parent = WithField(EffectNodePlayTests.Parent(Asset(effect), [[2, 0, 0]]), near);
        // Far off, two copies of a flash that is over at once: one within the frame it starts in, one after a frame or two. The engine
        // must take both without an error: it hands over no source of an instance that has ended.
        var delay = Node("Delay", Parameter("seconds", "float", .02));
        var over = WithField(GpuKi("0.001"), crowd);
        var flashes = new[] { .001, .03 }.Select((life, index) => EffectNodePlayTests.Parent(Asset((OwnerPlaced(over with
        {
            Nodes = [.. over.Nodes, Node("LifeTime", Parameter("seconds", "float", life))]
        })).Alike()), [[0, 1000 + index * 100, 0]])).ToArray();
        var both = Node("Sequence", Parameter("outputs", "int", 2));
        var nodes = new List<GraphNodeSnapshot>([.. parent.Nodes, crystal, delay, both]);
        var edges = new List<GraphConnectionSnapshot>([.. parent.Connections, new(delay.Id, both.Id, "signal", "then"),
            new(parent.Nodes.Single(node => node.Kind.Value == "Sequence").Id, delay.Id, "signal", "then_1")]);
        foreach (var (flash, index) in flashes.Select((flash, index) => (flash, index)))
        {
            var own = flash.Nodes.Single(node => node.Kind.Value == "OnStart").Id;
            nodes.AddRange(flash.Nodes.Where(node => node.Id != own));
            edges.AddRange(flash.Connections.Select(edge => edge.SourceNodeId == own ? edge with { SourceNodeId = both.Id, SourcePortId = "then_" + index } : edge));
        }
        return parent with { Nodes = [.. nodes], Connections = [.. edges] };
    }

    /// <summary>The GPU systems of the fixture's placed effects: the one that is counted, then the flashes'.</summary>
    internal static IEnumerable<Guid> PlacedGpuSystems(GraphSnapshot fixture) => fixture.Nodes.Where(EffectNodeSchema.IsEffect)
        .Select(node => node.ChildGraph!.Nodes.Single(inner => inner.Kind.Value == "GpuParticle").Id);

    /// <summary>For the engines: what the fixture above leaves open. A placed effect 50 m away has a Fluid 2D and a Fluid 3D, and the
    /// parent's Outside, a particle inside both, counts the fluids of other effects there: 2 only if the engine names the
    /// scope of both and hands over where they stand. Another placed effect, 2 m from the parent's Crystal, has GPU particles that step
    /// 1 m aside when they read that they are inside Zone, a Field of their own effect; the parent's Field of that name does not reach
    /// them. So the Crystal finds them 3 m away only if the GPU reads the Fields of the placed effect. The tag is not that of the fixture
    /// above: the engines play both in one world.</summary>
    internal static GraphSnapshot PlacedFluidFixture()
    {
        var fluids = FluidFieldFixture();
        var leaf = fluids.Nodes.Single(node => node.Name == "Leaf").Id;
        // Without an Owner Matrix a fluid stays at the world origin, placed or not.
        fluids = LiberaFx.Services.Samples.SampleOwnerWiring.Wire(fluids with { Nodes = [.. fluids.Nodes.Where(node => node.Id != leaf)], Connections = [.. fluids.Connections.Where(edge => edge.TargetNodeId != leaf)] }, "placed-fluids").Alike();
        var zone = Kind("WorldFieldPublishAttractor", "Zone", ("radius", 1.5), ("strength", 1d));
        var walker = GpuKi(update: """
            @Position = float3(worldField("Zone:inside", float3(0, 0, 0)), 0, 0);
            @Velocity = float3(0, 0, 0);
            """);
        walker = walker with { Nodes = [.. walker.Nodes.Select(node => GraphLayers.IsLayer(node.Kind) ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Walker.Spark"]) } : node)] };
        walker = OwnerPlaced(WithField(walker, zone)).Alike();
        var near = WithFlag(Field("WorldFieldCollectParticles", "Ki", ["Walker"], ("radius", 4.5d)), excludeSelf: true);
        var wet = WithFlag(Field("WorldFieldCollectFluids", "Wet", ["Libera.Ink", "Libera.Smoke"]), excludeSelf: true);
        var graph = EffectNodePlayTests.Parent(Asset(fluids), [[50, 0, 0]]);
        var second = EffectNodePlayTests.Parent(Asset(walker), [[2, 0, 0]]);
        var own = second.Nodes.Single(node => node.Kind.Value == "OnStart").Id;
        var each = second.Nodes.Single(node => node.Kind.Value == "Sequence").Id;
        graph = graph with
        {
            Nodes = [.. graph.Nodes, .. second.Nodes.Where(node => node.Id != own), Staying(Crystal()).Nodes.Single(node => node.Name == "Crystal")],
            Connections = [.. graph.Connections, .. second.Connections.Where(edge => edge.SourceNodeId != own),
                new(graph.Nodes.Single(node => node.Kind.Value == "Sequence").Id, each, "signal", "then_1")]
        };
        // The parent's Zone is small and stands at the Crystal: the placed particles are not in it.
        graph = WithField(WithField(WithField(graph, near), wet), Kind("WorldFieldPublishAttractor", "Zone", ("radius", .5), ("strength", 1d)));
        graph = Staying(Reader("Outside", graph, "Wet", ("influence", null), ("inside", null), ("velocity", "x"), ("count", null)));
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Name == "Outside" ? Moved(node) : node)], AutoDestroyWhenIdle = false };

        // Reader puts its first particle at (1, 0, 0), as the product of (1, 1, 1) and (1, 0, 0): here a sum. Both fluids
        // are 1 m wide; the flat one has its middle at the effect and is 1/64 m thick, the other has a corner there: (0.25, 0.25, 0.004) is in both.
        static GraphNodeSnapshot Moved(GraphNodeSnapshot node) => node with
        {
            ChildGraph = node.ChildGraph is not { } child ? null : child with
            {
                Nodes = [.. child.Nodes.Select(inner => inner.Kind.Value != "MultiplyVector3" ? Moved(inner)
                    : Node("AddVector3", Parameter("b", "vector3", new[] { 49.25, -.75, -.996 })) with { Id = inner.Id })]
            }
        };
    }

    /// <summary>#377: what a placed effect's GPU particles and fluids give to Fields is that effect's, when the engine says so.
    /// The test plays the engine: it hands points and grids over.</summary>
    private static void PlacedGpuSources()
    {
        double[] here = [4, 2, -3], there = [40, 0, 0];
        // Leaf reads what the effect's own sources and the others' give, Air only the others'.
        var points = Both("WorldFieldCollectParticles", ("radius", 50d));
        void Spark(EditorNativeHostSession session, uint source, double[] at) => session.SetGpuFieldSource(source, ["Placed.Spark"], [at[0], at[1] + 1, at[2]]);
        var fluids = Both("WorldFieldCollectFluids");
        void Smoke(EditorNativeHostSession session, uint source, double[] at) =>
            session.SetFluidFieldSource(source, ["Placed.Spark"], [at[0] - 4, at[1] - 4, at[2] - 4], [8, 8, 8], [1, 0, 0, FluidCell(.5f)]);
        foreach (var (what, effect, kind, hand) in new (string, GraphSnapshot, Source, Action<EditorNativeHostSession, uint, double[]>)[]
                 { ("GPU points", points, Source.GpuPoints, Spark), ("A fluid", fluids, Source.Fluid, Smoke) })
        {
            var alone = Play(effect, here, session => Hand(session, here, 0, scoped: true));
            Require(alone is [{ Leaf: 1, Air: 0 }], $"{what}, alone: the effect's own source, got {Counts(alone)}.");
            var one = Play(EffectNodePlayTests.Parent(Asset(effect), [here]), null, session => Hand(session, here, 0, scoped: true));
            Require(one is [{ Leaf: 1, Air: 0 }], $"{what}, placed: as alone, got {Counts(one)}.");
            // Without the call it is the parent's, as with an engine that does not know placed effects.
            var unknown = Play(EffectNodePlayTests.Parent(Asset(effect), [here]), null, session => Hand(session, here, 0, scoped: false));
            Require(unknown is [{ Leaf: 1, Air: 1 }], $"{what} without a scope is another effect's, got {Counts(unknown)}.");
            var two = Play(EffectNodePlayTests.Parent(Asset(effect), [here, here]), null, session => { Hand(session, here, 0, true); Hand(session, here, 1, true); });
            Require(two is [{ Leaf: 2, Air: 1 }, { Leaf: 2, Air: 1 }], $"{what} of two copies: each has its own and finds the other's, got {Counts(two)}.");
            // An id that is used again starts without the scope that it had.
            var again = Play(EffectNodePlayTests.Parent(Asset(effect), [here, here]), null, session =>
            {
                Hand(session, here, 0, true);
                if (kind == Source.Fluid) session.SetFluidFieldSource(7, [], [], [], [0, 0, 0, 0]);
                else session.SetGpuFieldSource(7, []);
                Hand(session, here, 0, false);
            });
            Require(again.All(item => item is { Leaf: 1, Air: 1 }), $"{what}: a removed source takes its scope with it, got {Counts(again)}.");
            // The instance ends before its source is removed: the source is not given to the copy that goes on, or to the parent.
            var ended = Play(EffectNodePlayTests.Parent(Asset(effect), [here, here]), null, session => Hand(session, here, 0, true), end: 0);
            Require(ended is [{ Leaf: 1, Air: 1 }], $"{what} whose copy ended stays another effect's until it is removed, got {Counts(ended)}.");

            void Hand(EditorNativeHostSession session, double[] at, int copy, bool scoped)
            {
                var source = (uint)(7 + copy);
                var (container, instance) = Scopes(session).ElementAtOrDefault(copy);
                Require(session.SetFieldSourceScope(kind, source, container, instance) == NotReady, "A source must be registered before it has a scope.");
                hand(session, source, at);
                if (scoped) Require(session.SetFieldSourceScope(kind, source, container, instance) == 0, "The scope is taken.");
                Require(session.SetFieldSourceScope(kind, source, Guid.NewGuid(), 1) == InvalidHandle, "An instance that is not alive is no scope.");
            }
        }

        // A Particle Field: the grid goes to the row of its own effect, whose box stands where that effect started.
        var gather = Kind(WorldFieldTable.GatherKind, "Crowd", ("system", "Dust"), ("channel", 0d), ("extent", new[] { 4d, 4, 4 }), ("cell", 1d), ("fullDensity", 1d));
        var crowd = Reader("Leaf", Fields([gather]), "Crowd", ("influence", null), ("count", null), ("force", "x"), ("force", "y"));
        crowd = OwnerPlaced(crowd with { Nodes = [.. crowd.Nodes, GpuSparks("Dust")] }).Alike();
        var copies = SpawnableGroupPackage.Compile(EffectNodePlayTests.Parent(Asset(crowd), [here, there]));
        Require(copies.Templates.All(template => template.OwnFields), "An effect with a Particle Field over GPU particles has Fields of its own.");
        var read = Values(EffectNodePlayTests.Parent(Asset(crowd), [here, there]), "Leaf", first: session =>
        {
            var origin = new double[3];
            Require(session.FieldOrigin(Guid.Empty, 0, origin) == 0 && origin.All(value => value == 0), "The root's Fields stand at the effect's origin.");
            Require(session.FieldOrigin(Guid.NewGuid(), 1, origin) == InvalidHandle, "An instance that is not alive has no Fields.");
            var scopes = Scopes(session);
            for (var index = 0; index < scopes.Count; index++)
            {
                var (container, instance) = scopes[index];
                Require(session.FieldOrigin(container, instance, origin) == 0 && origin.SequenceEqual(index == 0 ? here : there),
                    $"The Fields of copy {index} stand where it started, got {string.Join(", ", origin)}.");
                // Every cell a quarter full in the first copy, three quarters in the second.
                session.SetParticleFieldSource((uint)index, 0, [8, 8, 8], [.. Enumerable.Range(0, 8 * 8 * 8 * 4).Select(word => word % 4 != 0 ? 0u : index == 0 ? 8192u : 24576u)]);
                Require(session.SetFieldSourceScope(Source.ParticleGrid, (uint)index, container, instance) == 0, "A grid has a scope.");
            }
        });
        Require(read.Count == 2 && Math.Abs(read[0][0][0] - .25) < 1e-4 && Math.Abs(read[1][0][0] - .75) < 1e-4,
            $"Each copy reads the grid of its own particles, got {string.Join(" / ", read.Select(Show))}.");

        // The fixture of the engines (gpu-field-placed.txt), here with the source and the grid that an engine reads back.
        foreach (var (points2, grid, count) in new[] { (true, true, 1), (false, true, 0), (true, false, 2) })
        {
            EditorNativeHostSession? played = null;
            var seen = Values(PlacedGpuFixture(), "Crystal", steps: 20, first: session =>
            {
                played = session;
                var (container, instance) = Scopes(session).Single();
                session.SetGpuFieldSource(1, [PlacedSpark], 2, 0, 0);
                if (points2) Require(session.SetFieldSourceScope(Source.GpuPoints, 1, container, instance) == 0, "The points have a scope.");
                session.SetParticleFieldSource(1, 0, [8, 8, 8], [.. Enumerable.Range(0, 8 * 8 * 8 * 4).Select(word => word % 4 == 0 ? 32768u : 0u)]);
                if (grid) Require(session.SetFieldSourceScope(Source.ParticleGrid, 1, container, instance) == 0, "The grid has a scope.");
            }).Single()[0];
            Require(seen[3] == count && (count != 1 || Math.Abs(seen[2] - 2) < 1e-4),
                $"The engines' fixture (points {points2}, grid {grid}): {count} particles stay near, got {string.Join(", ", seen)}.");
            Require(played!.Events.Count(item => item.Kind == 1) == 3 && played.Events.Count(item => item.Kind is 2 or 3) >= 2,
                $"Two flashes start and end, got {string.Join(", ", played.Events.Select(item => (item.Kind, item.Time)))}.");
        }

        // The second fixture (fluid-field-placed.txt): both fluids are another effect's for the parent only with their scope.
        foreach (var scoped in new[] { true, false })
        {
            var seen = Values(PlacedFluidFixture(), "Outside", steps: 20, first: session =>
            {
                var scopes = Scopes(session);
                Require(scopes.Count == 2, $"Two placed effects, got {scopes.Count}.");
                foreach (var (source, tag) in new[] { (1u, "Libera.Ink"), (2u, "Libera.Smoke") })
                {
                    session.SetFluidFieldSource(source, [tag], [46, -4, -4], [8, 8, 8], [1, 0, 0, FluidCell(.5f)]);
                    if (scoped) Require(session.SetFieldSourceScope(Source.Fluid, source, scopes[0].Container, scopes[0].Instance) == 0, "The fluid has a scope.");
                }
            }).Single()[0];
            Require(seen[3] == (scoped ? 2 : 0), $"Outside counts the placed fluids (scoped {scoped}), got {string.Join(", ", seen)}.");
        }
        // Where Zone stands for a reader of the placed effect; the GPU reads the same table.
        var zones = SpawnableGroupPackage.Compile(PlacedFluidFixture());
        Require(zones.Templates.Count(template => template.OwnFields) == 2, "Both placed effects have Fields of their own.");

        GraphSnapshot Both(string kind, params (string, double)[] numbers)
        {
            var graph = Reader("Leaf", WithField(WithField(new GraphSnapshot([], []), WithFlag(Field(kind, "All", ["Placed.Spark"], numbers), false)),
                WithFlag(Field(kind, "Others", ["Placed.Spark"], numbers), true)), "All", ("count", null), ("inside", null), ("distance", null), ("influence", null));
            return OwnerPlaced(Reader("Air", graph, "Others", ("count", null), ("inside", null), ("distance", null), ("influence", null))).Alike();
        }

        List<(double Leaf, double Air)> Play(GraphSnapshot graph, double[]? owner, Action<EditorNativeHostSession> first, int? end = null)
        {
            var (leaf, air) = (Values(graph, "Leaf", owner, first: first, end: end), Values(graph, "Air", owner, first: first, end: end));
            Require(leaf.Count == air.Count, "Both systems play.");
            return [.. leaf.Zip(air, (a, b) => (a[0][0], b[0][0]))];
        }

        static string Counts(IEnumerable<(double Leaf, double Air)> counts) => string.Join(" ", counts);
        static List<(Guid Container, ulong Instance)> Scopes(EditorNativeHostSession session) => [.. session.ActiveInstances.Select(item => (item.Container, item.Instance))];
    }
}
