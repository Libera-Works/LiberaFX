using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

// #416 (docs/design/game-seed.md §3, §6, §7): Random from of a CPU or GPU Particle: in the package, in play with its Emission, and
// the Seed that a new system gets.
internal static class SystemSeedTests
{
    private const uint Systems = 524288, SystemTrulyRandom = 1048576;
    private const string Kind = "CpuParticle";

    public static void Run()
    {
        Package();
        Play();
        InsideAnEffect();
        Numbers();
        Readers();
    }

    /// <summary>TrulyRandomSystem.lfxp for the engines: seed 0 of its own, one CPU system set to Truly Random.</summary>
    public static void WriteFixture(string? folder)
    {
        if (string.IsNullOrWhiteSpace(folder)) return;
        Directory.CreateDirectory(folder);
        File.WriteAllBytes(Path.Combine(folder, "TrulyRandomSystem.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new GraphSnapshot([System(SystemSeedSource.TrulyRandom)], []))));
    }

    private static void Package()
    {
        var gpu = Node("GpuParticle") with { ChildGraph = null };
        foreach (var (cpuFrom, gpuFrom, flags) in new (SystemSeedSource, SystemSeedSource, uint)[]
        {
            (SystemSeedSource.Effect, SystemSeedSource.Effect, 0), (SystemSeedSource.Fixed, SystemSeedSource.Effect, Systems),
            (SystemSeedSource.Effect, SystemSeedSource.TrulyRandom, Systems | SystemTrulyRandom), (SystemSeedSource.TrulyRandom, SystemSeedSource.Fixed, Systems | SystemTrulyRandom)
        })
        {
            var cpu = System(cpuFrom);
            var other = From(gpu, gpuFrom);
            var package = SpawnableGroupPackage.Compile(new GraphSnapshot([cpu, other], []));
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Require((BitConverter.ToUInt32(bytes, 20) & (Systems | SystemTrulyRandom)) == flags, $"{cpuFrom}, {gpuFrom}: header flags.");
            var expected = new PackageSystemSeed[] { new(cpu.Id, cpuFrom), new(other.Id, gpuFrom) }.Where(system => system.Source != SystemSeedSource.Effect);
            Require(package.SystemSeeds.SequenceEqual(SystemSeedLowering.Sorted(expected)) &&
                SpawnableGroupPackageBinary.Deserialize(bytes).SystemSeeds.SequenceEqual(package.SystemSeeds), $"{cpuFrom}, {gpuFrom}: written and read back.");
        }
        var plain = System(SystemSeedSource.Effect);
        Require(Bytes(plain).SequenceEqual(Bytes(plain with { Parameters = null })), "The first state writes nothing.");
        try { Bytes(System((SystemSeedSource)3)); throw new InvalidOperationException("An unknown source is refused."); }
        catch (InvalidDataException) { }

        static byte[] Bytes(GraphNodeSnapshot node) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new GraphSnapshot([node], [])));
    }

    // The place of every particle comes from a Random node in Spawn, how many there are from one in Emission.
    private static void Play()
    {
        var follows = System(SystemSeedSource.Effect);
        var fixed_ = From(follows, SystemSeedSource.Fixed);
        var random = From(follows, SystemSeedSource.TrulyRandom);
        var zero = Played(follows, 0, null);
        var five = Played(follows, 5, null);
        Require(zero.Places.Count > 0 && Different(zero, five) && zero.Received == 0 && five.Received == 5, "Effect: a system follows the seed of the play.");
        foreach (var seed in new uint[] { 0, 5, 77 })
            Require(Same(Played(fixed_, seed, 9), zero) && Played(fixed_, seed, 9).Received == 0, $"Always the same: seed {seed} changes neither places nor number.");
        var one = Played(random, 5, 9);
        var other = Played(random, 5, 10);
        Require(Different(one, other) && Different(one, five), "Truly Random: another number of the play gives other places and another number of particles.");
        Require(Same(Played(random, 5, 9), one) && one.Received == 0xaa3f0102u, "The same number repeats the play, with the seed Core's own test knows.");
        Require(Same(Played(random, 5, null), Played(random, 5, 5)), "Until an engine draws a number, the seed of the play stands in: a typed seed repeats everything.");
        Require(Same(Played(follows, 5, 9), five), "A truly random number changes nothing for a system that follows.");
        // The numbers are the shared rule's, so a GPU system with the same setting and Seed draws them too.
        var system = CoreValues.InstanceSystemSeed(1, one.Received);
        for (var index = 0; index < one.Places.Count; index++)
            Require(Math.Abs(one.Places[index] - CoreValues.RandomUnit(CoreValues.ParticleSeed(system, one.Ids[index]), 5, 0)) < 1e-6, $"Particle {one.Ids[index]} has the shared rule's place.");
        var emission = 1 + 60 * CoreValues.RandomUnit(CoreValues.InstanceSystemSeed(0, one.Received), 6, GpuRandom.NodeSeedStream(7));
        Require(one.Places.Count == (int)emission, $"Emission makes {one.Places.Count} particles, the shared rule {emission}.");
        Require(one.Randoms.Distinct().Count() == one.Randoms.Count && Different(one, five) && !one.Randoms.SequenceEqual(five.Randoms), "Each particle hands its own random value to a Custom Topology.");
        // #419: the number is there before the warm-up, which draws from the same one.
        var warm = Played(random, 5, 9, 1);
        Require(Same(warm, one) && Same(Played(random, 5, 9, 1), warm) && Different(Played(random, 5, 10, 1), warm), "A warm-up uses the number of the play, and repeats with it.");
        // A wire into Node Seed keeps its number.
        Require(Played(System(SystemSeedSource.TrulyRandom, wired: true), 5, 9).Places.Count == one.Places.Count, "A connected Node Seed picks the same sequence as a typed one.");
    }

