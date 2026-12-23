using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #172: Random nodes need no wiring. In a CPU stage (and a CPU Render Graph) an unconnected Seed reads the particle's
// seed; an unconnected Sample Index of 0 becomes a number from the node's id. A connected Seed compiles as authored.
public static class ParticleRandomTests
{
    public static void Run()
    {
        AutomaticSampleIndex();
        StageLowering();
        RenderGraphLowering();
        EffectGraphSampleIndex();
        NativePerParticle();
        NodeSeed();
        EffectGraphInstanceSeed();
        Console.WriteLine("Particle Random: unconnected Seed and Sample Index give per-particle, per-node values.");
    }

    private static void AutomaticSampleIndex()
    {
        var a = Guid.Parse("0f8fad5b-d9cb-469f-a165-70867728950e");
        var b = Guid.Parse("7c9e6679-7425-40de-944b-e07fc1f90ae7");
        var first = ParticleRandomLowering.AutomaticSampleIndex(a);
        Require(first == ParticleRandomLowering.AutomaticSampleIndex(a), "The automatic index is stable.");
        Require(first != ParticleRandomLowering.AutomaticSampleIndex(b), "Two nodes get different automatic indices.");
        foreach (var id in new[] { a, b, Guid.Empty, Guid.NewGuid() })
        {
            var value = ParticleRandomLowering.AutomaticSampleIndex(id);
            Require(value >= ParticleRandomLowering.kAutomaticSampleIndexFirst && value < ParticleRandomLowering.kAutomaticSampleIndexEnd,
                "The automatic index is above the small typed numbers and exact in a 32-bit float.");
        }
    }

    private static void StageLowering()
    {
        var free = Node("RandomFloat");
        var shared = Node("RandomFloat", Parameter("sampleIndex", 9d));
        var wired = Node("RandomVector3");
        var seed = Node("CpuParticleAttributesInput");
        var graph = new GraphSnapshot([free, shared, wired, seed], [new(seed.Id, wired.Id, "seed", "seed")]);
        var lowered = ParticleRandomLowering.Lower(graph, NodePlace.CpuUpdate);
        var readers = lowered.Nodes.Where(node => node.Kind.Value == "CpuParticleAttributesInput" && node.Id != seed.Id).ToArray();
        Require(readers.Length == 1, "One particle seed reader is added for the stage.");
        Require(Edge(lowered, readers[0].Id, free.Id, "seed", "seed") && Edge(lowered, readers[0].Id, shared.Id, "seed", "seed"),
            "Unconnected Seeds read the particle's Seed.");
        Require(lowered.Connections.Count(edge => edge.TargetNodeId == wired.Id && edge.TargetPortId == "seed") == 1,
            "A connected Seed stays as authored.");
        Require(SampleIndex(lowered, free.Id) == ParticleRandomLowering.AutomaticSampleIndex(free.Id),
            "A zero Sample Index becomes the node's automatic index.");
        Require(SampleIndex(lowered, shared.Id) == 9, "A typed Sample Index is kept, so two nodes can share a value.");
        Require(SampleIndex(lowered, wired.Id) == 0, "With Seed connected nothing is automatic.");
        Require(ParticleRandomLowering.Lower(lowered, NodePlace.CpuUpdate) == lowered ||
                ParticleRandomLowering.Lower(lowered, NodePlace.CpuUpdate).Nodes.Count == lowered.Nodes.Count,
            "Lowering twice adds nothing.");
    }

    private static void RenderGraphLowering()
    {
        var random = Node("RandomFloat");
        var lowered = ParticleRandomLowering.Lower(new GraphSnapshot([random], []), NodePlace.CpuRender);
        var particle = lowered.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var floor = lowered.Nodes.Single(node => node.Kind.Value == "Floor");
        var scale = lowered.Nodes.Single(node => node.Kind.Value == "Multiply");
        Require(Edge(lowered, floor.Id, random.Id, "seed", "value") &&
                lowered.Connections.Any(edge => edge.SourceNodeId == particle.Id && edge.SourcePortId == "seed" && edge.TargetNodeId == scale.Id) &&
                lowered.Connections.Any(edge => edge.SourceNodeId == scale.Id && edge.TargetNodeId == floor.Id),
            "In a CPU Render Graph the Seed is floor(Render Particle Seed × 2^24).");
        Require(ParticleRandomLowering.Lower(new GraphSnapshot([random], []), NodePlace.GpuRender).Nodes.Count == 1,
            "GPU Render Graphs add no seed reader (they have no Random nodes).");
    }

