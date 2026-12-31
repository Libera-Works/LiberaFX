using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

/// <summary>
/// Emit from Shape (#192): a bare Sphere, Box or Circle gives the particles of the emitter shape nodes to the last bit and
/// leaves no points in the package; other picks read the Point Set; a pick that does not fit stops with its reason.
/// </summary>
internal static partial class EmitShapeTests
{
    public static void Run(string? pictures = null)
    {
        VerifyReasons();
        using (var native = new Native())
        {
            VerifyFormulas(native);
            VerifyTables(native);
            VerifyFixtures(native);
            VerifyInside(native);
            VerifyOwnValue(native);
        }
        VerifyPlaced(PreviewNativeLibrary.ResolveLibraryPath());
        VerifyGpu();
        VerifyRemoved();
        VerifyEditor();
        if (pictures is not null) Capture(pictures);
        Console.WriteLine("Emit from Shape: formulas equal the emitter shape nodes to the last bit without points in the package, " +
            "table picks, each reader alone, the GPU Spawn step, the reasons and the editor passed.");
    }

    // ---- the reasons

    private static void VerifyReasons()
    {
        var text = LocalizationService.Shared;
        foreach (var (key, sentence) in EmitShapes.Reasons)
            foreach (var language in text.Languages)
            {
                var before = text.SelectedLanguage;
                text.SelectedLanguage = language;
                var translated = text.Get("PointSet.PickNo." + key);
                text.SelectedLanguage = before;
                Require(language.Id == "en" ? translated == sentence : translated != sentence && translated.Contains("{0}", StringComparison.Ordinal) == sentence.Contains("{0}", StringComparison.Ordinal),
                    $"The reason '{key}' has the same sentence in {language.Id}.");
            }
        string? Why(GraphNodeSnapshot node, EmitPick pick) => EmitShapes.Refusal(EmitShapes.Find(Shapes(node), ShapeCards.Name(node))!, pick);
        GraphNodeSnapshot With(string shape, params string[] modifiers) => Shape(shape, shape, ShapeCards.Recipe(shape) with
        {
            Modifiers = [.. modifiers.Select(name => ProceduralGeometryGraph.CreateModifier(Array.IndexOf(ProceduralResourceSchema.ModifierNames, name)))]
        });
        Require(Why(With("Sphere"), EmitPick.Inside) is null && Why(With("Box"), EmitPick.Inside) is null && Why(With("Disk"), EmitPick.Edge) is null, "The formulas answer.");
        Require(Why(With("Sphere"), EmitPick.Edge) == "ClosedEdge" && Why(With("Disk"), EmitPick.Inside) == "Open" && Why(With("Leaf"), EmitPick.Inside) == "Open" &&
            Why(With("Leaf"), EmitPick.Edge) == "Edge" && Why(With("Torus"), EmitPick.Inside) == "Folded" && Why(With("Torus", "Twist"), EmitPick.Inside) == "Bent",
            "Every shape has the reason that fits it.");
        Require(new[] { "Sphere", "Disk", "Leaf", "Torus" }.All(shape => Why(With(shape), EmitPick.Surface) is null && Why(With(shape), EmitPick.Points) is null), "Surface and Points fit every shape with faces.");
        Require(Failure(Scene([With("Leaf")], FromShape("Leaf", "inside"))) is { } stop && stop.Contains(EmitShapes.Text("Open", "Leaf"), StringComparison.Ordinal), "The export stops with the same sentence.");
        Require(Failure(Scene([With("Sphere")], FromShape("Ball", "surface")))?.Contains("'Ball'", StringComparison.Ordinal) == true, "An unknown shape is named.");

        // Where the faces cannot be made (no native library beside the converter), a pick that needs them stops too.
        var measure = EmitShapes.Measure;
        EmitShapes.Measure = null;
        try
        {
            foreach (var pick in new[] { "inside", "edge" })
                Require(Failure(Scene([With("Leaf")], FromShape("Leaf", pick)))?.Contains("'Leaf'", StringComparison.Ordinal) == true, $"An unknown shape is not quietly its surface ({pick}).");
            Require(Failure(Scene([With("Leaf")], FromShape("Leaf", "surface"))) is null && Failure(Scene([With("Sphere")], FromShape("Sphere", "inside"))) is null,
                "Surface, and the formulas, need no faces.");
        }
        finally { EmitShapes.Measure = measure; }

        var sample = RouteFixtures.PointSetFieldTopology();
        var lines = GraphLayers.Find(sample, GraphLayer.Attribute)!.ChildGraph!.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind)
            .Select(PointSetTable.OutputName).Select(name => EmitShapes.Find(sample, name)!).First(source => source.Ability == ShapeAbility.Lines);
        Require(EmitShapes.Refusal(lines, EmitPick.Edge) is null && EmitShapes.Refusal(lines, EmitPick.Inside) == "LinesInside" && EmitShapes.Refusal(lines, EmitPick.Surface) == "LinesSurface", "Lines have an edge only.");
        var points = new EmitSource("Sparks", null, ShapeAbility.Points, false, null, false);
        Require(EmitShapes.Refusal(points, EmitPick.Points) is null && EmitShapes.Refusal(points, EmitPick.Surface) == "Points", "Points have points only.");
        var statue = new EmitSource("Statue", null, ShapeAbility.Surface, true, null, false);
        Require(EmitShapes.Refusal(statue, EmitPick.Surface) is null && EmitShapes.Refusal(statue, EmitPick.Inside) == "Imported", "The inside of an imported model is not known.");
    }

    // ---- scenes

    private static GraphNodeSnapshot Shape(string shape, string name, ProceduralRecipe recipe)
    {
        var node = ShapeCards.Create(shape, name);
        return node with { ChildGraph = ProceduralGeometryGraph.FromRecipe(recipe, node.Id) };
    }

    private static GraphSnapshot Shapes(params GraphNodeSnapshot[] shapes) => Shapes(new GraphSnapshot(shapes, []));

    private static GraphSnapshot Shapes(GraphSnapshot shapes)
    {
        var root = GraphLayers.Ensure(new GraphSnapshot([], []), GraphLayer.Attribute, out var layer);
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = shapes } : node)] };
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? throw new InvalidOperationException($"No node '{kind}'.");
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value))).ToArray());
    }

    private static GraphNodeSnapshot FromShape(string name, string pick, double[]? offset = null, bool follow = false) => Node("EmitFromShape",
        ("pointSet", "string", name), ("pick", "string", pick), ("offset", "vector3", offset ?? [0, 0, 0]), ("followEmitter", "bool", follow));

    // CpuFountain with a Spawn that takes Position and Velocity from the first node's first two outputs. The normal is the
    // colour too: a particle snapshot has no velocity.
    private static GraphSnapshot Scene(GraphNodeSnapshot[] shapes, GraphNodeSnapshot emitter, string position = "position", string normal = "normal",
        GraphNodeSnapshot[]? more = null, GraphConnectionSnapshot[]? wires = null) => Scene(new GraphSnapshot(shapes, []), emitter, position, normal, more, wires);

    private static GraphSnapshot Scene(GraphSnapshot shapes, GraphNodeSnapshot emitter, string position = "position", string normal = "normal",
        GraphNodeSnapshot[]? more = null, GraphConnectionSnapshot[]? wires = null)
    {
        var sample = ParticleSamples.Create("CpuFountain");
        var entry = Node("CpuParticleStageEvent");
        var output = Node("CpuParticleAttributesOutput");
        var (lanes, four, colour) = (Node("BreakVector3"), Node("ComposeVector4"), Node("Vector4ToColor"));
        GraphSnapshot Spawn(GraphSnapshot graph) => graph with
        {
            Nodes = [.. graph.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn" ? node with
            {
                ChildGraph = new([entry, emitter, output, lanes, four, colour, .. more ?? []],
                    [new(entry.Id, output.Id, "signal", "then"), new(emitter.Id, output.Id, "position", position), new(emitter.Id, output.Id, "velocity", normal),
                     new(emitter.Id, lanes.Id, "a", normal), new(lanes.Id, four.Id, "r", "x"), new(lanes.Id, four.Id, "g", "y"), new(lanes.Id, four.Id, "b", "z"),
                     new(four.Id, colour.Id, "a", "value"), new(colour.Id, output.Id, "color"), .. wires ?? []])
            } : CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate" ? node with // Update would colour them again
            {
                ChildGraph = node.ChildGraph! with { Connections = [.. node.ChildGraph.Connections.Where(edge => edge.TargetPortId != "color")] }
            } : node.Kind.Value == "CpuParticle" ? SpreadBirthsFixtures.Off(node) with { ChildGraph = Spawn(node.ChildGraph!) } : node)] // seen where they are born
        };
        var layer = GraphLayers.Find(Shapes(shapes), GraphLayer.Attribute)!;
        var scene = Spawn(sample);
        return scene with { Nodes = [.. scene.Nodes.Where(node => node.Kind != GraphLayers.AttributeKind), layer] };
    }

    private static string? Failure(GraphSnapshot scene)
    {
        try { SpawnableGroupPackage.Compile(scene); return null; }
        catch (InvalidDataException error) { return error.Message; }
    }

    private static int Sets(GraphSnapshot scene) => PointSetTable.Extract(EmitShapeLowering.Lower(scene)).Sets.Count;

    // A use of a Graph Group that gives an exposed setting of the node a value of its own.
    private static void VerifyOwnValue(Native native)
    {
        var (from, place, normal) = (FromShape("Ball", "inside"), Node("GroupOutputVector3"), Node("GroupOutputVector3"));
        var item = new GroupExposedItem(Guid.NewGuid(), "Offset", "", "", 0, "parameter", [new(from.Id, "offset")]);
        double[] offset = [0, 0, 10];
        var group = Node("GraphGroup") with
        {
            ChildGraph = new GraphSnapshot([from, place, normal], [new(from.Id, place.Id, null, "position"), new(from.Id, normal.Id, null, "normal")]) { ExposedItems = [item] },
            GroupOverrides = [new(item.Id, [new(JsonSerializer.SerializeToElement(offset))])]
        };
        var ball = Shape("Sphere", "Ball", ShapeCards.Recipe("Sphere"));
        var expected = native.Particles(Scene([ball], FromShape("Ball", "inside", offset)));
        var actual = native.Particles(Scene([ball], group, GroupBoundarySchema.OutputPortId(place.Id), GroupBoundarySchema.OutputPortId(normal.Id)));
        Require(expected.Length > 100 && expected.SequenceEqual(actual), "A group's own Offset places the particles as the same Offset on the node does.");
    }

    // ---- formulas

    private static void VerifyFormulas(Native native)
    {
        var checkedShapes = 0;
        void Same(string label, GraphNodeSnapshot shape, string pick, double[] offset, GraphNodeSnapshot old)
        {
            var scene = Scene([shape], FromShape(ShapeCards.Name(shape), pick, offset));
            GraphValidator.ValidateDocument(scene);
            Require(Sets(scene) == 0, $"{label}: a formula needs no points.");
            var expected = native.Particles(Scene([], old, "value"));
            var actual = native.Particles(scene);
            Require(expected.Length > 100, $"{label}: {expected.Length} particles are too few to compare.");
            Require(expected.SequenceEqual(actual), $"{label}: the places and normals differ from the emitter shape node.");
            checkedShapes++;
        }
        ProceduralRecipe Sized(string shape, params double[] size) => ShapeCards.Recipe(shape) with { Size = [.. size.Select(side => (float)side)] };
        ProceduralRecipe Standing(double radius) => Sized("Disk", radius * 2, 1, radius * 2) with { Modifiers = [EmitShapes.FacingModifier()] };
        // The radii and middles of the samples.
        foreach (var radius in new[] { 1, .02, .05, .2, .3, .4, .6, 1.4, 1.5, 1.6, 3.5 })
            Same($"Sphere {radius}", Shape("Sphere", "Ball", Sized("Sphere", radius * 2, radius * 2, radius * 2)), "inside", [0, 0, 0],
                Node("CpuParticleEmitterRuntimeSphere", ("center", "vector3", new double[] { 0, 0, 0 }), ("radius", "float", radius)));
        Same("Sphere with a middle", Shape("Sphere", "Ball", Sized("Sphere", .04, .04, .04)), "inside", [0, 0, 10],
            Node("CpuParticleEmitterRuntimeSphere", ("center", "vector3", new double[] { 0, 0, 10 }), ("radius", "float", .02)));
        foreach (var (middle, half) in new (double[], double[])[] { ([0, 8, 0], [8, .1, 8]), ([0, 6, 0], [3, .5, 3]), ([0, 0, 0], [12, 7, 12]), ([0, 5, 0], [2, .2, 2]), ([0, 0, 0], [6, 1.5, 6]) })
            Same($"Box {string.Join("x", half)}", Shape("Box", "Room", Sized("Box", half[0] * 2, half[1] * 2, half[2] * 2)), "inside", middle,
                Node("CpuParticleEmitterRuntimeBox", ("center", "vector3", middle), ("extent", "vector3", half)));
        foreach (var (middle, radius) in new (double[], double)[] { ([0, .1, 0], .2), ([0, 0, -.3], .55), ([0, 0, -.35], .22), ([0, 1.6, 0], 1.8), ([0, 0, -.05], 1.5) })
            Same($"Circle {radius}", Shape("Disk", "Ring", Standing(radius)), "edge", middle,
                Node("CpuParticleEmitterRuntimeCircle", ("center", "vector3", middle), ("radius", "float", radius)));

        // A circle on the ground is the same circle with Y and Z changed over; a wired offset is a wired middle.
        var circle = Node("CpuParticleEmitterRuntimeCircle", ("center", "vector3", new double[] { 0, 0, 0 }), ("radius", "float", .5));
        var stands = native.Particles(Scene([], circle, "value"));
        var lies = native.Particles(Scene([Shape("Disk", "Ring", ShapeCards.Recipe("Disk"))], FromShape("Ring", "edge")));
        Require(stands.Length == lies.Length && stands.Zip(lies).All(pair => Math.Abs(pair.First[0] - pair.Second[0]) < 1e-6 && pair.Second[1] == 0 && Math.Abs(pair.First[1] - pair.Second[2]) < 1e-6),
            "A Circle card lies on the ground.");
        // An egg fills its size.
        var egg = native.Particles(Scene([Shape("Sphere", "Egg", Sized("Sphere", 2, 4, 6))], FromShape("Egg", "inside")));
        Require(egg.All(p => p[0] * p[0] + p[1] * p[1] / 4 + p[2] * p[2] / 9 <= 1.0001) && egg.Max(p => Math.Abs(p[2])) > 2, "An egg is filled to its size.");
        var seed = Node("ComposeVector3", ("x", "float", 1.25), ("y", "float", 2.5), ("z", "float", -3));
        var from = FromShape("Ball", "inside");
        var oldSphere = Node("CpuParticleEmitterRuntimeSphere", ("center", "vector3", new double[] { 9, 9, 9 }), ("radius", "float", .5));
        var ball = Shape("Sphere", "Ball", ShapeCards.Recipe("Sphere"));
        Require(native.Particles(Scene([], oldSphere, "value", more: [seed], wires: [new(seed.Id, oldSphere.Id, "center", "value")])).SequenceEqual(
            native.Particles(Scene([ball], from, more: [seed], wires: [new(seed.Id, from.Id, "offset", "value")]))), "A wired offset is a wired middle.");
        // The effect stands at the origin here, so following it changes nothing that can be seen.
        Require(native.Particles(Scene([ball], from)).Zip(native.Particles(Scene([ball], FromShape("Ball", "inside", follow: true))))
            .All(pair => pair.First.Zip(pair.Second).All(lane => Math.Abs(lane.First - lane.Second) < 1e-5)), "Follow emitter keeps the places of an effect at the origin.");
        Console.WriteLine($"Emit from Shape: {checkedShapes} bare shapes give the same places and normals to the last bit.");
    }

    // ---- tables

    private static void VerifyTables(Native native)
    {
        var ball = Shape("Sphere", "Ball", ShapeCards.Recipe("Sphere"));
        foreach (var (pick, domain) in new[] { ("surface", "surface"), ("points", "vertex") })
        {
            var sample = Node("PointSetSample", ("pointSet", "string", "Ball"), ("domain", "string", domain));
            var read = Node("PointSetRead");
            var byHand = Scene([ball], read, "Position", "Normal", [sample], [new(sample.Id, read.Id, "location", "location")]);
            var scene = Scene([ball], FromShape("Ball", pick));
            Require(Sets(scene) == 1 && native.Particles(byHand).SequenceEqual(native.Particles(scene)), $"{pick} is a Point Set Sample.");
        }
        // Another reader of the points leaves the particles that use the formula where they are.
        var alone = Scene([ball], FromShape("Ball", "inside"));
        var info = Node("PointSetInfo", ("pointSet", "string", "Ball"));
        var together = Scene([ball], FromShape("Ball", "inside"), more: [info]);
        Require(Sets(alone) == 0 && Sets(together) == 1, "A second reader brings the points.");
        Require(native.Particles(alone).SequenceEqual(native.Particles(together)), "It does not move the particles.");
        var tagged = ball with { Parameters = GraphLayers.WithTags(ball.Parameters, ["Wind"]) };
        Require(Sets(Scene([tagged], FromShape("Ball", "inside"))) == 1, "A tagged shape stays a Point Set.");
        var location = FromShape("Ball", "inside");
        var reader = Node("PointSetRead");
        Require(Failure(Scene([ball], location, more: [reader], wires: [new(location.Id, reader.Id, "location", "location")]))?
            .Contains(EmitShapes.Text("Location", "Ball"), StringComparison.Ordinal) == true, "A place inside has no Location.");
    }

    // ---- what the shapes replaced

    // A project of an earlier version opens with its old nodes as unknown nodes; its export says what to use.
    private static void VerifyRemoved()
    {
        foreach (var kind in new[] { "CpuParticleEmitterSphere", "CpuParticleEmitterBox", "CpuParticleEmitterCircle" })
        {
            var from = FromShape("Ball", "inside");
            var scene = Scene([Shape("Sphere", "Ball", ShapeCards.Recipe("Sphere"))], from);
            GraphSnapshot Old(GraphSnapshot graph) => graph with
            {
                Nodes = [.. graph.Nodes.Select(node => node.Id == from.Id ? node with { Kind = new(kind) } : node.ChildGraph is { } child ? node with { ChildGraph = Old(child) } : node)]
            };
            var old = Old(scene);
            UnknownNodes.Register([], [], [old]);
            Require(UnknownNodes.Find(old).Single().Id == from.Id, $"{kind} is an unknown node.");
            Require(Failure(old) is { } message && message.Contains("Emit from Shape", StringComparison.Ordinal) && message.Contains("Random In Sphere", StringComparison.Ordinal),
                $"{kind}: the export says what to use: {Failure(old)}");
        }
        var gpu = PointSetGpuTests.Graph("@Lifetime = 100;");
        Require(GpuOperatorNames.TryRead(GpuBuiltInPack.Id + "/EmitterSphere", out var gone, out _), "The name of a removed operator is read.");
        var kernel = gpu with
        {
            Nodes = [.. gpu.Nodes.Select(node =>
            {
                if (node.KindDomain != "GpuParticle") return node;
                var state = GpuParticleEditorService.ReadState(node);
                return GpuParticleEditorService.WithState(node, state with { Program = state.Program with
                {
                    Kernels = [.. state.Program.Kernels.Select(item => item.Stage == KernelStage.Spawn
                        ? item with { Nodes = [.. item.Nodes, new() { Id = "old", Op = gone, Type = GpuType.Float3 }] } : item)]
                } });
            })]
        };
        Require(Failure(kernel) is { } old3 && old3.Contains("Spawn step (Emit from Shape)", StringComparison.Ordinal) && old3.Contains("Sphere Location", StringComparison.Ordinal),
            "A kernel with a removed operator is refused, and the message says what to use: " + Failure(kernel));
        gpu = gpu with
        {
            Nodes = [.. gpu.Nodes.Select(node =>
            {
                if (node.KindDomain != "GpuParticle") return node;
                var state = GpuParticleEditorService.ReadState(node);
                return GpuParticleEditorService.WithState(node, state with { Program = state.Program with
                {
                    Flow = [.. state.Program.Flow.Select(step => step.Kind == FlowKind.Spawn ? step with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Sphere } } : step)]
                } });
            })]
        };
        Require(Failure(gpu)?.Contains("has a Sphere of its own", StringComparison.Ordinal) == true, "A Spawn step with a shape of its own is refused: " + Failure(gpu));
    }

    // ---- GPU

    private static void VerifyGpu()
    {
        static GpuProgram With(GpuProgram program, GpuSpawnShapeSettings shape) => program with
        {
            Flow = program.Flow.Select(step => step.Kind == FlowKind.Spawn ? step with { SpawnShape = shape } : step).ToList()
        };
        var starter = GpuSamples.CreateEmitter();
        GpuSpawnShapeSettings Named(string pick) => new() { PointSet = "Ball", Picked = pick };
        string Json(GpuProgram program) => GpuCompiler.Serialize(program);
        Require(Json(GpuEmitterShapeLowering.LowerNamedShape(With(starter, Named("inside")), "Sphere", [.6f, .6f, .6f])) ==
            Json(With(starter, new() { Kind = GpuSpawnShapeKind.Sphere, Radius = .3f })), "A bare Sphere is the program of today.");
        Require(Json(GpuEmitterShapeLowering.LowerNamedShape(With(starter, Named("inside")), "Box", [2, 1, 6])) ==
            Json(With(starter, new() { Kind = GpuSpawnShapeKind.Box, HalfExtents = [1, .5, 3] })), "A bare Box is the program of today.");
        Require(Json(GpuEmitterShapeLowering.LowerNamedShape(With(starter, Named("edge")), "Disk", [2, 1, 2], true)) ==
            Json(With(starter, new() { Kind = GpuSpawnShapeKind.Circle, Radius = 1 })), "A bare standing Circle is the program of today.");
        foreach (var (shape, size, standing) in new[] { ("Sphere", new float[] { 2, 4, 6 }, false), ("Disk", new float[] { 2, 1, 2 }, false), ("Disk", new float[] { 2, 1, 4 }, true) })
            GpuCompiler.Compile(GpuEmitterShapeLowering.LowerNamedShape(With(starter, Named("edge")), shape, size, standing));
        var table = GpuEmitterShapeLowering.LowerNamedShape(With(starter, Named("surface")));
        Require(GpuPointSets.Used(table).SequenceEqual(["Ball"]) && table.Flow.All(step => step.SpawnShape?.PointSet is null) &&
            GpuPointSets.Used(With(starter, Named("surface"))).SequenceEqual(["Ball"]), "The surface reads the Point Set, and the name counts as a reader before.");
        GpuCompiler.Compile(With(starter, Named("surface")));

        // In an effect: the name goes, and with a formula the points too.
        var root = GraphLayers.Ensure(ParticleSamples.Create("GpuCameraSnowFollow"), GraphLayer.Attribute, out _);
        GraphSnapshot Emit(string pick) => root with
        {
            Nodes = [.. root.Nodes.Select(node =>
            {
                if (node.Kind == GraphLayers.AttributeKind) return node with { ChildGraph = new([Shape("Sphere", "Ball", ShapeCards.Recipe("Sphere"))], []) };
                if (node.KindDomain != "GpuParticle") return node;
                var state = GpuParticleEditorService.ReadState(node);
                return GpuParticleEditorService.WithState(node, state with { Program = With(state.Program, Named(pick)) });
            })]
        };
        Require(Sets(Emit("inside")) == 0 && Sets(Emit("surface")) == 1, "The GPU Spawn step decides like the node.");
        SpawnableGroupPackage.Compile(Emit("inside"));
        SpawnableGroupPackage.Compile(Emit("surface"));
        Require(Failure(Emit("edge"))?.Contains(EmitShapes.Text("ClosedEdge", "Ball"), StringComparison.Ordinal) == true, "The GPU Spawn step has the same reasons.");
    }

    // ---- the native host

    private sealed class Native : IDisposable
    {
        private readonly nint _library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());

        /// <summary>Position and colour (the normal of the scene) of all particles, at the end of the step they are born in, exactly as Core has them.</summary>
        public Lanes[] Particles(GraphSnapshot graph, double step = .5)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                var advance = Export<Advance>("libera_spawnable_host_advance");
                Check(advance(host, 0, 0));
                // One long step: the new particles are read where they were born.
                Check(advance(host, step, step));
                var id = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, id, out var alive));
                var result = new Lanes[alive];
                for (uint index = 0; index < alive; ++index)
                {
                    Check(Export<Particle>("libera_spawnable_host_cpu_particle_at")(host, id, index, memory));
                    result[index] = new(Enumerable.Range(0, 6).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray());
                }
                return result;
            }
            finally { Marshal.FreeHGlobal(memory); Check(Export<Release>("libera_spawnable_host_release")(host)); }
        }

        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));
        private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);
        public void Dispose() => NativeLibrary.Free(_library);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    }

    // Equal only when every bit is.
    private sealed class Lanes(double[] values) : IEquatable<Lanes>
    {
        private readonly double[] _values = values;
        public double this[int lane] => _values[lane];
        public IEnumerable<(double First, double Second)> Zip(Lanes other) => _values.Zip(other._values);
        public bool Equals(Lanes? other) => other is not null && _values.Select(BitConverter.DoubleToInt64Bits).SequenceEqual(other._values.Select(BitConverter.DoubleToInt64Bits));
        public override bool Equals(object? other) => Equals(other as Lanes);
        public override int GetHashCode() => _values.Length > 0 ? _values[0].GetHashCode() : 0;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
