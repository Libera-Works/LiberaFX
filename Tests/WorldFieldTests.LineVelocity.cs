using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// Line Velocity Field (#350, docs/design/line-velocity-field.md): how it lowers, and what a running effect reads from two
// Trails whose heads move at 2 and 4 m/s.
internal static partial class WorldFieldTests
{
    private const string LineTopology = "Lines";

    private static void LineVelocity()
    {
        Expect(() => WorldFieldTable.Extract(Fields([Kind(WorldFieldTable.LineVelocityKind, "V")])), "choose the topology whose lines it reads");
        Expect(() => WorldFieldTable.Extract(Fields([Kind(WorldFieldTable.LineVelocityKind, "V", ("topology", LineTopology), ("radius", 0d))])), "Radius must be positive");

        // The lines are built once for the two Fields that read them, and only this topology keeps velocities.
        var graph = Movers(local: false);
        GraphValidator.ValidateDocument(graph);
        var table = WorldFieldTable.Extract(graph);
        var row = table.Fields[table.Find("Speed")];
        Require(row is { Kind: WorldFieldKind.CollectParticles, Shape: WorldFieldShape.Ribbon, SelfOnly: true, LineVelocity: true, DerivedTopology: LineTopology },
            "A Line Velocity Field reads this effect's own lines.");
        var set = WorldFieldTable.DerivedTopologies(graph).Single();
        Require(set.Velocities && set.Tags.Count == 2 && row.QueryTags.All(set.Tags.Contains), "A Derived Field of the same topology shares the lines.");
        var plain = Fields([Kind("WorldFieldDerived", "A", ("source", 1d), ("topology", LineTopology)), Kind("WorldFieldDerived", "B", ("source", 1d), ("topology", LineTopology))]);
        Require(WorldFieldTable.DerivedTopologies(plain) is { Count: 2 } alone && alone.All(item => !item.Velocities && item.Tags.Count == 1),
            "Without a Line Velocity Field nothing keeps velocities.");

        // GPU particles read the Field, but cannot make its lines.
        var made = TopologyLayerTests.GpuParticles(Node(TopologyLayer.TrailKind.Value, Parameter("points", "int", 16)));
        made = WithField(made, Kind(WorldFieldTable.LineVelocityKind, "Speed", ("topology", "Wake")));
        Expect(() => SpawnableGroupPackage.Compile(made), "Use a CPU particle system for the heads of the lines");

        // The place (1, 5) lies on the slow line and (1, 10) on the fast one; (1, 5.5) is half the Radius away from the slow one.
        var world = Read(graph, 60);
        Near(world, [2, 4, 1], "The lines give the speed of their heads; Multiply fades it with the distance");
        Require(Read(Movers(local: true), 60).SequenceEqual(world), "In a Local Field graph the node reads the same.");
        // The same at other frame rates, with a fixed step, and when the effect itself is moved and turned.
        foreach (var rate in new[] { 24, 50, 144 }) Near(Read(graph, rate), [2, 4, 1], $"At {rate} frames a second");
        foreach (var rate in new[] { 24, 144 }) Near(Read(graph with { FixedStepRate = 60 }, rate), [2, 4, 1], $"With a fixed step at {rate} frames a second");
        Near(Read(graph, 60, teleport: true), [2, 4, 1], "A jump of the effect");

        MovingRibbon();

        // The numbers that the GPU dust of every engine is compared with (Tests/Engines/line_velocity.py).
        var (slow, fast) = LineCarryOnCpu();
        Require(Math.Abs(slow - 1.69) < .03 && Math.Abs(fast - 2.89) < .03, $"The slow line carries its dust 1.69 m, the fast one 2.89 m: {slow}, {fast}.");

        static void Near(double[] values, double[] expected, string what) =>
            Require(values.Zip(expected).All(pair => Math.Abs(pair.First - pair.Second) < 1e-3), $"{what}: {string.Join(", ", values)}, expected {string.Join(", ", expected)}.");
    }

