using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static SystemSeedTests;

// #416 (docs/design/game-seed.md §6): Random from of a Random node, in the Effect Graph, an Emission, and the stages of a Particle on
// the CPU and the GPU.
internal static class RandomSeedTests
{
    private const uint TakesShared = 131072, TakesTrulyRandom = 1048576;
    private const double Unit = 1 << 20; // Core: kLbNodeSeedSourceUnit

    public static void Run()
    {
        Places();
        Package();
        Fields();
        Play();
        Console.WriteLine("Random from of Random nodes passed.");
    }

    /// <summary>What needs no native library.</summary>
    public static void Places()
    {
        foreach (var kind in new[] { "RandomFloat", "RandomInt", "RandomVector3", "RandomUnitSphere", "RandomInSphere" })
        {
            var random = Node(kind, [Number("nodeSeed", 7), .. Own(SystemSeedSource.Shared)]);
            var lowered = SystemSeedLowering.Lower(new GraphSnapshot([random], []), out _).Nodes.Single();
            Require(Value(lowered) == 3 * Unit + 7 && lowered.Parameters!.All(parameter => parameter.Id != SystemSeedSetting.ParameterId), $"{kind} in the Effect Graph carries its source in its Node Seed.");
        }
        // The choice of the node counts before the one of its system.
        foreach (var (system, own, expected) in new[] { (SystemSeedSource.Effect, SystemSeedSource.TrulyRandom, 2), (SystemSeedSource.TrulyRandom, SystemSeedSource.Fixed, 1),
            (SystemSeedSource.Fixed, SystemSeedSource.Effect, 1), (SystemSeedSource.Effect, SystemSeedSource.Effect, 0) })
        {
            var lowered = SystemSeedLowering.Lower(new GraphSnapshot([SystemSeedTests.System(system, count: own)], []), out _);
            var random = lowered.Nodes.Single().ChildGraph!.Nodes.Single(node => ParticleEmission.IsStage(node.Kind)).ChildGraph!.Nodes.Single(node => node.Kind.Value.Length > 0 && ParticleRandomLowering.IsRandom(node.Kind));
            Require(Value(random) == expected * Unit + 7, $"Emission of a system with {system}, the node {own}: {Value(random)}.");
        }
        // A stage gets the number of the play by a pin, and two nodes with one source share it.
        foreach (var source in new[] { SystemSeedSource.Shared, SystemSeedSource.TrulyRandom })
        {
            var lowered = RandomSeedLowering.Lower(new GraphSnapshot([SystemSeedTests.System(SystemSeedSource.Effect, place: source)], []));
            var made = lowered.Nodes.Single(node => ParticleRandomLowering.IsRandom(node.Kind));
            Require(Value(made) == (int)source * Unit && lowered.Connections.Count(edge => edge.SourceNodeId == made.Id) == 1, $"{source}: one number of the play goes into the stage.");
        }
        Require(RandomSeedLowering.Lower(new GraphSnapshot([SystemSeedTests.System(SystemSeedSource.Effect, place: SystemSeedSource.Fixed)], [])) is { Nodes.Count: 1, Connections.Count: 0 }, "Always the same takes nothing of the play.");
        var plain = new GraphSnapshot([SystemSeedTests.System(SystemSeedSource.TrulyRandom)], []);
        Require(ReferenceEquals(RandomSeedLowering.Lower(plain), plain), "An effect without such a node stays as it is.");
        // A Custom Topology is compiled as a Render Graph: each point has its particle's Seed, and the editor says so.
        var topology = Definition("TopologyCustom").Kind;
        var drawn = Node("RandomFloat");
        var rule = RenderGraphSchema.CreateDefault(topology);
        var compiled = RenderGraphCompilation.Lower(Node("TopologyCustom") with { ChildGraph = rule with { Nodes = [.. rule.Nodes, drawn] } });
        Require(compiled.Graph.Connections.Any(edge => edge.TargetNodeId == drawn.Id && edge.TargetPortId == "seed") && ParticleRandomLowering.UsesParticleSeed(NodePlace.CustomTopology),
            "A Random node of a Custom Topology has the particle's Seed.");
        // Where a graph gets its numbers from another one, the node says so.
        try
        {
            ParticleRandomLowering.Lower(new GraphSnapshot([Node("RandomFloat", Own(SystemSeedSource.Shared))], []), NodePlace.CpuRender);
            throw new InvalidOperationException("Random from in a Render Graph is refused.");
        }
        catch (InvalidDataException error) { Require(NodeAvailability.TryGetNode(error, out _, out _), "The error names the node."); }
        Require(!SystemSeedSetting.RandomWorksAt(NodePlace.CpuRender) && SystemSeedSetting.RandomWorksAt(NodePlace.CpuUpdate) && SystemSeedSetting.RandomWorksAt(NodePlace.GpuSpawn) &&
            SystemSeedSetting.RandomWorksAt(NodePlace.Effect) && SystemSeedSetting.RandomWorksAt(NodePlace.Emission), "The editor shows it where it works.");
    }