    // Two placed effects from one file share one body in the package: both have the setting.
    private static void InsideAnEffect()
    {
        var system = System(SystemSeedSource.Fixed);
        var group = Node("SpawnableGroup");
        var root = new GraphSnapshot([group with { ChildGraph = new GraphSnapshot([system], []) }], []);
        var package = SpawnableGroupPackage.Compile(root);
        Require(package.SystemSeeds.SequenceEqual([new(system.Id, SystemSeedSource.Fixed)]), "A system in a Spawnable Group is listed.");
    }

    private static void Numbers()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        uint Number(GraphNodeViewModel node) => SystemSeedNumbers.Read(node.Parameters, node.Id, node.Definition.Kind);
        var first = graph.CreateNode(new GraphNodeKind(Kind));
        var second = graph.CreateNode(new GraphNodeKind("GpuParticle"));
        var third = graph.CreateNode(new GraphNodeKind(Kind));
        Require(Number(first) == 1 && Number(second) == 2 && Number(third) == 3, $"New systems have numbers of their own: {Number(first)}, {Number(second)}, {Number(third)}.");
        var systems = graph.CreateSnapshot().Nodes;
        graph.PasteSnapshot(new GraphSnapshot([systems.Single(node => node.Id == third.Id), systems.Single(node => node.Id == second.Id)], []), 900, 0);
        Require(graph.Nodes.Skip(3).Select(Number).Order().SequenceEqual([4u, 5u]), "Pasted systems get free numbers.");
        graph.PasteSnapshot(new GraphSnapshot([SystemWith(9), SystemWith(9), SystemWith(1), SystemWith(1)], []), 1800, 0);
        Require(graph.Nodes.Skip(5).Select(Number).SequenceEqual([9u, 9u, 6u, 6u]), "A free number stays, and two systems with the same number keep matching.");
        Require(graph.History.Undo() && graph.Nodes.Count == 5 && graph.Nodes.Select(Number).Distinct().Count() == 5, "Pasting is one undo step.");

