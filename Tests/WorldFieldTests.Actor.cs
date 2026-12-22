using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// Actor Field (#100, docs/design/actor-field.md): per-shape strength and Channels, Push Around,
// effects a shape ignores, the C ABI checks, and the FieldActorSwarm sample.
internal static partial class WorldFieldTests
{
    private const string PushEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e36";

    private static GraphNodeSnapshot External(string name, double radius, double strength, int push) =>
        Node("WorldFieldCollectExternal") with
        {
            Parameters = GraphLayers.WithTags([Parameter("fieldName", "string", name), Parameter("radius", "float", radius),
                Parameter("strength", "float", strength), Parameter("push", PushEnum, push)], ["Libera.Hand"])
        };

    // Pebble (Shapes: velocity z, distance, inside, force x) and Spinner (Spin, Around, radius 2:
    // force xyz, Channels x) read the shapes tagged Libera.Hand; particles at x = 1 and 2.
    internal static GraphSnapshot Spinner()
    {
        var fields = WithField(WithField(new GraphSnapshot([], []), External("Shapes", 1, 2, 0)), External("Spin", 2, 2, 1));
        var pebble = Reader("Pebble", fields, "Shapes", ("velocity", "z"), ("distance", null), ("inside", null), ("force", "x"));
        return Reader("Spinner", pebble, "Spin", ("force", "x"), ("force", "y"), ("force", "z"), ("channels", "x"));
    }

    // The engine fixture's Pebble (field-glue.txt) also carries Spinner and one GPU particle at x = 2 that reads Spin on
    // the GPU: Color = (Force xyz, Influence), Size = (Channels x, Channels w). The engines compare it with the CPU Spinner
    // particle 2 (field-actor.txt), so CPU and GPU read the same strength, Around push and Channels.
    internal static GraphSnapshot SpinnerWithGpu()
    {
        var spawn = GpuDsl.Compile("""
            @Position = float3(2, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 100;
            @Size = float2(1, 1);
            @Color = float4(0, 0, 0, 0);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            let force = worldField("Spin:force", @Position);
            let channels = worldField("Spin:channels", @Position);
            @Color = float4(force.x, force.y, force.z, worldField("Spin:influence", @Position));
            @Size = float2(channels.x, channels.w);
            """, "update", KernelStage.Update);
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with { Capacity = 4, InitialBurst = 1, SpawnRate = 0, Kernels = [spawn, update] }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuSpin", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
        var graph = Spinner();
        return graph with { Nodes = [.. graph.Nodes, gpu] };
    }

