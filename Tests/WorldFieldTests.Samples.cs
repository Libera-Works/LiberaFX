using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// The W7 samples: FieldExplosion (a burst with physics that lingers in the air) and
// FieldPlasmaBall (sparks on a glass ball that reach for a hand the game registers).
internal static partial class WorldFieldTests
{
    private static void FieldSamples()
    {
        var explosion = ParticleSamples.Create("FieldExplosion");
        var plasma = ParticleSamples.Create("FieldPlasmaBall");
        GraphValidator.ValidateDocument(explosion);
        GraphValidator.ValidateDocument(plasma);
        var table = WorldFieldTable.Extract(explosion);
        var blast = table.Fields[table.Find(ParticleSamples.ExplosionBlast)];
        Require(blast.TimeShape == WorldFieldTimeShape.Burst && blast.Physics && blast.Linger == 1.5 && blast.Strength < 0 &&
            table.Fields[table.Find(ParticleSamples.ExplosionAir)].Kind == WorldFieldKind.CollectFields, "The Blast is a lingering burst with physics.");
        var plasmaTable = WorldFieldTable.Extract(plasma);
        var arcs = plasmaTable.Find(ParticleSamples.PlasmaArcs);
        Require(plasmaTable.Fields[plasmaTable.Find(ParticleSamples.PlasmaHand)].Kind == WorldFieldKind.CollectExternal && plasmaTable.Fields[arcs].Memory,
            "The plasma ball reads the Hand and remembers its sparks.");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var read = Export<FieldRead>("libera_spawnable_host_cpu_field_read");
            var createWorld = Export<CreateWorld>("libera_effect_world_create");
            var advanceWorld = Export<AdvanceWorld>("libera_effect_world_advance");
            var releaseWorld = Export<ReleaseWorld>("libera_effect_world_release");
            var setShape = Export<SetExternalShape>("libera_effect_world_set_external_shape");
            var physics = Export<PhysicsEvents>("libera_effect_world_physics_events");
            var memory = Marshal.AllocHGlobal(80 * 512);
            ulong Host(GraphSnapshot graph)
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                return host;
            }
            (double X, double Y, double Z)[] Positions(ulong host, GraphSnapshot graph, string system)
            {
                var key = graph.Nodes.Single(node => node.Name == system).Id.ToByteArray(true);
                Check(count(host, key, out var alive));
                return Enumerable.Range(0, (int)alive).Select(index =>
                {
                    Check(particle(host, key, (uint)index, memory));
                    double Lane(int lane) => BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, 8 + lane * 8));
                    return (Lane(0), Lane(1), Lane(2));
                }).ToArray();
            }
            try
            {
                // The explosion on its own, as in the preview: the dust is blown out and, with Linger,
                // keeps drifting after the 0.15 s burst; without Linger it soon stops.
                double[] Spread(GraphSnapshot graph)
                {
                    var host = Host(graph);
                    try
                    {
                        var radii = new List<double>();
                        for (var frame = 0; frame <= 90; ++frame)
                        {
                            Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                            if (frame is 1 or 18 or 90)
                                radii.Add(Positions(host, graph, "Dust").Average(p => Math.Sqrt(p.X * p.X + p.Z * p.Z)));
                        }
                        return [.. radii];
                    }
                    finally { Check(release(host)); }
                }
                var lingering = Spread(explosion);
                var still = Spread(WithLinger(explosion, 0));
                Require(lingering[1] > lingering[0] + .5 && lingering[2] - lingering[1] > 2 * (still[2] - still[1]),
                    $"The blast blows the dust out and Linger keeps it drifting: {string.Join(", ", lingering)} vs {string.Join(", ", still)}.");

                // In a world: the Blast pushes the game's rigid bodies once, and a hand pulls the plasma.
                (double MeanX, uint Held, uint Impulses) InWorld(bool withHand)
                {
                    Check(createWorld(8, 2, out var world));
                    var plasmaHost = Host(plasma);
                    var explosionHost = Host(explosion);
                    try
                    {
                        var basis = UnityBasis;
                        var hand = new LiberaExternalFieldShape
                        {
                            Center = [1.4, 0, 0], Axes = [1, 0, 0, 0, 1, 0, 0, 0, 1], Extent = [.2, 0, 0], Velocity = [0, 0, 0]
                        };
                        if (withHand) Check(setShape(world, 1, ["Libera.Hand.Right"], 1, ref hand, ref basis));
                        var frames = new EffectFrame[2];
                        var events = new LiberaFieldPhysicsEvent[4];
                        var impulses = 0u;
                        var sideX = new List<double>();
                        for (var frame = 0; frame <= 180; ++frame)
                        {
                            frames[0] = new EffectFrame { Host = plasmaHost, Time = frame / 60.0, Delta = frame == 0 ? 0 : 1 / 60.0 };
                            frames[1] = new EffectFrame { Host = explosionHost, Time = frame / 60.0, Delta = frame == 0 ? 0 : 1 / 60.0 };
                            Check(advanceWorld(world, frames, 2));
                            foreach (var item in frames) Check(item.Result);
                            Check(physics(world, ref basis, events, (uint)events.Length, out var sent));
                            impulses += (uint)events.Take((int)sent).Count(item => item.Impulse == 1);
                            if (frame >= 120) sideX.AddRange(Positions(plasmaHost, plasma, "Sparks").Select(p => p.X));
                        }
                        Check(read(plasmaHost, new byte[16], 0, (uint)arcs, 0, memory, 512, out var held));
                        return (sideX.Average(), held, impulses);
                    }
                    finally
                    {
                        Check(release(plasmaHost));
                        Check(release(explosionHost));
                        Check(releaseWorld(world));
                    }
                }
                var reaching = InWorld(true);
                var alone = InWorld(false);
                Require(reaching.Impulses == 1, $"The Blast pushes the game's rigid bodies once: {reaching.Impulses}.");
                Require(reaching.MeanX > alone.MeanX + .25 && reaching.Held >= 6,
                    $"The sparks gather toward the hand (mean x {reaching.MeanX} vs {alone.MeanX}) and Arcs holds them for the filaments ({reaching.Held}).");
            }
            finally { Marshal.FreeHGlobal(memory); }
        }
        finally { NativeLibrary.Free(library); }
    }

    private static GraphSnapshot WithLinger(GraphSnapshot graph, double linger) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = WithLinger(child, linger) }
            : node.Kind.Value == "WorldFieldPublishAttractor" ? node with
            {
                Parameters = [.. node.Parameters!.Where(item => item.Id != "linger"), new NodeParameterSnapshot("linger", "float", global::System.Text.Json.JsonSerializer.SerializeToElement(linger))]
            } : node).ToArray()
    };
}
