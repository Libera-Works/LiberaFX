using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;

// #152 Event Points (docs/design/event-points.md) on the native CPU runtime: the samples spawn K particles per event at
// the event, one frame late; two runs are identical; at most 4096 events a system a frame.
internal static partial class PointSetCompilationTests
{
    // --event-points: only these checks (--particle-samples runs them with the other Point Set checks).
    public static void RunEventPoints()
    {
        var library = NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        try { EventPoints(library); }
        finally { NativeLibrary.Free(library); }
    }

    private static void EventPoints(nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");

        // Runs `graph` frame by frame (1/30 s) up to `seconds`; returns each frame's particle count of `reader` and the
        // last frame's snapshots of it.
        (List<uint> Counts, List<byte[]> Snapshots) Run(GraphSnapshot graph, string reader, double seconds, List<uint>? sourceCounts = null, string source = "Rockets", Action<ulong>? each = null)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            var id = graph.Nodes.Single(node => node.Name == reader).Id.ToByteArray(true);
            var sourceId = graph.Nodes.Single(node => node.Name == source).Id.ToByteArray(true);
            Check(create(bytes, (ulong)bytes.Length, 32, 256 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            var counts = new List<uint>();
            var snapshots = new List<byte[]>();
            try
            {
                const double delta = 1.0 / 30;
                for (var frame = 0; frame * delta <= seconds + 1e-9; ++frame)
                {
                    Check(advance(host, frame * delta, frame == 0 ? 0 : delta));
                    Check(count(host, id, out var alive));
                    counts.Add(alive);
                    each?.Invoke(host);
                    if (sourceCounts is not null)
                    {
                        Check(count(host, sourceId, out var sourceAlive));
                        sourceCounts.Add(sourceAlive);
                    }
                }
                for (uint index = 0; index < counts[^1]; ++index)
                {
                    Check(particle(host, id, index, memory));
                    var copy = new byte[CpuParticleSnapshotLayout.Size];
                    Marshal.Copy(memory, copy, 0, copy.Length);
                    snapshots.Add(copy);
                }
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            return (counts, snapshots);
        }

        // Fireworks: rockets die after 0.9 s at about 5.7 m; every death adds 40 sparks there. Before the first spark
        // dies (1.4 s after it is born) the sparks are a multiple of 40, and they start high above the launch point.
        var fireworks = ParticleSamples.CpuEventRockets();
        var (sparks, last) = Run(fireworks, "Sparks", 2.0);
        Require(sparks.Take(27).All(value => value == 0), $"No spark before the first rocket dies (0.9 s): {string.Join(",", sparks.Take(30))}.");
        Require(sparks.Take(60).All(value => value % ParticleSamples.FireworksSparksPerEvent == 0) && sparks[^1] >= 2 * ParticleSamples.FireworksSparksPerEvent,
            $"Each rocket death spawns 40 sparks: {string.Join(",", sparks)}.");
        var high = last.Count(snapshot => CpuParticleSnapshotLayout.Lane(snapshot, 0, 1) > 2.5);
        Require(high > last.Count * .8, $"Sparks start where their rocket died ({high} of {last.Count} above 2.5 m).");
        // Deterministic: a second run gives the same particles, bit for bit.
        var (again, lastAgain) = Run(fireworks, "Sparks", 2.0);
        Require(again.SequenceEqual(sparks) && lastAgain.Zip(last).All(pair => pair.First.AsSpan().SequenceEqual(pair.Second)),
            "Two runs of the Event Points fireworks are identical.");

        // The sample: the rocket dies at 0.9 s about 10 m up.
        var (born, stars) = Run(ParticleSamples.Create(ParticleSamples.PointSetFireworksName), "Outline", 1.2);
        Require(born.All(value => value % 140 == 0) && born[^1] == 140, $"140 sparks for the rocket that died: {string.Join(",", born)}.");
        Require(stars.Average(snapshot => CpuParticleSnapshotLayout.Lane(snapshot, 0, 1)) is > 8 and < 13, "The sparks start where the rocket died.");

        // Rain splash: Compare → Emit Event in Update records each hit; the splash droplets start at the ground.
        var (splash, droplets) = Run(ParticleSamples.CpuEventRain(), "Splash", 2.0, source: "Rain");
        Require(splash[^1] > 0 && droplets.All(snapshot => Math.Abs(CpuParticleSnapshotLayout.Lane(snapshot, 0, 1)) < 1.5),
            $"Rain hits splash at the ground ({splash[^1]} droplets).");

        // #347 the event keeps the particle's Velocity: the same readers, put where the velocity points instead of where the event was.
        var (_, carried) = Run(ReadVelocity(fireworks), "Sparks", sparks.FindIndex(value => value != 0) / 30.0); // the frame they are born in
        Require(carried.Count == ParticleSamples.FireworksSparksPerEvent, $"The Sparks of one rocket: {carried.Count}.");
        var rise = carried.Average(snapshot => CpuParticleSnapshotLayout.Lane(snapshot, 0, 1));
        Require(rise is > 3.1 and < 4.1, $"A rocket launched at 9 m/s with a gravity of 6 dies at 0.9 s with 3.6 m/s: {rise}.");
        var (_, falling) = Run(ReadVelocity(ParticleSamples.CpuEventRain()), "Splash", 2.0, source: "Rain");
        Require(falling.Count > 0 && falling.Average(snapshot => CpuParticleSnapshotLayout.Lane(snapshot, 0, 1)) < -7, "An Emit Event keeps the velocity of the drop.");
        Require(PointSetTable.Extract(fireworks).Sets.All(set => set.VelocityColumn is null) && PointSetTable.Extract(ReadVelocity(fireworks)).Sets.Single() is { VelocityColumn: 0 },
            "Velocity is stored only when something reads it.");

        // #347 event names: a set reads one name or any; two Emit Events of a particle in one step are one point.
        var rain = ParticleSamples.CpuEventRain();
        GraphSnapshot Reads(GraphSnapshot graph, string name) => Map(graph, node => node.Kind.Value == PointSetTable.EventsKind ? With(node, EventNames.Parameter, name) : node);
        var twice = EmitTwice(rain, "Hit", "Again");
        var (any, _) = Run(twice, "Splash", 2.0, source: "Rain");
        Require(any.SequenceEqual(splash), $"Two Emit Events in one step are one point: {string.Join(",", any)}, one Emit Event {string.Join(",", splash)}.");
        foreach (var name in new[] { "Hit", "Again" })
            Require(Run(Reads(twice, name), "Splash", 2.0, source: "Rain").Counts.SequenceEqual(splash), $"The point has both names; '{name}' reads it.");
        var half = EmitTwice(rain, "Hit", "Never", wireSecond: false);
        Require(Run(Reads(half, "Never"), "Splash", 2.0, source: "Rain").Counts.All(value => value == 0), "A name that is not fired gives no point.");
        Reject(Reads(twice, "Hits"), "reads the event 'Hits', which no Emit Event of 'Rain' fires. Its events are: 'Again', 'Hit'.");
        Reject(Reads(rain, "Hit"), "Write 'Hit' into Event name");
        var rainSystem = twice.Nodes.Single(node => node.Name == "Rain");
        Require(EventNames.Of(rainSystem).SequenceEqual(["Again", "Hit"]) && EventNames.Of(rain.Nodes.Single(node => node.Name == "Rain")).SequenceEqual([""]),
            "The names of a system are sorted; no name is the empty one.");

        // The cap and the one-frame delay: 5000 rockets die in the same frame; the next frame spawns one spark for
        // each of the first 4096 events (the rest are dropped and counted), none in the frame they die.
        var capped = Map(fireworks, node => node.Name switch
        {
            "Rockets" or "Sparks" => With(node, "capacity", 8000),
            "Initial Burst" when Parent(fireworks, node) == "Rockets" => With(node, "value", 5000.0),
            "Life" when Parent(fireworks, node) == "Rockets" => With(node, "value", .05),
            "× 40 per event" => With(node, "b", 1.0),
            _ => node
        });
        capped = Map(capped, node => node.Kind.Value == "EmitterRate" && Parent(fireworks, node) == "Rockets" ? With(node, "rate", 0.0) : node);
        var rockets = new List<uint>();
        var (cappedSparks, _) = Run(capped, "Sparks", .3, rockets);
        var first = cappedSparks.FindIndex(value => value != 0);
        Require(first >= 2 && rockets[first - 2] == 5000 && rockets[first - 1] == 0 && cappedSparks[first] == 4096 && cappedSparks[^1] == 4096,
            $"At most 4096 events a system a frame, read one frame late: rockets {string.Join(",", rockets)}, sparks {string.Join(",", cappedSparks)}.");

        // #562: births are counted from the events of the frame before, so the block GPU particles read holds those too: nothing in the
        // frame the rockets die, all of them in the next one.
        var read = new List<uint>();
        var reader = ParticleSamples.Create(ParticleSamples.PointSetBandName).Nodes.Single(node => node.Name == "Dots");
        var state = GpuParticleEditorService.ReadState(reader);
        reader = GpuParticleEditorService.WithState(reader, state with { Program = state.Program with { Kernels = [.. state.Program.Kernels.Select(kernel => kernel with
        {
            Nodes = [.. kernel.Nodes.Select(node => node.Resource == "Band" ? node with { Resource = ParticleSamples.FireworksEventSet } : node)]
        })] } });
        rockets.Clear();
        Run(capped with { Nodes = [.. capped.Nodes, reader] }, "Rockets", .3, rockets, "Rockets", host =>
        {
            Check(gpuData(host, new byte[16], 0, null, 0, out var size));
            var words = new uint[size];
            Check(gpuData(host, new byte[16], 0, words, size, out _));
            read.Add(words[words[26] + 1]);
        });
        Require(rockets[first - 1] == 0 && read[first - 1] == 0 && read[first] == 4096 && read[first + 1] == 0,
            $"GPU particles read the events their births were counted from: {string.Join(",", read)}.");

        // Event Points name a CPU system of this effect.
        Reject(Map(fireworks, node => node.Kind.Value == PointSetTable.EventsKind ? With(node, "system", "Comets") : node),
            "not a particle system of this effect");
    }

    // Read Point Attributes becomes Read Point Attribute of Velocity, on the same wires.
    internal static GraphSnapshot ReadVelocity(GraphSnapshot graph)
    {
        var reads = graph.Nodes.Where(node => node.Kind.Value == "PointSetRead").Select(node => node.Id).ToHashSet();
        var definition = GraphNodeDefinition.Find(new("PointSetReadAttribute"))!;
        return new(graph.Nodes.Select(node => reads.Contains(node.Id)
                ? With(With(new GraphNodeSnapshot(node.Id, definition.Kind, node.Name, node.X, node.Y, definition.PortType, definition.PortCategory, Parameters: []),
                    "attribute", PointSetTable.VelocityAttribute), "type", "Float3")
                : node.ChildGraph is { } child ? node with { ChildGraph = ReadVelocity(child) } : node).ToArray(),
            graph.Connections.Select(edge => reads.Contains(edge.SourceNodeId) && edge.SourcePortId is "Position" or "Normal" ? edge with { SourcePortId = "value" } : edge).ToArray());
    }

    // The graph's Emit Event with the name `first`, and one more of the name `second` behind it (or beside it, without a wire).
    private static GraphSnapshot EmitTwice(GraphSnapshot graph, string first, string second, bool wireSecond = true)
    {
        if (graph.Nodes.FirstOrDefault(node => node.Kind.Value == EventNames.EmitKind) is not { } emit)
            return graph with { Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = EmitTwice(child, first, second, wireSecond) } : node).ToArray() };
        var next = With(emit with { Id = Guid.NewGuid() }, EventNames.Parameter, second);
        var edges = graph.Connections.Select(edge => wireSecond && edge.SourceNodeId == emit.Id ? edge with { SourceNodeId = next.Id } : edge);
        if (wireSecond) edges = edges.Append(new GraphConnectionSnapshot(emit.Id, next.Id, "signal", "then"));
        return new([.. graph.Nodes.Select(node => node.Id == emit.Id ? With(node, EventNames.Parameter, first) : node), next], edges.ToArray());
    }