    private static void ActorFields()
    {
        // The compiler: Push Around is the Vortex force mode; anything but 0 and 1 is refused.
        var table = WorldFieldTable.Extract(Spinner());
        Require(table.Fields[table.Find("Shapes")].ForceMode == WorldFieldForceMode.Attract &&
            table.Fields[table.Find("Spin")].ForceMode == WorldFieldForceMode.Vortex, "Collect External Shapes reads Push Out / Around.");
        Expect(() => WorldFieldTable.Extract(WithField(new GraphSnapshot([], []), External("Bad", 1, 1, 2))), "Push must be 0 (out) or 1 (around)");
        Require(GpuWorldFields.Outputs["channels"] == 27, "GPU worldField(\"Name:channels\") is selector 27.");
        var spinner = Spinner();
        GraphValidator.ValidateDocument(spinner);
        var gpuSpinner = SpinnerWithGpu();
        GraphValidator.ValidateDocument(gpuSpinner);
        Require(SpawnableGroupPackage.Compile(gpuSpinner).CpuPrograms.Length > 0, "The fixture's GPU particle reads Spin next to the CPU Spinner.");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var createWorld = Export<CreateWorld>("libera_effect_world_create");
            var advanceWorld = Export<AdvanceWorld>("libera_effect_world_advance");
            var releaseWorld = Export<ReleaseWorld>("libera_effect_world_release");
            var setShape = Export<SetExternalShape>("libera_effect_world_set_external_shape");
            var removeShape = Export<RemoveExternalShape>("libera_effect_world_remove_external_shape");
            ulong Host(GraphSnapshot graph)
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                return host;
            }
            double[] Color(ulong host, GraphSnapshot graph, string system, long id)
            {
                var key = graph.Nodes.Single(node => node.Name == system).Id.ToByteArray(true);
                Check(count(host, key, out var alive));
                for (uint index = 0; index < alive; ++index)
                {
                    Check(particle(host, key, index, memory));
                    if (Marshal.ReadInt64(memory) != id) continue;
                    return Enumerable.Range(0, 4).Select(lane => CpuParticleSnapshotLayout.Lane(memory, 3 + lane)).ToArray();
                }
                throw new InvalidOperationException($"{system} particle {id} is not alive ({alive} alive).");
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

            var host = Host(spinner);
            var other = Host(spinner);
            Check(createWorld(4, 0, out var world));
            var unity = UnityBasis;
            try
            {
                var time = 0.0;
                void Step(int frames)
                {
                    var step = new EffectFrame[2];
                    for (var frame = 0; frame < frames; ++frame, time += .05)
                    {
                        step[0] = new EffectFrame { Host = host, Time = time, Delta = .05 };
                        step[1] = new EffectFrame { Host = other, Time = time, Delta = .05 };
                        Check(advanceWorld(world, step, 2, step.Max(entry => entry.Delta)));
                        foreach (var item in step) Check(item.Result);
                    }
                }
                // The Hand: a sphere of radius 0.5 at the origin, strength 0.5, Channels (0.1, 0.2, 0.3, 0.4); its
                // third axis (the spin axis) is +z. A second, far shape has other Channels and is not the nearest.
                var hand = new LiberaExternalFieldShape
                {
                    Center = [0, 0, 0], Axes = [1, 0, 0, 0, 1, 0, 0, 0, 1], Extent = [.5, 0, 0], Velocity = [0, 0, 0],
                    Strength = .5, Channels = [.1, .2, .3, .4]
                };
                Check(setShape(world, 1, ["Libera.Hand"], 1, ref hand, ref unity, null, 0));
                var far = hand with { Center = [9, 0, 0], Channels = [.9, .9, .9, .9] };
                Check(setShape(world, 2, ["Libera.Hand"], 1, ref far, ref unity, null, 0));
                Step(2);
                // Particle 1 at x = 1 is 0.5 outside the hand. Shapes (radius 1): w = 0.5, push 2 x 0.5 x 0.5 out.
                // Spin (radius 2, Around): w = 0.75, push 2 x 0.5 x 0.75 along z x (+x) = +y. Particle 2: w = 0.25.
                var pebble = Color(host, spinner, "Pebble", 1);
                Require(Near(pebble[1], .5) && pebble[2] == 0 && Near(pebble[3], .5), $"Shape strength scales the push: {string.Join(", ", pebble)}");
                var one = Color(host, spinner, "Spinner", 1);
                var two = Color(host, spinner, "Spinner", 2);
                Require(Near(one[0], 0) && Near(one[1], .75) && Near(one[2], 0) && Near(one[3], .1),
                    $"Around pushes along the axis x normal, and Channels come from the nearest shape: {string.Join(", ", one)}");
                Require(Near(two[1], .25) && Near(two[3], .1), $"Around fades with distance: {string.Join(", ", two)}");

                // The hand ignores the first effect: only the other one still reads it.
                Check(setShape(world, 1, ["Libera.Hand"], 1, ref hand, ref unity, [host], 1));
                Step(2);
                Require(Color(host, spinner, "Spinner", 1)[1] == 0 && Near(Color(other, spinner, "Spinner", 1)[1], .75),
                    "A shape skips the effects it ignores and still pushes the others.");
                Require(setShape(world, 1, ["Libera.Hand"], 1, ref hand, ref unity, [0xDEADBEEFUL], 1) != 0,
                    "An unknown ignored effect handle is rejected.");
                var nan = hand with { Strength = double.NaN };
                Require(setShape(world, 3, ["Libera.Hand"], 1, ref nan, ref unity, null, 0) != 0, "A non-finite strength is rejected.");
                var badChannels = hand with { Channels = [0, double.PositiveInfinity, 0, 0] };
                Require(setShape(world, 3, ["Libera.Hand"], 1, ref badChannels, ref unity, null, 0) != 0, "Non-finite Channels are rejected.");
                Check(removeShape(world, 1));
                Check(removeShape(world, 2));
            }
            finally
            {
                Check(releaseWorld(world));
                Check(release(host));
                Check(release(other));
            }

            // FieldActorSwarm: a player shape at the Scatter swarm drives it away, one at the Gather swarm draws it
            // in; when the shapes go, the Spring brings every particle back near its Home.
            var sample = ParticleSamples.Create("FieldActorSwarm");
            GraphValidator.ValidateDocument(sample);
            var swarms = WorldFieldTable.Extract(sample);
            Require(swarms.Fields.Count == 3 && swarms.Fields.All(field => field.Kind == WorldFieldKind.CollectExternal) &&
                swarms.Fields[swarms.Find(ParticleSamples.ActorSwarmCircle)].ForceMode == WorldFieldForceMode.Vortex,
                "FieldActorSwarm collects the player three ways (Out, Out, Around).");
            var swarmHost = Host(sample);
            Check(createWorld(2, 0, out var swarmWorld));
            try
            {
                var time = 0.0;
                void Run(int frames)
                {
                    var step = new EffectFrame[1];
                    for (var frame = 0; frame < frames; ++frame, time += 1 / 60.0)
                    {
                        step[0] = new EffectFrame { Host = swarmHost, Time = time, Delta = time == 0 ? 0 : 1 / 60.0 };
                        Check(advanceWorld(swarmWorld, step, 1, step.Max(entry => entry.Delta)));
                        Check(step[0].Result);
                    }
                }
                double Spread(string system, double x) =>
                    Positions(swarmHost, sample, system + " swarm").Average(p => Math.Sqrt((p.X - x) * (p.X - x) + (p.Y - 1) * (p.Y - 1) + p.Z * p.Z));
                Run(2);
                var scatterRest = Spread(ParticleSamples.ActorSwarmScatter, -ParticleSamples.ActorSwarmSpacing);
                var gatherRest = Spread(ParticleSamples.ActorSwarmGather, 0);
                // The player stands at each swarm center (Unity basis: metres, Y up).
                LiberaExternalFieldShape Player(double x) => new()
                {
                    Center = [x, 1, 0], Axes = [1, 0, 0, 0, 0, 1, 0, 1, 0], Extent = [.3, 0, 0], Velocity = [0, 0, 0],
                    Strength = 1, Channels = [0, 0, 0, 0]
                };
                var scatterPlayer = Player(-ParticleSamples.ActorSwarmSpacing);
                var gatherPlayer = Player(0);
                Check(setShape(swarmWorld, 1, [ParticleSamples.ActorSwarmTag], 1, ref scatterPlayer, ref unity, null, 0));
                Check(setShape(swarmWorld, 2, [ParticleSamples.ActorSwarmTag], 1, ref gatherPlayer, ref unity, null, 0));
                Run(30);
                var scattered = Spread(ParticleSamples.ActorSwarmScatter, -ParticleSamples.ActorSwarmSpacing);
                var gathered = Spread(ParticleSamples.ActorSwarmGather, 0);
                Check(removeShape(swarmWorld, 1));
                Check(removeShape(swarmWorld, 2));
                Run(600);
                var settled = Spread(ParticleSamples.ActorSwarmScatter, -ParticleSamples.ActorSwarmSpacing);
                Require(scattered > scatterRest + .3 && gathered < gatherRest - .1 && Math.Abs(settled - scatterRest) < .15,
                    $"FieldActorSwarm: Scatter {scatterRest:F3} -> {scattered:F3} -> {settled:F3}, Gather {gatherRest:F3} -> {gathered:F3}.");
            }
            finally
            {
                Check(releaseWorld(swarmWorld));
                Check(release(swarmHost));
            }
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            NativeLibrary.Free(library);
        }
    }
}