    public static void Package()
    {
        var first = SystemSeedTests.System(SystemSeedSource.Effect);
        foreach (var gpu in new[] { false, true })
        {
            foreach (var (place, count, flags) in new (SystemSeedSource, SystemSeedSource, uint)[]
            {
                (SystemSeedSource.Effect, SystemSeedSource.Effect, 0), (SystemSeedSource.Fixed, SystemSeedSource.Effect, 0), (SystemSeedSource.Shared, SystemSeedSource.Fixed, TakesShared),
                (SystemSeedSource.Effect, SystemSeedSource.Shared, TakesShared), (SystemSeedSource.TrulyRandom, SystemSeedSource.Shared, TakesShared | TakesTrulyRandom)
            })
            {
                var bytes = Bytes(SystemSeedTests.System(SystemSeedSource.Effect, place: place, count: count), gpu);
                Require((BitConverter.ToUInt32(bytes, 20) & (TakesShared | TakesTrulyRandom)) == flags, $"GPU {gpu}, {place}, {count}: what a play draws.");
                var back = SpawnableGroupPackageBinary.Deserialize(bytes);
                Require(back.TakesSharedSeed == ((flags & TakesShared) != 0) && back.TakesTrulyRandom == ((flags & TakesTrulyRandom) != 0) && back.SystemSeeds.Count == 0, $"GPU {gpu}, {place}, {count}: read back.");
            }
            Require(Packed(gpu, null).SequenceEqual(Packed(gpu, SystemSeedSource.Effect)), $"GPU {gpu}: the first state writes the same package.");
        }
        byte[] Packed(bool gpu, SystemSeedSource? own) => Bytes(With(first, own), gpu);

        static byte[] Bytes(GraphNodeSnapshot system, bool gpu) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new GraphSnapshot([!gpu ? system : system with
        {
            Parameters = [.. system.Parameters!, new(RunsOnSetting.ParameterId, RunsOnSetting.ParameterType, JsonSerializer.SerializeToElement(RunsOnSetting.Gpu))]
        }], [])));
        // The same nodes, with the parameter written or not.
        static GraphNodeSnapshot With(GraphNodeSnapshot node, SystemSeedSource? own) => node with
        {
            Parameters = ParticleRandomLowering.IsRandom(node.Kind) ? [.. node.Parameters!, .. Own(own)] : node.Parameters,
            ChildGraph = node.ChildGraph is { } child ? child with { Nodes = [.. child.Nodes.Select(inner => With(inner, own))] } : null
        };
    }

    // The noise of a Field has another pattern at every play: a Random Int of the Field graph on its Seed.
    public static void Fields()
    {
        foreach (var (layer, name) in new[] { (GraphLayers.FieldKind, "World Field"), (GraphLayers.LocalFieldKind, "Local Field") })
        {
            var number = Node("RandomInt", [Number("max", 1000), Number("nodeSeed", 0), .. Own(SystemSeedSource.Shared)]);
            var noise = Node("WorldFieldProcedural", new NodeParameterSnapshot("fieldName", "string", JsonSerializer.SerializeToElement("Noise"))) with { Name = "Noise" };
            var graph = new GraphSnapshot([new(Guid.NewGuid(), layer, name, 0, 0, "Float", GraphPortCategory.Parameter,
                ChildGraph: new([number, noise], [new(number.Id, noise.Id, "seed", "value")]))], []);
            var lowered = SystemSeedLowering.Lower(LocalFieldLowering.Hoist(graph), out _).Nodes.SingleOrDefault(node => node.Id == number.Id);
            Require(lowered is not null && Value(lowered) == 3 * Unit, $"{name}: the Random node runs in the Effect Graph, from the game's number.");
            Require(SpawnableGroupPackage.Compile(graph).TakesSharedSeed, $"{name}: the play takes a number from the shared source.");
        }
    }

    // The place of every particle comes from the Random node in Spawn; how many there are follows the seed of the play.
    public static void Play()
    {
        var always = SystemSeedTests.System(SystemSeedSource.Effect, place: SystemSeedSource.Fixed);
        var random = SystemSeedTests.System(SystemSeedSource.Effect, place: SystemSeedSource.TrulyRandom);
        var shared = SystemSeedTests.System(SystemSeedSource.Effect, place: SystemSeedSource.Shared);
        var zero = Played(always, 0, 9);
        Require(zero.Places.Distinct().Count() == zero.Places.Count, "Always the same: every particle still has a place of its own.");
        Require(Alike(zero, Played(always, 5, 10)) && zero.Places.Count != Played(always, 5, 10).Places.Count, "Always the same: no play changes the places, and the number of particles follows the effect.");
        var one = Played(random, 5, 9);
        Require(Same(one, Played(random, 5, 9)) && one.Places.Distinct().Count() == one.Places.Count, "Truly Random: the same number repeats the play, and particles differ.");
        Require(one.Places.Count == Played(random, 5, 10).Places.Count && one.Places[0] != Played(random, 5, 10).Places[0], "Truly Random: another number gives other places, and nothing else changes.");
        var game = Played(shared, 5, 9, shared: 7);
        Require(Same(game, Played(shared, 5, 10, shared: 7)) && game.Places[0] != Played(shared, 5, 9, shared: 8).Places[0], "Shared: the places follow the game's number alone.");
        Require(Same(Played(shared, 5, 9), Played(shared, 5, 9, shared: 5)), "Until an engine draws a number, the seed of the play stands in.");
        var emission = SystemSeedTests.System(SystemSeedSource.Effect, count: SystemSeedSource.Shared);
        Require(Played(emission, 5, 9, shared: 7).Places.Count == Played(emission, 6, 9, shared: 7).Places.Count &&
            Enumerable.Range(0, 4).Select(seed => Played(emission, 5, 9, shared: (uint)seed).Places.Count).Distinct().Count() > 1, "Shared in an Emission: the number of particles follows the game's number.");
    }

    private static bool Alike(Result a, Result b) => a.Places.Zip(b.Places).All(pair => pair.First == pair.Second);
    private static double Value(GraphNodeSnapshot node) => node.Parameters!.Single(parameter => parameter.Id == "nodeSeed").Value.GetDouble();
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