    private static void EffectGraphSampleIndex()
    {
        var first = Node("RandomFloat");
        var second = Node("RandomFloat");
        var program = VfxProgram.Compile(new GraphSnapshot([first, second], []));
        var indices = program.CustomInstructions.Select(item => item.Inputs[1].Defaults[0]).ToArray();
        Require(indices.Length == 2 && indices[0] != indices[1] && indices.All(value => value >= ParticleRandomLowering.kAutomaticSampleIndexFirst),
            "Two unconnected Random nodes in the Effect Graph get different Sample Indices.");
        var again = VfxProgram.Compile(JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(new GraphSnapshot([first, second], [])))!);
        Require(again.ToBinary().SequenceEqual(program.ToBinary()), "The automatic indices survive save and load.");
    }

    // A CPU Particle whose Spawn writes Position from an unconnected Random Vector3: every particle lands elsewhere,
    // and the same package plays the same positions twice.
    private static void NativePerParticle()
    {
        var system = Node("CpuParticle", Parameter("rate", 0d), new NodeParameterSnapshot("burst", "int", JsonSerializer.SerializeToElement(64)))
            with { ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind) };
        var child = system.ChildGraph!;
        var spawn = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        var entry = spawn.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        var output = Node("CpuParticleAttributesOutput");
        var random = Node("RandomVector3",
            new NodeParameterSnapshot("min", "vector3", JsonSerializer.SerializeToElement(new[] { -1d, -1, -1 })),
            new NodeParameterSnapshot("max", "vector3", JsonSerializer.SerializeToElement(new[] { 1d, 1, 1 })));
        spawn = spawn with { ChildGraph = new([entry, output, random],
            [new(entry.Id, output.Id, "signal", "then"), new(random.Id, output.Id, "position", "value")]) };
        system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(node => node.Id == spawn.Id ? spawn : node).ToArray() } };
        var graph = new GraphSnapshot([system], []);
        var first = Positions(graph, system.Id);
        Require(first.Count == 64, $"The burst makes 64 particles ({first.Count}).");
        Require(first.Distinct().Count() == first.Count, "Every particle gets its own random position without a Seed wire.");
        // The host advances one 1/60 s step before the read, so a particle drawn at the Min/Max edge has already moved a little
        // (gravity pulls Y down by ~0.002): the bound is Min..Max plus that step, not Min..Max exactly.
        const double Drift = 0.01;
        Require(first.All(p => Math.Abs(p.X) <= 1 + Drift && Math.Abs(p.Y) <= 1 + Drift && Math.Abs(p.Z) <= 1 + Drift),
            "Positions stay within Min..Max (plus one step of motion): " + string.Join(";", first.Where(p => Math.Abs(p.X) > 1 + Drift || Math.Abs(p.Y) > 1 + Drift || Math.Abs(p.Z) > 1 + Drift).Take(3)));
        Require(Positions(graph, system.Id).SequenceEqual(first), "The same graph plays the same positions again.");
    }

    // #213: a Random node's Node Seed picks its own sequence. Two nodes that differ only in Node Seed draw other values,
    // the same Node Seed draws the same, and the value is the shared rule's random(particle Seed, sample, nodeSeed ×
    // 65536 + lane): what GPU random() returns for that particle (GpuRandom is the GPU interpreter's C# twin).
    private static void NodeSeed()
    {
        GraphSnapshot Graph(double nodeSeed, out Guid systemId)
        {
            var system = Node("CpuParticle", Parameter("rate", 0d), new NodeParameterSnapshot("burst", "int", JsonSerializer.SerializeToElement(16)))
                with { ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind) };
            var child = system.ChildGraph!;
            var spawn = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
            var entry = spawn.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
            var output = Node("CpuParticleAttributesOutput");
            var random = Node("RandomVector3", Parameter("sampleIndex", 5), Parameter("nodeSeed", nodeSeed),
                new NodeParameterSnapshot("min", "vector3", JsonSerializer.SerializeToElement(new[] { -1d, -1, -1 })),
                new NodeParameterSnapshot("max", "vector3", JsonSerializer.SerializeToElement(new[] { 1d, 1, 1 })));
            spawn = spawn with { ChildGraph = new([entry, output, random],
                [new(entry.Id, output.Id, "signal", "then"), new(random.Id, output.Id, "position", "value")]) };
            system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(node => node.Id == spawn.Id ? spawn : node).ToArray() } };
            systemId = system.Id;
            return new GraphSnapshot([system], []);
        }
        var plain = Graph(0, out var plainId);
        var seven = Graph(7, out var sevenId);
        var again = Graph(7, out var againId);
        var a = Positions(plain, plainId, out _);
        var b = Positions(seven, sevenId, out var ids);
        var c = Positions(again, againId, out _);
        Require(a.Count == 16 && b.Count == 16 && c.Count == 16, "Each burst makes 16 particles.");
        Require(a.Zip(b).All(pair => pair.First.X != pair.Second.X), "Another Node Seed draws other values.");
        Require(b.SequenceEqual(c), "The same Node Seed draws the same values.");
        // CPU Particle Seed 1 (the default), root instance seed 0; X and Z do not move in the first step.
        var system = CoreValues.InstanceSystemSeed(1, 0);
        for (var index = 0; index < b.Count; ++index)
        {
            var seed = CoreValues.ParticleSeed(system, ids[index]);
            double Expected(uint lane) { var u = CoreValues.RandomUnit(seed, 5, GpuRandom.NodeSeedStream(7) + lane); return -1 * (1 - u) + 1 * u; }
            Require(Math.Abs(b[index].X - Expected(0)) < 1e-6 && Math.Abs(b[index].Z - Expected(2)) < 1e-6,
                $"Particle {ids[index]}: ({b[index].X}, {b[index].Z}) is the shared rule's ({Expected(0)}, {Expected(2)}).");
        }
    }

    // #213: an Effect Graph Random node mixes the instance seed into its Seed, as particle systems do: its value (read
    // through an Output Property) differs for another game seed, repeats for the same seed, is the effect's own
    // number until the game sets one (#416), and is the shared rule's word(Seed, instance seed, "INST") draw.
    private static void EffectGraphInstanceSeed()
    {
        var random = Node("RandomFloat", Parameter("sampleIndex", 5));
        var output = Node("OutputProperty", new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("Out")));
        var graph = new GraphSnapshot([random, output], [new(random.Id, output.Id, "value", "value")]);
        double Read(GraphSnapshot played, uint? seed)
        {
            var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(played));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                if (seed is { } value) Check(Export<SetSeed>("libera_spawnable_host_set_seed")(host, value));
                Check(Export<Advance>("libera_spawnable_host_advance")(host, 1.0 / 60, 1.0 / 60));
                var found = double.NaN;
                while (true)
                {
                    Check(Export<PopGame>("libera_spawnable_host_next_game_io_event")(host, out var item, out var has));
                    if (has == 0) break;
                    found = item.Value;
                }
                Require(!double.IsNaN(found), "The Output Property reports the Random value.");
                return found;
            }
            finally { Export<Release>("libera_spawnable_host_release")(host); }
        }
        double Expected(uint instanceSeed) => CoreValues.RandomUnit(CoreValues.InstanceSystemSeed(0, instanceSeed), 5);
        var zero = Read(graph, null);
        var five = Read(graph, 5);
        var again = Read(graph, 5);
        var own = Read(graph with { Seed = new(SeedSource.Fixed, 9) }, null);
        var placed = Read(graph with { Seed = new(SeedSource.Fixed, 9) }, 5);
        Require(Math.Abs(zero - Expected(0)) < 1e-6 && Math.Abs(five - Expected(5)) < 1e-6 && Math.Abs(own - Expected(9)) < 1e-6,
            $"Effect Graph Random {zero}, {five}, {own} are the shared rule's {Expected(0)}, {Expected(5)}, {Expected(9)}.");
        Require(zero != five && five == again && placed == five, "Another instance seed draws another value; the same seed repeats, whatever the effect's own.");
    }

    private static List<(double X, double Y, double Z)> Positions(GraphSnapshot graph, Guid systemId) => Positions(graph, systemId, out _);

    private static List<(double X, double Y, double Z)> Positions(GraphSnapshot graph, Guid systemId, out List<ulong> ids, uint? seed = null)
    {
        ids = [];
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        if (seed is { } value) Check(Export<SetSeed>("libera_spawnable_host_set_seed")(host, value));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            Check(advance(host, 1.0 / 60, 1.0 / 60));
            var id = systemId.ToByteArray(true);
            Check(count(host, id, out var alive));
            var result = new List<(double, double, double)>();
            for (uint index = 0; index < alive; index++)
            {
                Check(particle(host, id, index, memory));
                result.Add((CpuParticleSnapshotLayout.Lane(memory, 0), CpuParticleSnapshotLayout.Lane(memory, 1),
                    CpuParticleSnapshotLayout.Lane(memory, 2)));
                ids.Add((ulong)Marshal.ReadInt64(memory));
            }
            return result;
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            release(host);
        }
    }

    private static bool Edge(GraphSnapshot graph, Guid source, Guid target, string port, string sourcePort) =>
        graph.Connections.Any(edge => edge.SourceNodeId == source && edge.TargetNodeId == target &&
                                      edge.TargetPortId == port && edge.SourcePortId == sourcePort);

    private static double SampleIndex(GraphSnapshot graph, Guid id)
    {
        var value = graph.Nodes.Single(node => node.Id == id).Parameters?.FirstOrDefault(item => item.Id == "sampleIndex")?.Value;
        return value is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : 0;
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    private static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }
    private static NodeParameterSnapshot Parameter(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
    private static void Check(int result) { if (result != 0) throw new InvalidOperationException($"Native call failed: {result}."); }
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSeed(ulong host, uint seed);
    [StructLayout(LayoutKind.Explicit, Size = 192)]
    private struct GameEvent { [FieldOffset(32)] public double Value; }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int PopGame(ulong host, out GameEvent item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