        GraphNodeSnapshot SystemWith(uint number)
        {
            var node = Node(Kind) with { ChildGraph = CpuParticleSchema.CreateChild(new GraphNodeKind(Kind)) }; // ids of its own inside too
            return node with { Parameters = SystemSeedNumbers.With(node.Parameters, node.Id, node.Kind, number) };
        }
    }

    private static void Readers()
    {
        var sparks = From(System(SystemSeedSource.Effect), SystemSeedSource.TrulyRandom) with { Name = "Sparks" };
        var points = Node("PointSetParticles", new NodeParameterSnapshot("system", "string", JsonSerializer.SerializeToElement("Sparks"))) with { Name = "Ends" };
        var layer = Node(GraphLayers.AttributeLayerKind) with { ChildGraph = new GraphSnapshot([points], []) };
        var graph = new GraphSnapshot([sparks, layer], []);
        Require(SystemSeedReaders.Of(graph, sparks.Id).SequenceEqual(["Ends"]) && SystemSeedReaders.SourceOf(graph, points.Id) == "Sparks", "What reads a truly random system is found from both sides.");
        var follows = graph with { Nodes = [From(sparks, SystemSeedSource.Effect), layer] };
        var whole = graph with { Seed = new(SeedSource.TrulyRandom) };
        foreach (var quiet in new[] { follows, whole })
            Require(SystemSeedReaders.Of(quiet, sparks.Id).Count == 0 && SystemSeedReaders.SourceOf(quiet, points.Id) is null, "Nothing to say when nothing was to repeat.");
    }

    internal sealed record Result(List<double> Places, List<ulong> Ids, List<double> Randoms, uint Received);
    internal static bool Same(Result a, Result b) => a.Places.SequenceEqual(b.Places);
    private static bool Different(Result a, Result b) => a.Places.Count != b.Places.Count && a.Places[0] != b.Places[0];

    internal static Result Played(GraphNodeSnapshot system, uint seed, uint? trulyRandom, double warmup = 0, uint? shared = null)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, "libera_spawnable_host_" + name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new GraphSnapshot([system], []) { WarmupTime = warmup }));
        Check(Export<Create>("create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            Check(Export<SetSeed>("set_seed")(host, seed));
            if (trulyRandom is { } drawn) Check(Export<SetSeed>("set_truly_random_seed")(host, drawn));
            if (shared is { } common) Check(Export<SetSeed>("set_shared_seed")(host, common));
            var id = system.Id.ToByteArray(true);
            Check(Export<SystemSeed>("system_seed")(host, id, seed, out var received));
            Check(Export<Advance>("advance")(host, 0, 0));
            Check(Export<Count>("cpu_particle_count")(host, id, out var alive));
            var result = new Result([], [], [], received);
            for (uint index = 0; index < alive; index++)
            {
                Check(Export<Particle>("cpu_particle_at")(host, id, index, memory));
                result.Places.Add(CpuParticleSnapshotLayout.Lane(memory, 0));
                result.Ids.Add((ulong)Marshal.ReadInt64(memory));
                result.Randoms.Add(CpuParticleSnapshotLayout.Lane(memory, 9));
            }
            return result;
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            Export<Release>("release")(host);
        }
    }

    /// <param name="place">Random from of the Random node in Spawn.</param>
    /// <param name="count">Random from of the one in Emission.</param>
    internal static GraphNodeSnapshot System(SystemSeedSource from, bool wired = false, SystemSeedSource? place = null, SystemSeedSource? count = null)
    {
        var id = new Guid("11111111-2222-4333-8444-555555555555"); // the same system in every variant
        var kind = Definition(Kind).Kind;
        var child = CpuParticleSchema.CreateChild(kind);
        var spawn = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        var entry = spawn.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        var output = Node("CpuParticleAttributesOutput");
        var place_ = Node("RandomFloat", [Number("sampleIndex", 5), .. Own(place)]);
        var position = Node("ComposeVector3");
        spawn = spawn with { ChildGraph = new([entry, output, place_, position], [new(entry.Id, output.Id, "signal", "then"),
            new(place_.Id, position.Id, "x", "value"), new(position.Id, output.Id, "position", "value")]) };
        // Emission: once, 1 to 61 particles.
        var stage = ParticleEmission.Create(id, 0, 0);
        var emission = stage.ChildGraph!;
        var initial = emission.Nodes.Single(node => node.Kind.Value == "EmissionBurst");
        var count_ = Node("RandomFloat", [Number("sampleIndex", 6), Number("min", 1), Number("max", 61), Number("nodeSeed", wired ? 0 : 7), .. Own(count)]);
        var whole = Node("Floor", Number("b", 1));
        var seven = Node("Float", Number("value", 7));
        stage = stage with
        {
            ChildGraph = emission with
            {
                Nodes = [.. emission.Nodes, count_, whole, seven],
                Connections = [.. emission.Connections, new(count_.Id, whole.Id, "a", "value"), new(whole.Id, initial.Id, "value", "value"),
                    .. wired ? new GraphConnectionSnapshot[] { new(seven.Id, count_.Id, "nodeSeed") } : []]
            }
        };
        return From(Node(Kind) with
        {
            Id = id,
            ChildGraph = child with { Nodes = [.. child.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind)).Select(node => node.Id == spawn.Id ? spawn : node), stage] }
        }, from);
    }

    private static GraphNodeSnapshot From(GraphNodeSnapshot system, SystemSeedSource from) => system with
    {
        Parameters = [.. (system.Parameters ?? []).Where(parameter => parameter.Id != SystemSeedSetting.ParameterId),
            new(SystemSeedSetting.ParameterId, SystemSeedSetting.ParameterType, JsonSerializer.SerializeToElement((int)from))]
    };

    internal static NodeParameterSnapshot[] Own(SystemSeedSource? source) => source is not { } own ? []
        : [new(SystemSeedSetting.ParameterId, SystemSeedSetting.RandomParameterType, JsonSerializer.SerializeToElement((int)own))];
    internal static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    internal static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType, definition.PortCategory, Parameters: parameters);
    }
    internal static NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
    private static void Check(int result) { if (result != 0) throw new InvalidOperationException($"Native call failed: {result}."); }
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSeed(ulong host, uint seed);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SystemSeed(ulong host, byte[] id, uint instanceSeed, out uint seed);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
