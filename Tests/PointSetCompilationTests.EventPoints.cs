using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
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

        // Runs `graph` frame by frame (1/30 s) up to `seconds`; returns each frame's particle count of `reader` and the
        // last frame's snapshots of it.
        (List<uint> Counts, List<byte[]> Snapshots) Run(GraphSnapshot graph, string reader, double seconds, List<uint>? sourceCounts = null, string source = "Rockets")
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

        // The samples: the rocket dies at 0.9 s about 10 m up; each of its sparks has its own direction, evenly over a sphere.
        foreach (var (sample, system, perRocket) in new[] { ("CpuEventFireworks", "Sparks", ParticleSamples.FireworkStarsPerRocket), (ParticleSamples.PointSetFireworksName, "Outline", 140) })
        {
            var (born, stars) = Run(ParticleSamples.Create(sample), system, 1.2);
            Require(born.All(value => value % perRocket == 0) && born[^1] == perRocket, $"{sample}: {perRocket} sparks for the rocket that died: {string.Join(",", born)}.");
            Require(stars.Average(snapshot => CpuParticleSnapshotLayout.Lane(snapshot, 0, 1)) is > 8 and < 13, $"{sample}: the sparks start where the rocket died.");
        }

        // Rain splash: Compare → Emit Event in Update records each hit; the splash droplets start at the ground.
        var (splash, droplets) = Run(ParticleSamples.Create("CpuEventRainSplash"), "Splash", 2.0, source: "Rain");
        Require(splash[^1] > 0 && droplets.All(snapshot => Math.Abs(CpuParticleSnapshotLayout.Lane(snapshot, 0, 1)) < 1.5),
            $"Rain hits splash at the ground ({splash[^1]} droplets).");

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

        // Event Points name a CPU system of this effect.
        Reject(Map(fireworks, node => node.Kind.Value == PointSetTable.EventsKind ? With(node, "system", "Comets") : node),
            "not a particle system of this effect");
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
}
