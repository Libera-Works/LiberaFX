using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// Field kinds (docs/design/field-kinds.md): Composite, Procedural, Derived and Simulation Fields — how the
// Field Graph reads them (wires, chains, errors) and what particles read from them in the native runtime.
internal static partial class WorldFieldTests
{
    public static void Kinds()
    {
        foreach (var kind in new[] { "WorldFieldComposite", WorldFieldTable.CarryKind, "WorldFieldProcedural", "WorldFieldDerived", WorldFieldTable.LineVelocityKind, "WorldFieldSimulation" })
            Require(Definition(kind).Layers.SequenceEqual(kind == "WorldFieldSimulation" ? ["field"] : ["field", "localField"]) &&
                Definition(kind).OutputPorts!.Single().PortType == "Field" &&
                Definition(kind).Parameters.All(item => item.DisplayNameKey is not null || Definition(kind).DynamicPins is { } more && more.Any(pins => pins.ParameterId == item.Id)), $"{kind} lives in the Field Graph with a Field output.");
        Require(Definition("WorldFieldPublishAttractor").OutputPorts!.Single().Id == "field", "Primitive Field has a Field output to wire.");
        Require(LiberaTag.Error("_libera.derived.d0") is not null && LiberaTag.Error("_liberaX") is null, "Authors cannot choose internal tags.");

        // Composite chains through A flatten into one row: ((Ball + Push) masked by Ball).
        var ball = Kind("WorldFieldPublishAttractor", "Ball", ("radius", 2d), ("strength", 3d));
        var push = Kind("WorldFieldProcedural", "Push", ("mode", 2d), ("radius", 4d), ("strength", 4d));
        var mix = Kind("WorldFieldComposite", "Mix", ("operation", 0d));
        var masked = Kind("WorldFieldComposite", "Masked", ("operation", 1d));
        var graph = Fields([ball, push, mix, masked], Wire(ball, mix, "a"), Wire(push, mix, "b"), Wire(mix, masked, "a"), Wire(ball, masked, "b"));
        var table = WorldFieldTable.Extract(graph);
        var maskedRow = table.Fields[table.Find("Masked")].Composite!;
        Require(maskedRow.First == table.Find("Ball") && maskedRow.Steps.Count == 2 &&
            maskedRow.Steps[0] == new WorldFieldCompositeStep(WorldFieldCompositeOperation.Add, table.Find("Push"), -1, .5) &&
            maskedRow.Steps[1].Operation == WorldFieldCompositeOperation.Multiply && maskedRow.Steps[1].B == table.Find("Ball"),
            "A Composite chained through A flattens into first + folds.");
        var radial = table.Fields[table.Find("Push")].Procedural!;
        Require(radial.Pattern == WorldFieldPattern.Radial && table.Fields[table.Find("Push")].Radius == 4 && radial.Octaves == 2, "Procedural Field reads its pattern.");
        Expect(() => WorldFieldTable.Extract(Fields([ball, push, mix], Wire(ball, mix, "a"))), "needs a Field wired to B");
        Expect(() => WorldFieldTable.Extract(Fields([ball, push, mix, masked], Wire(ball, mix, "a"), Wire(push, mix, "b"), Wire(ball, masked, "a"), Wire(mix, masked, "b"))),
            "Chain Composite and Carry Fields through A");
        Expect(() => WorldFieldTable.Extract(Fields([ball, push, mix], Wire(ball, mix, "a"), Wire(push, mix, "b"), Wire(push, mix, "weight"))), "Weight is used only by Blend");
        // #455: Carry is a step of the chain, and Multiply and Blend may take another answer than the influence.
        var smoke = Field("WorldFieldCollectFluids", "Smoke", ["Libera.Smoke"]);
        var carry = Kind(WorldFieldTable.CarryKind, "Carried", ("seconds", .5));
        var byHeat = Kind("WorldFieldComposite", "ByHeat", ("operation", 1d), ("by", 2d));
        var carried = WorldFieldTable.Extract(Fields([ball, push, smoke, mix, carry, byHeat], Wire(ball, mix, "a"), Wire(push, mix, "b"),
            Wire(mix, carry, "source"), Wire(smoke, carry, "flow"), Wire(carry, byHeat, "a"), Wire(smoke, byHeat, "b")));
        var chain = carried.Fields[carried.Find("ByHeat")].Composite!;
        Require(chain.First == carried.Find("Ball") && chain.Steps.Count == 3 && chain.Steps[0].Operation == WorldFieldCompositeOperation.Add &&
            chain.Steps[1] == new WorldFieldCompositeStep(WorldFieldCompositeOperation.Carry, carried.Find("Smoke"), -1, .5) &&
            chain.Steps[2] == new WorldFieldCompositeStep(WorldFieldCompositeOperation.Multiply, carried.Find("Smoke"), -1, .5, WorldFieldCompositeBy.Temperature),
            "A Carry Field is one reading of the chain.");
        Expect(() => WorldFieldTable.Extract(Fields([ball, carry], Wire(ball, carry, "source"))), "needs a Field wired to Flow");
        Expect(() => WorldFieldTable.Extract(Fields([ball, smoke, carry], Wire(smoke, carry, "flow"))), "needs a Field wired to Field");
        Expect(() => WorldFieldTable.Extract(Fields([ball, push, carry], Wire(ball, carry, "source"), Wire(push, carry, "flow"))), "has no Velocity");
        Expect(() => WorldFieldTable.Extract(Fields([ball, smoke, carry], Wire(carry, carry, "source"), Wire(smoke, carry, "flow"))), "feeds back into itself");
        Expect(() => WorldFieldTable.Extract(Fields([ball, smoke, Kind(WorldFieldTable.CarryKind, "Carried", ("seconds", 0d))])), "Seconds must be");
        var again = Kind(WorldFieldTable.CarryKind, "Again");
        Expect(() => WorldFieldTable.Extract(Fields([ball, smoke, carry, again], Wire(ball, carry, "source"), Wire(smoke, carry, "flow"),
            Wire(carry, again, "source"), Wire(smoke, again, "flow"))), "two Carry Fields are in one chain");
        var loopA = Kind("WorldFieldComposite", "LoopA");
        var loopB = Kind("WorldFieldComposite", "LoopB");
        Expect(() => WorldFieldTable.Extract(Fields([ball, loopA, loopB], Wire(loopB, loopA, "a"), Wire(ball, loopA, "b"), Wire(loopA, loopB, "a"), Wire(ball, loopB, "b"))),
            "feeds back into itself");
        Expect(() => WorldFieldTable.Extract(Fields([Kind("WorldFieldProcedural", "N", ("octaves", 9d))])), "Octaves must be a whole number from 1 to 8");
        Expect(() => WorldFieldTable.Extract(Fields([Kind("WorldFieldProcedural", "G", ("mode", 1d), ("end", new[] { 0d, 0, 0 }))])), "End must not be zero");
        Expect(() => WorldFieldTable.Extract(Fields([Kind("WorldFieldSimulation", "S", ("extent", new[] { 20d, 20, 20 }), ("cell", .5))])), "at most 64 along an axis");
        var simA = Kind("WorldFieldSimulation", "SimA");
        var simB = Kind("WorldFieldSimulation", "SimB");
        Expect(() => WorldFieldTable.Extract(Fields([simA, simB], Wire(simA, simB, "source"))), "its Source is another Simulation Field");
        Expect(() => WorldFieldTable.Extract(Fields([Kind("WorldFieldDerived", "D", ("source", 1d))])), "choose the topology whose lines it reads");

        // Derived Fields lower to self-only ribbons over an internal tag; from a topology, through a hidden Point Set.
        var derivedGraph = Fields([Kind("WorldFieldDerived", "Trail", ("system", "Leaf")), Kind("WorldFieldDerived", "Lines", ("source", 1d), ("topology", "Web"))]);
        var derived = WorldFieldTable.Extract(derivedGraph);
        var trail = derived.Fields[0];
        Require(trail.Kind == WorldFieldKind.CollectParticles && trail.Shape == WorldFieldShape.Ribbon && trail.SelfOnly && !trail.ExcludeSelf &&
            trail.QueryTags.SequenceEqual([WorldFieldTable.DerivedTag(0)]) && trail.DerivedSystem == "Leaf" &&
            derived.Fields[1].QueryTags.SequenceEqual([WorldFieldTable.DerivedTag(1)]), "Derived Fields read their own internal tags.");
        Require(derived.SystemTags(Node("CpuParticle") with { Name = "Leaf" }).SequenceEqual([WorldFieldTable.DerivedTag(0)]),
            "The system a ribbon follows carries its Derived Field's tag.");
        var hidden = WorldFieldTable.DerivedTopologies(derivedGraph).Single();
        Require(hidden.Name == WorldFieldTable.DerivedPointSetName("Lines") && hidden.Topology == "Web" && hidden.Tags.SequenceEqual([WorldFieldTable.DerivedTag(1)]) && !hidden.Velocities,
            "A Derived Field from a topology asks for a hidden Topology Points set.");

        static bool Close(double value, double expected, double tolerance = 1e-6) => Math.Abs(value - expected) <= tolerance;

        // Mix = Ball (attract, reach 2, strength 3) + Push (radial, 4 m, strength 4). At x = 1: -1.5 + 3, influence
        // max(0.5, 0.75); at x = 2 only Push (2, 0.5). Masked keeps Mix where the Ball reaches: (1.5 * 0.5) and 0.
        var (mixOne, mixTwo) = Leaves(Reader("Leaf", graph, "Mix", ("force", "x"), ("force", "y"), ("influence", null), ("count", null)), 3);
        Require(Close(mixOne[0], 1.5) && Close(mixOne[2], .75) && Close(mixTwo[0], 2) && Close(mixTwo[2], .5),
            $"Composite Add sums a Primitive and a Procedural Field: {string.Join(", ", mixOne)} / {string.Join(", ", mixTwo)}");
        var (maskOne, maskTwo) = Leaves(Reader("Leaf", graph, "Masked", ("force", "x"), ("force", "y"), ("influence", null), ("count", null)), 3);
        Require(Close(maskOne[0], .75) && Close(maskTwo[0], 0) && Close(maskTwo[2], 0),
            $"Composite Multiply masks by the Primitive's influence: {string.Join(", ", maskOne)} / {string.Join(", ", maskTwo)}");
        // A Primitive Field is read by its own effect without tags.
        var (ballOne, _) = Leaves(Reader("Leaf", graph, "Ball", ("force", "x"), ("force", "y"), ("influence", null), ("count", null)), 3);
        Require(Close(ballOne[0], -1.5) && Close(ballOne[2], .5), $"A Primitive Field is read locally: {string.Join(", ", ballOne)}");

        // Simulation: a uniform push of 4 along +x (a Gradient far behind) accelerates the grid 0.2 m/s a frame;
        // particles read the grid as it was at the start of their frame, so 12 frames give 10 steps.
        var wind = Kind("WorldFieldProcedural", "Push", ("mode", 1d), ("offset", new[] { -100d, 0, 0 }), ("end", new[] { .001, 0, 0 }), ("strength", 4d));
        var air = Kind("WorldFieldSimulation", "Air", ("extent", new[] { 4d, 2, 2 }), ("decay", 0d), ("diffusion", 0d));
        var (airOne, airTwo) = Leaves(Reader("Leaf", Fields([wind, air], Wire(wind, air, "source")), "Air",
            ("velocity", "x"), ("velocity", "y"), ("inside", null), ("influence", null)), 12);
        Require(Close(airOne[0], 2, 1e-3) && Close(airTwo[0], 2, 1e-3) && airOne[2] == 1 && Close(airOne[3], 1),
            $"Simulation Field gathers its Source's push over time: {string.Join(", ", airOne)}");

        // The engine fixture's Kinds: noise contributes (not only Slope's 1), and the GPU reader compiles with it.
        var expected = KindsExpected();
        Require(double.IsFinite(expected) && Math.Abs(expected - 1) > 1e-3, $"The fixture's Kinds reads noise plus the slope: {expected}");
        var fixture = WithGpuReader(WithKindFields(Crystal(), 0), kinds: true);
        var fixtureTable = WorldFieldTable.Extract(fixture);
        Require(fixtureTable.Fields[fixtureTable.Find("Kinds")].Composite!.Steps.Count == 6 && fixtureTable.Find("Ball") >= 0 && SpawnableGroupPackage.Compile(fixture).CpuPrograms.Length > 0,
            $"The engine fixture's Crystal carries Kinds (with the SDF Ball and the Carry) for its GPU particle: {fixtureTable.Fields[fixtureTable.Find("Kinds")].Composite!.Steps.Count} steps.");

        // Derived Ribbon: the Leaf's own particles as a ribbon from x = 1 to 2 (Along 0 and 1).
        var (trailOne, trailTwo) = Leaves(Reader("Leaf", Fields([Kind("WorldFieldDerived", "Trail", ("system", "Leaf"), ("radius", .5))]), "Trail",
            ("inside", null), ("distance", null), ("along", null), ("count", null)), 3);
        Require(trailOne[0] == 1 && Close(trailOne[1], 0) && Close(trailOne[2], 0) && trailTwo[0] == 1 && Close(trailTwo[2], 1),
            $"Derived Field follows the effect's own particles as a ribbon: {string.Join(", ", trailOne)} / {string.Join(", ", trailTwo)}");
    }

