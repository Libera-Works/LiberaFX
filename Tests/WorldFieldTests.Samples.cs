using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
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
        var implode = ParticleSamples.Create("FieldImplodeExplode");
        GraphValidator.ValidateDocument(implode);
        var implodeTable = WorldFieldTable.Extract(implode);
        var shock = implodeTable.Fields[implodeTable.Find(ParticleSamples.ImplodeShock)];
        Require(shock.Delay == .6 && shock.Growth == 12 && shock.Shell == 1.5 && shock.Strength < 0 &&
            implodeTable.Fields[implodeTable.Find(ParticleSamples.ImplodeGather)].TimeShape == WorldFieldTimeShape.Burst,
            "The shock waits for the gather, then grows as a shell.");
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

        // GpuRibbonDust: every ribbon passes the path's third knot at 2 s (u = 0.2, where the bundle is thin), so Near is strong
        // there at 3 s, not yet at 1 s and no longer at 8 s, when the Trails have left. The ribbons fit a Derived Field's 4,096 points.
        var dust = ParticleSamples.Create(ParticleSamples.RibbonDustName);
        GraphValidator.ValidateDocument(dust);
        double Near(double seconds) => LiberaFx.Services.Bake.FieldSampler.Sample(dust, "Near", seconds, [-1.5, 5.6, 1], PreviewNativeLibrary.ResolveLibraryPath())[3];
        var (early, passing, gone) = (Near(1), Near(3), Near(8));
        Require(early == 0 && passing > .8 && gone == 0, $"The ribbons light the dust they pass: influence {early} → {passing} → {gone}.");
        // #350: Carry (Ribbon speed × Near) carries the dust along the path where a ribbon is.
        double[] Carried(double seconds, double[] place) => LiberaFx.Services.Bake.FieldSampler.Sample(dust, "Carry", seconds, place, PreviewNativeLibrary.ResolveLibraryPath());
        var carried = Carried(3, [-1.5, 5.6, 1]);
        var pace = Math.Sqrt(carried[0] * carried[0] + carried[1] * carried[1] + carried[2] * carried[2]);
        Require(pace is > 2 and < 20 && carried[0] > 0, $"The dust near a ribbon is carried along: {carried[0]:0.##}, {carried[1]:0.##}, {carried[2]:0.##} m/s.");
        Require(Carried(1, [-1.5, 5.6, 1])[..3].All(value => value == 0), "No ribbon, nothing is carried.");
        Require(ParticleSamples.RibbonDustRibbons * ParticleSamples.RibbonDustTrailPoints * 2 <= 4096, "The Derived Field reads all of the ribbons.");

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
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size * 512);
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
                    double Lane(int lane) => CpuParticleSnapshotLayout.Lane(memory, lane);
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
                // Implode, then explode: the dust on the 4 m sphere falls in during the gather (0.6 s), then the
                // growing shell throws it back out beyond where it started.
                double[] Radii(GraphSnapshot graph)
                {
                    var host = Host(graph);
                    try
                    {
                        var radii = new List<double>();
                        for (var frame = 0; frame <= 150; ++frame)
                        {
                            Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                            if (frame is 1 or 36 or 150)
                                radii.Add(Positions(host, graph, "Dust").Average(p => Math.Sqrt(p.X * p.X + p.Y * p.Y + p.Z * p.Z)));
                        }
                        return [.. radii];
                    }
                    finally { Check(release(host)); }
                }
                var implodeRadii = Radii(implode);
                Require(implodeRadii[1] < implodeRadii[0] - 1 && implodeRadii[2] > implodeRadii[0],
                    $"The dust falls in, then the shock wave throws it out: {string.Join(", ", implodeRadii)}.");
                // Field kinds samples (docs/design/field-kinds.md): measures of a system at the given frames.
                double[] Track(string sample, string system, int[] at, Func<(double X, double Y, double Z)[], double> measure)
                {
                    var graph = ParticleSamples.Create(sample);
                    GraphValidator.ValidateDocument(graph);
                    var host = Host(graph);
                    try
                    {
                        var values = new List<double>();
                        for (var frame = 0; frame <= at.Max(); ++frame)
                        {
                            Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                            if (at.Contains(frame)) values.Add(measure(Positions(host, graph, system)));
                        }
                        return [.. values];
                    }
                    finally { Check(release(host)); }
                }
                static double Radius((double X, double Y, double Z) p) => Math.Sqrt(p.X * p.X + p.Y * p.Y + p.Z * p.Z);
                // Noise inside Bounds: the dust churns (it moves) but stays within the 3.5 m ball.
                var churn = Track("FieldNoiseSphere", "Dust", [1, 240], points => points.Average(Radius));
                var outside = Track("FieldNoiseSphere", "Dust", [240], points => points.Count(p => Radius(p) > 3.6))[0];
                Require(Math.Abs(churn[1] - churn[0]) > .05 && churn[1] < 3 && outside < 20,
                    $"Masked noise swirls the dust inside its ball: mean radius {string.Join(" → ", churn)}, {outside} outside.");
                // The Fluid puff carries the smoke along +X as a ring.
                var puff = Track("FieldVortexPuff", "Smoke", [1, 120], points => points.Average(p => p.X));
                Require(puff[1] > puff[0] + .3, $"The vortex puff travels along +X: mean x {string.Join(" → ", puff)}.");
                // Four Fields: Pull and Swirl keep smoke all the way to the hole until 2.5 s, then Push leaves none within 3 m.
                var middle = Track("FieldSmokeSwirl", "Puffs", [149, 180], points => points.Count(p => Math.Sqrt(p.X * p.X + p.Z * p.Z) < 3));
                Require(middle[0] > 50 && middle[1] == 0, $"Push clears the smoke out of the middle: {string.Join(" → ", middle)} puffs within 3 m.");
                // Pull gathers the dust from the 2 m sphere onto the web (on the 1 m Shell, chords inside it).
                // #111: the dust gathers onto the SDF torus (1.5 m ring, 0.4 m tube) and stays near its surface.
                static double Torus((double X, double Y, double Z) p) =>
                    Math.Abs(Math.Sqrt(Math.Pow(Math.Sqrt(p.X * p.X + p.Z * p.Z) - 1.5, 2) + p.Y * p.Y) - .4);
                var crawl = Track("FieldSdfCrawl", "Dust", [1, 240], points => points.Average(Torus));
                Require(crawl[0] > .5 && crawl[1] < .2, $"The SDF Field gathers the dust onto the ring: mean distance {string.Join(" → ", crawl)}.");
                var web = Track("FieldWebLines", "Dust", [1, 180], points => points.Average(Radius));
                Require(web[1] < web[0] - .4, $"The Derived Field pulls the dust onto the web: mean radius {string.Join(" → ", web)}.");
                // #120 Particle Fields: the Dust reads only Stream, the Swarm's velocity: it turns with the Swarm, and stays put without Stream.
                double Spin(GraphSnapshot graph)
                {
                    GraphValidator.ValidateDocument(graph);
                    var host = Host(graph);
                    try
                    {
                        (double X, double Y, double Z)[] before = [];
                        for (var frame = 0; frame <= 120; ++frame)
                        {
                            Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                            if (frame == 110) before = Positions(host, graph, "Dust");
                        }
                        var after = Positions(host, graph, "Dust");
                        return Enumerable.Range(0, Math.Min(before.Length, after.Length)).Average(index =>
                        {
                            var turn = Math.Atan2(after[index].Z, after[index].X) - Math.Atan2(before[index].Z, before[index].X);
                            return Math.Abs(Math.IEEERemainder(turn, 2 * Math.PI));
                        });
                    }
                    finally { Check(release(host)); }
                }
                var vortex = ParticleSamples.Create("FieldParticleVortex");
                var spinning = Spin(vortex);
                var streamLayer = GraphLayers.Find(vortex, GraphLayer.Field)!;
                var calm = streamLayer.ChildGraph!.Nodes.Single(node => node.Name == ParticleSamples.ParticleVortexStream);
                var stopped = Spin(ReplaceNode(vortex, calm with
                {
                    Parameters = calm.Parameters!.Select(item => item.Id == "strength"
                        ? item with { Value = global::System.Text.Json.JsonSerializer.SerializeToElement(0d) } : item).ToArray()
                }));
                Require(spinning > .05 && spinning > 5 * stopped,
                    $"The Dust turns in the wind the Swarm makes: {spinning:0.###} rad vs {stopped:0.###} rad without Stream (frames 110 → 120).");
                var parent = ParticleSamples.Create("FieldParentExplosion");
                GraphValidator.ValidateDocument(parent);
                var parentTable = WorldFieldTable.Extract(parent);
                var wake = parentTable.Fields[parentTable.Find(ParticleSamples.ParentExplosionWake)];
                Require(wake.IsLocal && wake.Gather is { Source: WorldFieldGatherSource.Cpu, Channel: WorldFieldGatherChannel.Velocity } &&
                    parentTable.SystemTags(parent.Nodes.Single(node => node.Name == "Blast")).Contains(WorldFieldTable.GatherTag(parentTable.Find("Wake"))),
                    $"The parent's Blast feeds Wake, a Local Particle Field: local {wake.IsLocal}, {wake.Gather}.");
                var parentPackage = SpawnableGroupPackage.Compile(parent);
                Require(parentPackage.Templates.Count == 1, $"The child Debris group compiles as a template: {parentPackage.Templates.Count}.");

                var lingering = Spread(explosion);
                var still = Spread(WithLinger(explosion, 0));
                Require(lingering[1] > lingering[0] + .5 && lingering[2] - lingering[1] > 2 * (still[2] - still[1]),
                    $"The blast blows the dust out and Linger keeps it drifting: {string.Join(", ", lingering)} vs {string.Join(", ", still)}.");

                // In a world: the Blast pushes the game's rigid bodies once, and a hand pulls the plasma.
                (double MeanX, uint Held, uint Impulses) InWorld(bool withHand)
                {
                    Check(createWorld(8, 0, out var world));
                    var plasmaHost = Host(plasma);
                    var explosionHost = Host(explosion);
                    try
                    {
                        var basis = UnityBasis;
                        var hand = new LiberaExternalFieldShape
                        {
                            Center = [1.4, 0, 0], Axes = [1, 0, 0, 0, 1, 0, 0, 0, 1], Extent = [.2, 0, 0], Velocity = [0, 0, 0],
                            Strength = 1, Channels = [0, 0, 0, 0]
                        };
                        if (withHand) Check(setShape(world, 1, ["Libera.Hand.Right"], 1, ref hand, ref basis, null, 0));
                        var frames = new EffectFrame[2];
                        var events = new LiberaFieldPhysicsEvent[4];
                        var impulses = 0u;
                        var sideX = new List<double>();
                        for (var frame = 0; frame <= 180; ++frame)
                        {
                            frames[0] = new EffectFrame { Host = plasmaHost, Time = frame / 60.0, Delta = frame == 0 ? 0 : 1 / 60.0 };
                            frames[1] = new EffectFrame { Host = explosionHost, Time = frame / 60.0, Delta = frame == 0 ? 0 : 1 / 60.0 };
                            Check(advanceWorld(world, frames, 2, frames.Max(entry => entry.Delta)));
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