    // Every node of the graph and its children, mapped.
    private static GraphSnapshot Map(GraphSnapshot graph, Func<GraphNodeSnapshot, GraphNodeSnapshot> map) => graph with
    {
        Nodes = graph.Nodes.Select(node => map(node.ChildGraph is { } child ? node with { ChildGraph = Map(child, map) } : node)).ToArray()
    };

    // The name of the top-level node whose child graphs hold `node`.
    private static string? Parent(GraphSnapshot root, GraphNodeSnapshot node)
    {
        static bool Holds(GraphSnapshot graph, Guid id) => graph.Nodes.Any(item => item.Id == id || item.ChildGraph is { } child && Holds(child, id));
        return root.Nodes.FirstOrDefault(top => top.ChildGraph is { } child && Holds(child, node.Id))?.Name;
    }

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, string id, object value)
    {
        var type = value is string ? "string" : value is int ? "int" : "float";
        var element = JsonSerializer.SerializeToElement(value is int number && type == "float" ? (double)number : value);
        return node with { Parameters = [.. node.Parameters?.Where(parameter => parameter.Id != id) ?? [], new NodeParameterSnapshot(id, type, element)] };
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GpuData(ulong host, byte[] container, ulong instanceId, uint[]? output, uint capacity, out uint words);
}