    // Runs one Leaf reader (particles at x = 1 and 2) in an EffectWorld for the given frames and returns what each recorded.
    // prepare runs once the host exists (the native library, the host), before the first frame.
    private static (double[] One, double[] Two) Leaves(GraphSnapshot effect, int frames, double delta = .05,
        Action<nint, ulong>? prepare = null, string reader = "Leaf")
    {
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
            GraphValidator.ValidateDocument(effect);
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(effect));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            prepare?.Invoke(library, host);
            Check(createWorld(4, 0, out var world));
            try
            {
                var step = new EffectFrame[1];
                for (var frame = 0; frame < frames; ++frame)
                {
                    step[0] = new EffectFrame { Host = host, Time = frame * delta, Delta = frame == 0 ? 0 : delta };
                    Check(advanceWorld(world, step, 1, step.Max(entry => entry.Delta)));
                    Check(step[0].Result);
                }
                var key = effect.Nodes.Single(node => node.Name == reader).Id.ToByteArray(true);
                Check(count(host, key, out var alive));
                var seen = new Dictionary<long, double[]>();
                for (uint index = 0; index < alive; ++index)
                {
                    Check(particle(host, key, index, memory));
                    seen[Marshal.ReadInt64(memory)] = Enumerable.Range(0, 4)
                        .Select(lane => CpuParticleSnapshotLayout.Lane(memory, 3 + lane)).ToArray();
                }
                return (seen[1], seen[2]);
            }
            finally
            {
                Check(releaseWorld(world));
                Check(release(host));
            }
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            NativeLibrary.Free(library);
        }
    }

    // Field kinds on the GPU (engine fixture): Kinds is a chain with every way to combine: (Slope + a fine Noise) carried by the Line speed, + SDF Ball,
    // blended to the Noise by the density of Bounds, × Bounds, + Line speed, around the effect origin shifted by shift along x.
    // (The Carry takes a minute at 5 mm/s, so in the first frames nothing changes: the fine Noise is read half a minute back, in the part of the first
    // reading, which is 1.5 cells of it at most. A linear Field is the Field half of Seconds back at any time.) The fixture Crystal's GPU particle (at the origin) reads Kinds' Force x into Size y; the expected
    // value comes from a CPU Leaf at x = 1 reading the same Fields shifted by 1 (KindsExpected). Noise does not flow.
    internal static GraphSnapshot WithKindFields(GraphSnapshot graph, double shift)
    {
        var noise = Kind("WorldFieldProcedural", "Noise", ("mode", 0d), ("strength", 2d), ("frequency", .7), ("octaves", 2d), ("speed", 0d),
            ("seed", 5d), ("offset", new[] { .3 + shift, .2, .1 }));
        var bounds = Kind("WorldFieldPublishAttractor", "Bounds", ("radius", 3d), ("strength", 1d), ("offset", new[] { shift + 1, 0, 0 }));
        var slope = Kind("WorldFieldProcedural", "Slope", ("mode", 1d), ("strength", 2d), ("offset", new[] { shift - 2, 0, 0 }), ("end", new[] { 4d, 0, 0 }));
        var carried = Kind(WorldFieldTable.CarryKind, "Carried", ("seconds", 60d));
        var fine = Kind("WorldFieldProcedural", "Fine", ("mode", 0d), ("strength", .03), ("frequency", 4d), ("octaves", 1d), ("speed", 0d),
            ("seed", 9d), ("offset", new[] { .1 + shift, .4, .2 }));
        var grain = Kind("WorldFieldComposite", "Grain", ("operation", 0d));
        var masked = Kind("WorldFieldComposite", "Masked", ("operation", 1d));
        var mixed = Kind("WorldFieldComposite", "Mixed", ("operation", 2d), ("by", 1d));
        // #111: an SDF ball joins, so the engines' GPU-against-CPU check also covers the SDF shader.
        var ball = SdfShape(("primitive", 0d), ("size", new[] { 1d, 0, 0 }), ("center", new[] { shift + .5, 0, 0 }));
        var sdf = Kind(WorldFieldTable.SdfKind, "Ball", ("radius", 3d), ("strength", 1.5), ("forceMode", 0d));
        var solid = Kind("WorldFieldComposite", "Solid", ("operation", 0d));
        // #350: the Trail of a head that creeps along at 5 mm/s, 0.3 m beside the origin. (A faster head is no use here: how fast a point
        // of its Trail is depends on the steps since it was laid, and engines step as they draw.)
        var heads = TrailHeads("Flyer", "Flight", 1, [shift, .3, 0], [0, 0, 0], [.005, 0, 0], fasterById: false, [.005, 0, 0]);
        var speed = Kind(WorldFieldTable.LineVelocityKind, "Line speed", ("topology", "Flight"), ("strength", 400d));
        var kinds = Kind("WorldFieldComposite", "Kinds", ("operation", 0d));
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var container);
        var child = container.ChildGraph ?? new GraphSnapshot([], []);
        var updated = container with
        {
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes, noise, bounds, slope, fine, grain, carried, masked, mixed, ball, sdf, solid, speed, kinds],
                Connections = [.. child.Connections, Wire(slope, grain, "a"), Wire(fine, grain, "b"), Wire(grain, carried, "source"), Wire(speed, carried, "flow"),
                    new(ball.Id, sdf.Id, "shapes", "shape"), Wire(carried, solid, "a"), Wire(sdf, solid, "b"),
                    Wire(solid, mixed, "a"), Wire(noise, mixed, "b"), Wire(bounds, mixed, "weight"), Wire(mixed, masked, "a"), Wire(bounds, masked, "b"),
                    Wire(masked, kinds, "a"), Wire(speed, kinds, "b")]
            }
        };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == container.Id ? updated : node), heads] };
    }

    internal static double KindsExpected() =>
        Leaves(Reader("Leaf", WithKindFields(new GraphSnapshot([], []), 1), "Kinds", ("force", "x"), ("force", "y"), ("influence", null), ("count", null)), 3).One[0];

    // #110 Bake: the LFBK container, then a Simulation Field baked headless and played back with solver Baked.
    public static void Bake()
    {
        static bool Close(double value, double expected, double tolerance = 1e-6) => Math.Abs(value - expected) <= tolerance;
        var header = new BakeFile.Header(BakeFile.BakeKind.FieldSequence, 3, [2, 1, 1], 2, 10, true, [1, 0, 0, 0],
            [-1, -.5, -.5], [2, 1, 1], 0, BakeFile.SourceHash("x"));
        var bytes = BakeFile.Write(header, [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12]);
        var read = BakeFile.Read(bytes);
        Require(bytes.Length == BakeFile.HeaderBytes + 48 && read.Header.Loop && read.Frame(1)[0] == 7 && read.Header.Dims.SequenceEqual([2, 1, 1]),
            "LFBK round-trips its header and frames.");
        bytes[BakeFile.HeaderBytes - 8]++;
        Expect(() => BakeFile.Read(bytes), "payload size");

        var wind = Kind("WorldFieldProcedural", "Push", ("mode", 1d), ("offset", new[] { -100d, 0, 0 }), ("end", new[] { .001, 0, 0 }), ("strength", 4d));
        var air = Kind("WorldFieldSimulation", "Air", ("extent", new[] { 4d, 2, 2 }), ("decay", 0d), ("diffusion", 0d));
        var lanes = new (string, string?)[] { ("velocity", "x"), ("velocity", "y"), ("inside", null), ("influence", null) };
        var live = Reader("Leaf", Fields([wind, air], Wire(wind, air, "source")), "Air", lanes);
        var native = PreviewNativeLibrary.ResolveLibraryPath();
        var baked = FieldBaker.Bake(live, new FieldBaker.Settings("Air", 1, 20), native);
        var data = BakeFile.Read(baked);
        Require(data.Header.Frames == 20 && data.Header.Dims.SequenceEqual([16, 8, 8]) && Close(data.Header.BoxSize[0], 8) &&
            Close(data.Header.BoxMin[0], -4) && data.Header.FrameRate == 20,
            $"The bake holds 20 frames of the 16×8×8 grid: {data.Header.Frames}, {string.Join("×", data.Header.Dims)}");
        var last = data.Frame(19);
        // The grid starts at the first step, so a recorded frame is one 60 Hz step (0.067 m/s) behind 4t.
        Require(Close(last[0], 3.8 - 4.0 / 60, .01) && Close(data.Frame(10)[0], 2 - 4.0 / 60, .01) && Math.Abs(last[1]) < 1e-4,
            $"Baked frames follow the live push (4 m/s² along x): frame 10 {data.Frame(10)[0]}, frame 19 {last[0]}");
        Require(FieldBaker.SourceDescription(live, new("Air", 1, 20)) != FieldBaker.SourceDescription(live, new("Air", 2, 20)),
            "The source hash covers the bake settings.");

        var node = FieldBaker.FindFieldNode(live, "Air")!;
        var playback = ReplaceNode(live, node with { Parameters = FieldBaker.BakedParameters(node, baked) });
        Require(WorldFieldTable.Extract(playback).Fields.Single(field => field.Name == "Air").Simulation!.Solver == WorldFieldSolver.Baked,
            "Bake turns Play Baked on (its Source wire stays for going back to live).");
        // Deterministic: baking again while it plays the bake gives the same bytes; the bake goes stale on an edit.
        var settings = new FieldBaker.Settings("Air", 1, 20);
        var stored = FieldBaker.FindFieldNode(playback, "Air")! with { };
        var sameSettings = ReplaceNode(playback, stored with
        {
            Parameters = stored.Parameters!.Concat([Parameter("bakeSeconds", "float", 1d), Parameter("bakeFps", "float", 20d)]).ToArray()
        });
        Require(FieldBaker.Bake(playback, settings, native).AsSpan().SequenceEqual(baked) &&
                !FieldBaker.IsStale(sameSettings, FieldBaker.FindFieldNode(sameSettings, "Air")!),
            "Baking is deterministic and a fresh bake is not stale.");
        var edited = ReplaceNode(sameSettings, wind with { Parameters = wind.Parameters!.Select(item => item.Id == "strength" ? Parameter("strength", "float", 5d) : item).ToArray() });
        Require(FieldBaker.IsStale(edited, FieldBaker.FindFieldNode(edited, "Air")!), "Editing the source marks the bake stale.");
        var (liveOne, _) = Leaves(live, 12);
        var (bakedOne, _) = Leaves(playback, 12);
        Require(Math.Abs(bakedOne[0] - liveOne[0]) <= .21 && bakedOne[2] == 1 && Close(bakedOne[3], 1),
            $"Particles read the baked field like the live one: live {string.Join(", ", liveOne)} / baked {string.Join(", ", bakedOne)}");
        var empty = ReplaceNode(live, node with
        {
            Parameters = FieldBaker.BakedParameters(node, baked).Select(item => item.Id == "bakedData" ? item with { Value = global::System.Text.Json.JsonSerializer.SerializeToElement("") } : item).ToArray()
        });
        Expect(() => WorldFieldTable.Extract(empty), "plays baked data but has none");

        // Flow Map: the Push (4 m/s² along +x everywhere) sampled on an 8×8 X/Z rectangle → U = 4, V = 0, Scale 4.
        var flowDefinition = GraphNodeDefinition.Find(FlowMapFieldSchema.Kind)!;
        var flowMap = new GraphNodeSnapshot(Guid.NewGuid(), flowDefinition.Kind, "Wind map", 0, 0, flowDefinition.PortType, flowDefinition.PortCategory,
            Parameters: [Parameter("bakeField", "string", "Push"), Parameter("bakeResolution", "int", 8),
                Parameter("worldMinimum", "vector2", new[] { -2d, -2 }), Parameter("worldMaximum", "vector2", new[] { 2d, 2 })]);
        var withMap = live with { Nodes = [.. live.Nodes, LocalFieldTestGraphs.Container(flowMap)] };
        var map = FlowMapBaker.Bake(withMap, flowMap, native);
        var mapData = BakeFile.Read(map.Baked);
        Require(mapData.Header.Kind == BakeFile.BakeKind.FlowMap && mapData.Header.Dims.SequenceEqual([8, 8, 1]) && Close(map.Scale, 4, 1e-6) &&
            mapData.Values.Where((_, i) => i % 2 == 0).All(u => Close(u, 4, 1e-4)) && mapData.Values.Where((_, i) => i % 2 == 1).All(v => Math.Abs(v) < 1e-4),
            $"The Flow Map bake samples the Push: scale {map.Scale}, first texel ({mapData.Values[0]}, {mapData.Values[1]}).");
        Require(map.Png.AsSpan(0, 8).SequenceEqual(new byte[] { 0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a }) && map.Png.Length > 60,
            "The Flow Map bake writes a PNG.");
        Require(FlowMapBaker.BakedParameters(flowMap, map.Scale).Single(item => item.Id == "scale").Value.GetDouble() == map.Scale &&
            FlowMapFieldSchema.Scale(flowMap with { Parameters = FlowMapBaker.BakedParameters(flowMap, map.Scale) }) == map.Scale,
            "The bake sets the Flow Map's Scale.");
        Expect(() => FlowMapBaker.Bake(withMap, flowMap with { Parameters = [Parameter("bakeField", "string", "Nope")] }, native), "not a World Field");
        FlowMapBakeLimit(withMap, flowMap, native);
        var cleared = ReplaceNode(playback, node with { Parameters = FieldBaker.BakedParameters(node, null) });
        Require(WorldFieldTable.Extract(cleared).Fields.Single(field => field.Name == "Air").Simulation!.Solver == WorldFieldSolver.Velocity,
            "Clearing the bake plays the live solver again.");
    }

    private static GraphSnapshot ReplaceNode(GraphSnapshot graph, GraphNodeSnapshot replacement) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Id == replacement.Id ? replacement
            : node.ChildGraph is { } child ? node with { ChildGraph = ReplaceNode(child, replacement) } : node).ToArray()
    };

    private static GraphNodeSnapshot Kind(string kind, string name, params (string Id, object Value)[] values)
    {
        var parameters = new List<NodeParameterSnapshot> { Parameter("fieldName", "string", name) };
        foreach (var (id, value) in values)
            parameters.Add(value switch
            {
                double[] vector => Parameter(id, "vector3", vector),
                string text => Parameter(id, "string", text),
                _ => Parameter(id, "float", value)
            });
        return Node(kind) with { Parameters = parameters };
    }

    private static GraphConnectionSnapshot Wire(GraphNodeSnapshot from, GraphNodeSnapshot to, string port) => new(from.Id, to.Id, port, "field");

    private static GraphSnapshot Fields(GraphNodeSnapshot[] nodes, params GraphConnectionSnapshot[] wires)
    {
        var graph = GraphLayers.Ensure(new GraphSnapshot([], []), GraphLayer.Field, out var container);
        var updated = container with { ChildGraph = new GraphSnapshot(nodes, wires) };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
    }
}