    // The Force along x (Velocity × Strength 1) of Speed on both lines and of Carry beside the slow one, after a second.
    private static double[] Read(GraphSnapshot graph, int framesPerSecond, bool teleport = false)
    {
        var table = WorldFieldTable.Extract(graph);
        using var native = new BakeHost(PreviewNativeLibrary.ResolveLibraryPath());
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var host = native.Create(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        try
        {
            var setOwner = Marshal.GetDelegateForFunctionPointer<SetOwner>(
                NativeLibrary.GetExport(library, "libera_spawnable_host_set_owner_matrix"));
            var peak = 0d;
            for (var frame = 0; frame <= framesPerSecond; ++frame)
            {
                // Every 10 frames the owner jumps 500 m and turns a quarter around Y, the last time 5 frames before the end: a Field
                // reads the lines of the step before, so in the frame of a jump they are still at the old place.
                if (teleport) Check(setOwner(host, (frame + 5) / 10 % 2 == 0 ? [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1] : [0, 0, 1, 500, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1]));
                native.Check(native.Advance(host, frame / (double)framesPerSecond, frame == 0 ? 0 : 1d / framesPerSecond), "step");
                // Turned, x points to -z: the velocity turns with the effect.
                if (teleport && frame == 50)
                {
                    var turned = native.Sample(host, (uint)table.Find("Speed"), [500, 5, -1]);
                    Require(Math.Abs(turned[0]) < 1e-3 && Math.Abs(turned[2] + 2) < 1e-3, $"The velocity turns with the effect: {turned[0]}, {turned[2]}.");
                }
                foreach (var x in new[] { .02, .5 }) // at the start of the line, and in it
                    if (frame > 0) peak = Math.Max(peak, Math.Abs(native.Sample(host, (uint)table.Find("Speed"), [x, 5, 0])[0]));
            }
            Require(peak is > 1.99 and < 2.01, $"No frame read a velocity above the head's: {peak}.");
            var speed = native.Sample(host, (uint)table.Find("Speed"), [1, 5, 0, 1, 10, 0]);
            return [speed[0], speed[BakeHost.SampleStride], native.Sample(host, (uint)table.Find("Carry"), [1, 5.5, 0])[0]];
        }
        finally { native.Release(host); NativeLibrary.Free(library); }
    }

    // #84: a Derived Field of a topology follows its ribbon: what the ribbon has reached is inside, and what it has left is not.
    // One head at x = 2 x age, whose Trail keeps a quarter of a second: half a metre, which ends at the head.
    private static void MovingRibbon()
    {
        var close = Kind("WorldFieldDerived", "Close", ("source", 1d), ("topology", LineTopology), ("radius", .2));
        var fields = Fields([close]);
        fields = fields with { Nodes = [.. fields.Nodes, TrailHeads("Heads", LineTopology, 1, [0, 0, 0], [0, 5, 0], [2, 0, 0], fasterById: true, [0, 0, 0], maxAge: .25)] };
        var graph = Staying(Reader("Leaf", fields, "Close", ("force", "x"), ("force", "y"), ("influence", null), ("count", null)));
        var field = (uint)WorldFieldTable.Extract(graph).Find("Close");
        using var native = new BakeHost(PreviewNativeLibrary.ResolveLibraryPath());
        var host = native.Create(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        try
        {
            for (var frame = 0; frame <= 120; ++frame)
            {
                native.Check(native.Advance(host, frame / 60d, frame == 0 ? 0 : 1 / 60d), "step");
                if (frame is not (30 or 60 or 120)) continue;
                var head = frame / 30d;
                // In its middle, beside it at half the radius, in front of it, and where it was before.
                double[] read = [Reaches(head - .25, 5), Reaches(head - .25, 5.1), Reaches(head + .3, 5), Reaches(head - .9, 5), Reaches(head - .25, 5.3)];
                Require(read[0] > .95 && read[1] > .05 && read[1] < read[0] && read.Skip(2).All(value => value == 0),
                    $"The Field is where the ribbon is at frame {frame}: {string.Join(", ", read)}.");
            }
        }
        finally { native.Release(host); }

        double Reaches(double x, double y) => native.Sample(host, field, [x, y, 0])[3];
    }

    // Two heads (ids 1 and 2) set by their Position: x = 2 × age × id, y = 5 × id. Their Velocity attribute stays 0.
    // Carry = Speed × (Close, a Derived Field of the same lines). A Leaf reads Carry, so the Fields are filled.
    private static GraphSnapshot Movers(bool local)
    {
        var heads = TrailHeads("Heads", LineTopology, 2, [0, 0, 0], [0, 5, 0], [2, 0, 0], fasterById: true, [0, 0, 0]);
        var speed = Kind(WorldFieldTable.LineVelocityKind, "Speed", ("topology", LineTopology));
        var close = Kind("WorldFieldDerived", "Close", ("source", 1d), ("topology", LineTopology));
        var carry = Kind("WorldFieldComposite", "Carry", ("operation", 1d));
        GraphNodeSnapshot[] nodes = [speed, close, carry];
        GraphConnectionSnapshot[] wires = [Wire(speed, carry, "a"), Wire(close, carry, "b")];
        var fields = local ? WithLocal(new GraphSnapshot([], []), [], nodes, wires) : Fields(nodes, wires);
        return Staying(Reader("Leaf", fields with { Nodes = [.. fields.Nodes, heads] }, "Carry", ("velocity", "x"), ("velocity", "y"), ("influence", null), ("count", null)));
    }

    // heads 24 (#559): a point a frame for each head, so the lines pass the 4096 points of a Derived Field after 171 frames.
    private static GraphSnapshot LineReader(bool velocity, int heads = 2)
    {
        var field = velocity ? Kind(WorldFieldTable.LineVelocityKind, "Speed", ("topology", LineTopology))
            : Kind("WorldFieldDerived", "Speed", ("source", 1d), ("topology", LineTopology));
        var fields = Fields([field]);
        fields = fields with { Nodes = [.. fields.Nodes, TrailHeads("Heads", LineTopology, heads, [0, 0, 0], [0, 5, 0], [2, 0, 0], fasterById: true, [0, 0, 0])] };
        return Staying(Reader("Leaf", fields, "Speed", ("force", "x"), ("force", "y"), ("influence", null), ("count", null)));
    }

    // What every engine plays (Tests/Engines/line_velocity.py): two heads pass two heaps of still GPU dust at 3 and 6 m/s, 1.2 and 2.4 m up. The
    // dust reads Carry, so the heap of the fast line ends further away.
    // crowded (#559): Close reads a stream of 4200 particles as one ribbon and reaches all of it: more segments than GPU particles read.
    internal static GraphSnapshot LineCarry(bool crowded = false)
    {
        var speed = Kind(WorldFieldTable.LineVelocityKind, "Speed", ("topology", LineTopology));
        var close = crowded
            ? WithFlag(Field("WorldFieldCollectParticles", "Close", ["Libera.Stream"], ("radius", 40d), ("shape", 1d), ("maxSources", 10000d)), excludeSelf: false)
            : Kind("WorldFieldDerived", "Close", ("source", 1d), ("topology", LineTopology));
        var carry = Kind("WorldFieldComposite", "Carry", ("operation", 1d));
        var fields = Fields([speed, close, carry], Wire(speed, carry, "a"), Wire(close, carry, "b"));
        var heads = TrailHeads("Heads", LineTopology, 2, [-3, 0, 0], [0, 1.2, 0], [3, 0, 0], fasterById: true, [0, 0, 0], maxAge: .5);
        if (crowded) fields = fields with { Nodes = [.. fields.Nodes, Stream(4200)] };
        var spawn = GpuDsl.Compile("""
            let place = float3(random(@Seed, 1u), random(@Seed, 2u), random(@Seed, 3u)) - float3(0.5, 0.5, 0.5);
            @Position = place * 0.3 + float3(0, select(lessthan(random(@Seed, 4u), 0.5), 1.2, 2.4), 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 100;
            @Size = float2(0.04, 0.04);
            @Color = float4(1, 1, 1, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Velocity = (@Velocity + worldField("Carry:velocity", @Position) * 1.2 * dt) * exp(dt * -2);
            @Position += @Velocity * dt;
            """, "update", KernelStage.Update);
        var state = new GpuEditorState();
        state = state with
        {
            Program = state.Program with { Capacity = 600, InitialBurst = 600, SpawnRate = 0, Kernels = [spawn, update] }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        var dust = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "Dust", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 600)], [])));
        return OwnerPlaced(fields with { Nodes = [.. fields.Nodes, heads, dust], AutoDestroyWhenIdle = false });
    }

    // `count` still particles in a row, 1 cm apart, tagged Libera.Stream.
    private static GraphNodeSnapshot Stream(int count)
    {
        var stream = System("Stream", (_, output, nodes, edges) =>
        {
            var id = Node("CpuParticleId");
            var row = Node("ScalarToVector3");
            var place = Node("MultiplyVector3", Parameter("b", "vector3", new[] { .01d, 0, 0 }));
            var life = Node("Float", Parameter("value", "float", 1000d));
            nodes.AddRange([id, row, place, life]);
            edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "life");
            edges.AddRange([new(id.Id, row.Id, "a", "value"), new(row.Id, place.Id, "a"), new(place.Id, output.Id, "position"), new(life.Id, output.Id, "life")]);
        }, (_, _, _, _) => { }, count);
        return stream with
        {
            Parameters = GraphLayers.WithTags([.. stream.Parameters!.Where(item => item.Id != "capacity"), Parameter("capacity", "int", count)], ["Libera.Stream"])
        };
    }

    // The middle of LineCarry's two heaps after 3 s, moved by the rule of its GPU kernel with the Field read on the CPU.
    private static (double Slow, double Fast) LineCarryOnCpu()
    {
        const int Dust = 4000; // the middle of a small random heap differs by centimetres
        const double Delta = 1d / 60;
        var graph = LineCarry();
        var carry = (uint)WorldFieldTable.Extract(graph).Find("Carry");
        using var native = new BakeHost(PreviewNativeLibrary.ResolveLibraryPath());
        var host = native.Create(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        try
        {
            var random = new Random(1);
            var places = Enumerable.Range(0, Dust * 3).Select(lane => (random.NextDouble() - .5) * .3 +
                (lane % 3 != 1 ? 0 : lane / 3 < Dust / 2 ? 1.2 : 2.4)).ToArray();
            var speeds = new double[Dust];
            for (var frame = 0; frame <= 180; ++frame)
            {
                native.Check(native.Advance(host, frame * Delta, frame == 0 ? 0 : Delta), "step");
                if (frame == 0) continue;
                var field = native.Sample(host, carry, places);
                for (var index = 0; index < Dust; ++index)
                {
                    speeds[index] = (speeds[index] + field[index * BakeHost.SampleStride] * 1.2 * Delta) * Math.Exp(-2 * Delta);
                    places[index * 3] += speeds[index] * Delta;
                }
            }
            double Middle(int first) => Enumerable.Range(first, Dust / 2).Select(index => places[index * 3]).Order().ElementAt(Dust / 4);
            return (Middle(0), Middle(Dust / 2));
        }
        finally { native.Release(host); }
    }

    // CPU particles whose Position is start + id × perId + age × rate (× id with fasterById); a Trail in their Topology graph
    // joins their places as ◆ topology.
    private static GraphNodeSnapshot TrailHeads(string name, string topology, int count, double[] start, double[] perId, double[] rate, bool fasterById, double[] velocity, double maxAge = 1000)
    {
        void Place(GraphNodeSnapshot output, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, GraphNodeSnapshot? attributes)
        {
            var id = Node("CpuParticleId");
            var row = Node("ScalarToVector3");
            var beside = Node("MultiplyVector3", Parameter("b", "vector3", perId));
            var first = Node("AddVector3", Parameter("b", "vector3", start));
            nodes.AddRange([id, row, beside, first]);
            edges.AddRange([new(id.Id, row.Id, "a", "value"), new(row.Id, beside.Id, "a"), new(beside.Id, first.Id, "a")]);
            if (attributes is null)
            {
                edges.Add(new(first.Id, output.Id, "position"));
                return;
            }
            var way = Node("Multiply", Parameter("b", "float", 1d));
            var wide = Node("ScalarToVector3");
            var along = Node("MultiplyVector3", Parameter("b", "vector3", rate));
            var place = Node("AddVector3");
            nodes.AddRange([way, wide, along, place]);
            edges.AddRange([new(attributes.Id, way.Id, "a", "age"), new(way.Id, wide.Id, "a"),
                new(wide.Id, along.Id, "a"), new(along.Id, place.Id, "a"), new(first.Id, place.Id, "b"), new(place.Id, output.Id, "position")]);
            if (fasterById) edges.Add(new(id.Id, way.Id, "b", "value"));
        }
        var heads = System(name, (_, output, nodes, edges) =>
        {
            Place(output, nodes, edges, null);
            var given = Node("FloatX3", Parameter("value", "vector3", velocity));
            nodes.Add(given);
            edges.Add(new(given.Id, output.Id, "velocity"));
        }, (_, output, nodes, edges) =>
        {
            var attributes = nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
            if (attributes is null) nodes.Add(attributes = Node("CpuParticleAttributesInput"));
            Place(output, nodes, edges, attributes);
        }, count);
        heads = heads with
        {
            Parameters = heads.Parameters!.Select(item => item.Id == WorldFieldTable.WriteParameter ? Parameter(item.Id, "bool", false) : item).ToArray()
        };
        heads = GraphLayers.EnsureParticleTopology(heads, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var trail = Node(TopologyLayer.TrailKind.Value, Parameter("points", "int", 256), Parameter("maxAge", "float", maxAge));
        var named = Node(TopologyLayer.OutputKind.Value, Parameter(TopologyLayer.OutputParameter, "string", topology));
        return ParticleConnect.WithGraph(heads, container.Id, new GraphSnapshot([source, trail, named],
            [new(source.Id, trail.Id, TopologyLayer.DrawPort), new(trail.Id, named.Id, TopologyLayer.DrawPort)]));
    }
}
