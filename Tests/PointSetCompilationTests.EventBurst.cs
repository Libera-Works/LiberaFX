using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;

/// <summary>
/// #347 Burst per Event and Event of Particle: the same births as the nodes by hand, on the CPU and as the GPU's event spawn; the numbers of the
/// event and of the particle in its burst, also after a step that had no room; and what is refused.
/// </summary>
internal static partial class PointSetCompilationTests
{
    // --event-burst
    public static void RunEventBurst()
    {
        var library = NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            SameAsByHand(library);
            Numbers(library);
            NoRoom(library);
            ManyBirths(library);
        }
        finally { NativeLibrary.Free(library); }
        NumbersOnTheGpu();
        Refused();
        var ends = Cards(ParticleSamples.CpuEventRockets(), 40);
        Require(EmissionEnds.Of(ends).All(item => item.ParticleId != ends.Nodes.Single(node => node.Name == "Sparks").Id), "Events alone do not keep an effect alive.");
        Console.WriteLine("PASS Burst per Event and Event of Particle: as by hand, numbers on the CPU and the GPU, no room, refusals");
    }

    private static GraphNodeSnapshot Card(string kind, string name, params (string Id, object Value)[] numbers)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return numbers.Aggregate(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: []),
            (node, number) => With(node, number.Id, number.Value));
    }

    private static GraphSnapshot Stage(GraphSnapshot graph, string particle, string stage, Func<GraphSnapshot, GraphSnapshot> change) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Name != particle ? node : node with { ChildGraph = node.ChildGraph! with
        {
            Nodes = [.. node.ChildGraph.Nodes.Select(item => CpuParticleSchema.Name(item.Kind) == stage ? item with { ChildGraph = change(item.ChildGraph!) } : item)]
        } })]
    };

    /// <summary>The Sparks with the two cards instead of Point Set Count × K and Floor(Spawn Index ÷ K).</summary>
    private static GraphSnapshot Cards(GraphSnapshot graph, double perEvent, string set = ParticleSamples.FireworksEventSet, string spawnSet = ParticleSamples.FireworksEventSet)
    {
        graph = Stage(graph, "Sparks", "ParticleEmission", emission =>
        {
            var burst = Card("BurstPerEvent", "Sparks per rocket", ("pointSet", set), ("perEvent", perEvent));
            var count = emission.Nodes.Single(node => node.Kind.Value == "PointSetCount");
            var times = emission.Nodes.Single(node => emission.Connections.Any(edge => edge.SourceNodeId == count.Id && edge.TargetNodeId == node.Id));
            return new([.. emission.Nodes.Where(node => node != count && node != times), burst],
                [.. emission.Connections.Where(edge => edge.SourceNodeId != count.Id).Select(edge => edge.SourceNodeId == times.Id ? edge with { SourceNodeId = burst.Id, SourcePortId = "value" } : edge)]);
        });
        return Stage(graph, "Sparks", "CpuParticleSpawn", spawn =>
        {
            var own = Card("EventOfParticle", "Its rocket", ("pointSet", spawnSet));
            var gone = spawn.Nodes.Where(node => node.Kind.Value is "CpuParticleSpawnIndex" or "Divide" or "Floor" or "PointSetSample").Select(node => node.Id).ToHashSet();
            Require(gone.Count == 4, "The recipe by hand has four nodes.");
            return new([.. spawn.Nodes.Where(node => !gone.Contains(node.Id)), own], [.. spawn.Connections.Where(edge => !gone.Contains(edge.TargetNodeId))
                .Select(edge => gone.Contains(edge.SourceNodeId) ? edge with { SourceNodeId = own.Id, SourcePortId = "location" } : edge)]);
        });
    }

    /// <summary>The Sparks stand still at (event, number in its burst, part of its burst).</summary>
    private static GraphSnapshot Numbered(GraphSnapshot graph)
    {
        graph = Stage(graph, "Sparks", "CpuParticleSpawn", spawn =>
        {
            var own = spawn.Nodes.Single(node => node.Kind.Value == "EventOfParticle");
            var output = spawn.Nodes.Single(node => node.Kind.Value == "CpuParticleAttributesOutput");
            var place = Card("ComposeVector3", "The numbers");
            return new([.. spawn.Nodes, place], [.. spawn.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("position" or "velocity")),
                new(own.Id, place.Id, "x", "event"), new(own.Id, place.Id, "y", "place"), new(own.Id, place.Id, "z", "part"), new(place.Id, output.Id, "position", "value")]);
        });
        return Map(graph, node => node.Name == "Velocity + gravity" ? node with { Parameters = [new("acceleration", "vector3", System.Text.Json.JsonSerializer.SerializeToElement(new double[3]))] } : node);
    }

    /// <summary>Rockets that all die in one frame, <paramref name="rockets"/> of them, and a second time when <paramref name="again"/> is not 0.</summary>
    private static GraphSnapshot Rockets(GraphSnapshot graph, double rockets, double again = 0) => Map(graph, node => node.Name switch
    {
        "Rockets" => With(node, "capacity", 8000),
        "Initial Burst" when Parent(graph, node) == "Rockets" => With(With(With(node, "value", rockets), "repeats", again > 0 ? 2.0 : 1), "interval", again),
        "Life" when Parent(graph, node) == "Rockets" => With(node, "value", .05),
        _ => node.Kind.Value == "EmitterRate" ? With(node, "rate", 0.0) : node
    });

    /// <summary>The positions of the living Sparks after each frame of 1/30 s.</summary>
    private static List<(float X, float Y, float Z)[]> Play(nint library, GraphSnapshot graph, int frames)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var (advance, count, particle) = (Export<Advance>("libera_spawnable_host_advance"), Export<Count>("libera_spawnable_host_cpu_particle_count"), Export<Particle>("libera_spawnable_host_cpu_particle_at"));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var id = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
        Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 1024 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        var result = new List<(float, float, float)[]>();
        try
        {
            for (var frame = 0; frame < frames; frame++)
            {
                Check(advance(host, frame / 30.0, frame == 0 ? 0 : 1 / 30.0));
                Check(count(host, id, out var alive));
                var now = new (float, float, float)[alive];
                var copy = new byte[CpuParticleSnapshotLayout.Size];
                for (var index = 0u; index < alive; index++)
                {
                    Check(particle(host, id, index, memory));
                    Marshal.Copy(memory, copy, 0, copy.Length);
                    now[index] = ((float)CpuParticleSnapshotLayout.Lane(copy, 0, 0), (float)CpuParticleSnapshotLayout.Lane(copy, 0, 1), (float)CpuParticleSnapshotLayout.Lane(copy, 0, 2));
                }
                result.Add(now);
            }
        }
        finally { Marshal.FreeHGlobal(memory); Check(Export<Release>("libera_spawnable_host_release")(host)); }
        return result;
    }

    private static void SameAsByHand(nint library)
    {
        var hand = ParticleSamples.CpuEventRockets();
        var (before, after) = (Play(library, hand, 60), Play(library, Cards(hand, 40), 60));
        Require(before[^1].Length >= 80 && before.Zip(after).All(pair => pair.First.SequenceEqual(pair.Second)), "The two cards give the births and places of the nodes by hand.");
        // On the GPU the same card is the program's event spawn.
        var gpu = Map(Cards(hand, 40), node => node.Name is "Rockets" or "Sparks" ? With(node, RunsOnSetting.ParameterId, 1) : node);
        var programs = System.Text.Encoding.UTF8.GetString(SpawnableGroupPackage.Compile(gpu).RootGpuPrograms);
        Require(programs.Contains("\"eventSpawn\":{\"set\":0,\"perEvent\":40", StringComparison.Ordinal), "GPU events give births on the GPU.");
    }

    private static (float, float, float) Expected(int index, int perEvent) =>
        (index / perEvent, index % perEvent, perEvent == 1 ? 0 : (float)(index % perEvent) / (perEvent - 1));

    private static void Numbers(nint library)
    {
        foreach (var (perEvent, rockets) in new[] { (1, 50), (3, 4096), (7, 4096), (140, 2000), (1000, 300) })
        {
            var graph = Map(Rockets(Numbered(Cards(ParticleSamples.CpuEventRockets(), perEvent)), rockets), node => node.Name == "Sparks" ? With(node, "capacity", perEvent * rockets) : node);
            var born = Play(library, graph, 8)[^1];
            Require(born.Length == perEvent * rockets, $"{rockets} events × {perEvent}: {born.Length} births.");
            var wrong = Enumerable.Range(0, born.Length).Select(index => Expected(index, perEvent)).Except(born).ToArray();
            Require(wrong.Length == 0, $"{rockets} events × {perEvent}: no particle has {wrong.FirstOrDefault()}.");
        }
    }

    // #347: births without room are dropped and not made up for, so the next burst begins at its own first event.
    private static void NoRoom(nint library)
    {
        var graph = Map(Rockets(Numbered(Cards(ParticleSamples.CpuEventRockets(), 7)), 10, again: .5), node => node.Name == "Sparks" ? With(node, "capacity", 30)
            : node.Name == "Life" ? With(node, "value", .05) : node);
        foreach (var capacity in new[] { 30, 69, 70 })
        {
            var frames = Play(library, Map(graph, node => node.Name == "Sparks" ? With(node, "capacity", capacity) : node), 30);
            var bursts = frames.Where((now, frame) => now.Length > 0 && frames[frame - 1].Length == 0).ToArray();
            Require(bursts.Length == 2, $"Two bursts with a capacity of {capacity}: {string.Join(",", frames.Select(now => now.Length))}.");
            foreach (var burst in bursts)
                Require(burst.Length == capacity && burst.ToHashSet().SetEquals(Enumerable.Range(0, capacity).Select(index => Expected(index, 7))), $"A capacity of {capacity} keeps the first births, with their own events.");
        }
    }

    // The total of an Emission is a Float: whole up to 16,777,216, and every second number after that. Shown with an Initial Burst that has no room.
    private static void ManyBirths(nint library)
    {
        foreach (var (before, wanted) in new[] { (16_777_000.0, 21), (33_554_432.0, 20) })
        {
            var graph = Map(Rockets(Cards(ParticleSamples.CpuEventRockets(), 7), 3), node => node.Name == "Sparks" ? With(node, "capacity", 100) : node.Name == "Life" ? With(node, "value", .05) : node);
            graph = Map(graph, node => node.Name == "Initial Burst" && Parent(graph, node) == "Sparks" ? With(node, "value", before) : node);
            var frames = Play(library, graph, 12).Select(now => now.Length).ToArray();
            Require(frames[0] == 100 && frames.Skip(1).Max(now => now == 100 ? 0 : now) == wanted, $"After {before} births 3 events × 7 give {wanted}: {string.Join(",", frames)}.");
        }
    }

    // The GPU's own operations, for the births around each m × K.
    private static void NumbersOnTheGpu()
    {
        foreach (var perEvent in new[] { 1, 3, 7, 140, 1000 })
        {
            var graph = GpuKernelGroups.PrepareStages(EventBurstLowering.Lower(Map(Numbered(Cards(ParticleSamples.CpuEventRockets(), perEvent)), node => node.Name == "Sparks" ? With(node, RunsOnSetting.ParameterId, 1) : node)));
            var spawn = GpuKernelGroups.LowerStages(graph.Nodes.Single(node => node.Name == "Sparks"), 1, 1000).Kernels.Single(kernel => kernel.Id == "spawn");
            var last = 1_000_000 / perEvent;
            foreach (var burst in Enumerable.Range(1, 40).Concat(Enumerable.Range(0, 200).Select(step => 1 + (int)((last - 1L) * step / 199))).Append(last).Distinct().Where(burst => burst <= last))
                foreach (var index in new[] { burst * perEvent - 1, burst * perEvent })
                {
                    var got = GpuKernelGroupTests.Written(spawn, "Position", [], new() { ["spawnIndex"] = [index] });
                    var wanted = Expected(index, perEvent);
                    Require((got[0], got[1]) == (wanted.Item1, wanted.Item2) && Math.Abs(got[2] - wanted.Item3) < 1e-6, $"GPU: birth {index} of bursts of {perEvent} has ({got[0]}, {got[1]}, {got[2]}), not {wanted}.");
                    // A division of a graphics card may be 2.5 steps of its last digit off.
                    var quotient = (index + .5f) / perEvent;
                    for (var off = -3; off <= 3; off++)
                        Require(MathF.Floor(BitConverter.Int32BitsToSingle(BitConverter.SingleToInt32Bits(quotient) + off)) == wanted.Item1, $"Birth {index} of bursts of {perEvent}: a quotient {off} steps off is another event.");
                }
        }
    }

    private static void Refused()
    {
        var hand = ParticleSamples.CpuEventRockets();
        foreach (var number in new[] { 0, 2.5, 1025, -1 }) Reject(Cards(hand, number), "must be a whole number from 1 to 1024");
        Reject(Cards(hand, 40, set: "Other"), "has no Burst per Event for them");
        Reject(Cards(hand, 40, spawnSet: ""), "has no Point Set");
        Reject(Cards(hand, 40, set: ""), "has no Point Set");
        Reject(Stage(Cards(hand, 40), "Sparks", "ParticleEmission", emission => emission with { Nodes = [.. emission.Nodes, Card("BurstPerEvent", "Another", ("pointSet", ParticleSamples.FireworksEventSet))] }),
            "has 2 Burst per Event cards");
        // CPU particles cannot count the events of GPU particles.
        Reject(Map(Cards(hand, 40), node => node.Name == "Rockets" ? With(node, RunsOnSetting.ParameterId, 1) : node), "on the CPU");
    }
}
