using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Tests;

// Point Sets (docs/design/point-sets-attributes.md): source graph → package → native CPU particles.
internal static partial class PointSetCompilationTests
{
    // Puts a Point Set Weight between the Attribute Graph's first Point Set Output and its source.
    public static GraphSnapshot Weighted(GraphSnapshot root, string attribute, string lane, double low, double high, string bones = "")
    {
        var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
        var graph = layer.ChildGraph!;
        var output = graph.Nodes.First(node => node.Kind.Value == PointSetTable.OutputKind);
        var edge = graph.Connections.Single(item => item.TargetNodeId == output.Id && item.TargetPortId == "model");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.WeightKind))!;
        var weight = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Weight", output.X - 200, output.Y + 160, definition.PortType,
            definition.PortCategory, Parameters:
            [
                new NodeParameterSnapshot("attribute", "string", System.Text.Json.JsonSerializer.SerializeToElement(attribute)),
                new NodeParameterSnapshot("lane", "string", System.Text.Json.JsonSerializer.SerializeToElement(lane)),
                new NodeParameterSnapshot("low", "float", System.Text.Json.JsonSerializer.SerializeToElement(low)),
                new NodeParameterSnapshot("high", "float", System.Text.Json.JsonSerializer.SerializeToElement(high)),
                new NodeParameterSnapshot("bones", "string", System.Text.Json.JsonSerializer.SerializeToElement(bones)),
                new NodeParameterSnapshot("sections", "string", System.Text.Json.JsonSerializer.SerializeToElement(bones))
            ]);
        var child = graph with
        {
            Nodes = [.. graph.Nodes, weight],
            Connections = [.. graph.Connections.Where(item => item != edge),
                edge with { TargetNodeId = weight.Id, TargetPortId = "value" },
                new GraphConnectionSnapshot(weight.Id, output.Id, "model", "points")]
        };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    public static void Run()
    {
        var graph = LiberaFx.Tests.MeshSurfaceFixture.Create();
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        // A name the Attribute Graph does not have, and a sample with no name, are both errors that say what to do.
        Reject(Rename(graph, "Missing"), "Point Set 'Missing' is not in the Attribute Graph");
        Reject(Rename(graph, ""), "needs a Point Set");
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        Reject(graph with { Nodes = graph.Nodes.Where(node => node.Id != layer.Id).ToArray() }, "is not in the Attribute Graph");
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var fieldRead = Export<FieldRead>("libera_spawnable_host_cpu_field_read");
            var meshIdentities = Export<MeshIdentities>("libera_spawnable_host_point_set_mesh_identities");
            var setMesh = Export<SetMesh>("libera_spawnable_host_set_point_set_mesh");
            var skinnedIdentities = Export<MeshIdentities>("libera_spawnable_host_point_set_skinned_mesh_identities");
            var setSkin = Export<SetSkin>("libera_spawnable_host_set_point_set_mesh_skin");
            var setPose = Export<SetPose>("libera_spawnable_host_set_point_set_mesh_pose");
            var setMorphs = Export<SetMorphs>("libera_spawnable_host_set_point_set_mesh_morphs");
            var setMorphWeights = Export<SetMorphWeights>("libera_spawnable_host_set_point_set_mesh_morph_weights");
            var first = Evaluate(graph);
            // #110 Use Frozen: the set built from the package's frozen points samples the same place as the live source.
            var output = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
            var frozenBytes = LiberaFx.Services.Bake.PointSetBaker.Freeze(graph, output, PreviewNativeLibrary.ResolveLibraryPath());
            var frozenOutput = output with { Parameters = LiberaFx.Services.Bake.PointSetBaker.FrozenParameters(output, frozenBytes) };
            var frozenGraph = WithAttributeNode(graph, frozenOutput);
            Require(PointSetTable.Extract(frozenGraph).Sets.Single().Baked is { } carried && carried.Bytes.SequenceEqual(frozenBytes) &&
                !LiberaFx.Services.Bake.PointSetBaker.IsStale(frozenGraph, frozenOutput), "Use Frozen carries the frozen bytes and is up to date.");
            var frozenFirst = Evaluate(frozenGraph);
            for (var lane = 0; lane < 3; ++lane)
                Require(Math.Abs(frozenFirst[lane] - first[lane]) < 1e-6, $"A frozen Point Set samples the live place: {string.Join(",", frozenFirst)} vs {string.Join(",", first)}.");
            Reject(WithAttributeNode(graph, output with { Parameters = [.. output.Parameters ?? [], new("useFrozen", "bool", JsonSerializer.SerializeToElement(true))] }),
                "nothing is frozen");
            // Frozen points whose end is missing.
            Reject(WithAttributeNode(graph, output with { Parameters = LiberaFx.Services.Bake.PointSetBaker.FrozenParameters(output, frozenBytes[..^4]) }),
                $"Point Set '{output.Parameters!.Single(value => value.Id == "name").Value.GetString()}': this editor cannot read the frozen points. Press Freeze again");
            var transformDefinition = GraphNodeDefinition.Find(new("Transform"))!;
            var transform = new GraphNodeSnapshot(Guid.NewGuid(), transformDefinition.Kind, "Emitter placement", 0, 0,
                transformDefinition.PortType, transformDefinition.PortCategory, Parameters:
                [new("position", "vector3", JsonSerializer.SerializeToElement(new[] { 10d, 2, -3 }))]);
            var moved = Evaluate(graph with { Nodes = [.. graph.Nodes, transform], Connections =
                // Replaces the sample's Owner Matrix wire.
                [.. graph.Connections.Where(e => !(e.TargetNodeId == system.Id && e.TargetPortId == "emitterMatrix")),
                 new(transform.Id, system.Id, "emitterMatrix", "value")] });
            for (var lane = 0; lane < 3; ++lane)
                // #144: the VM computes in binary32, so the moved place matches to float precision.
                Require(Math.Abs(moved[lane] - first[lane] - new[] { 10d, 2, -3 }[lane]) < 1e-5,
                    "Emitter Matrix must transform a deterministic mesh sample exactly once.");
            // A Location stored at Spawn (Particle Stage Output) and read in Update keeps each particle on the surface.
            var stuck = Evaluate(Stick(graph), onSurfaceAfterStep: true);
            for (var lane = 0; lane < 3; ++lane)
                Require(Math.Abs(stuck[lane] - first[lane]) < 1e-12, "The same random stream must give the same place.");
            ParticlePoints();
            EventPoints(library);
            FieldRoute();
            TopologyRoute();
            FieldTopologyRoute();
            EngineMesh(false);
            EngineMesh(true);
            EngineMesh(true, bones: true);
            EngineMesh(false, morph: true);
            WeightedSurface();
            ProceduralSpline();
            HandedToPlacedEffect(graph, layer.ChildGraph!.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel").Id, library);
            PointAttributes();
            PointNormals();
            BakedColumns(library);
            TextSample(library);
            LettersAsShapes(library);
            Console.WriteLine("Point Sets: source graph → compiled package → native CPU particles, surface sampling, outward motion, emitter matrix, stored Locations, Particle Points, the Field route (carried colour), the Topology and Field → Topology routes, Engine and Skeletal Meshes, morphs, Point Set Weight, frozen Point Sets, the Procedural Spline curve, its Uniform and Sweep picks, Sample Curve, Follow Curve, Engine Splines, External Points and the Curve Field passed.");

            // #105 Procedural Spline: a closed Catmull-Rom circle (radius 2, eight knots in the XZ plane) as the source.
            // Surface sampling picks segments by length, so the burst lies on the circle and goes all the way round.
            void ProceduralSpline()
            {
                var attributes = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
                var child = attributes.ChildGraph!;
                var model = child.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
                var definition = GraphNodeDefinition.Find(new(PointSetTable.ProceduralSplineKind))!;
                var knots = "[" + string.Join(",", Enumerable.Range(0, 8).Select(i =>
                    FormattableString.Invariant($"{{\"position\":[{2 * Math.Cos(i * Math.PI / 4):R},0,{2 * Math.Sin(i * Math.PI / 4):R}]}}"))) + "]";
                var spline = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Ring", 0, 0, definition.PortType, definition.PortCategory,
                    Parameters: [new("closed", "bool", JsonSerializer.SerializeToElement(true)), new("knots", "string", JsonSerializer.SerializeToElement(knots))]);
                child = child with
                {
                    Nodes = [.. child.Nodes.Where(node => node.Id != model.Id), spline],
                    Connections = child.Connections.Select(edge => edge.SourceNodeId == model.Id ? edge with { SourceNodeId = spline.Id, SourcePortId = "points" } : edge).ToArray()
                };
                var curveGraph = graph with { Nodes = graph.Nodes.Select(node => node.Id == attributes.Id ? node with { ChildGraph = child } : node).ToArray() };
                Require(PointSetTable.Extract(curveGraph).Sets.Single().Curve is { Type: ProceduralCurve.CatmullRom, Closed: true, KnotCount: 8 },
                    "The Procedural Spline's curve is read with its defaults (Catmull-Rom) and Closed.");
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(curveGraph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Check(advance(host, 0, 0));
                    var id = system.Id.ToByteArray(true);
                    Check(count(host, id, out var alive));
                    var quadrants = new int[4];
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, id, index, memory));
                        var x = CpuParticleSnapshotLayout.Lane(memory, 0);
                        var y = CpuParticleSnapshotLayout.Lane(memory, 1);
                        var z = CpuParticleSnapshotLayout.Lane(memory, 2);
                        Require(Math.Abs(Math.Sqrt(x * x + z * z) - 2) < .03 && Math.Abs(y) < 1e-6, $"Particle {index} at ({x}, {y}, {z}) is on the circle.");
                        ++quadrants[(x >= 0 ? 0 : 1) + (z >= 0 ? 0 : 2)];
                    }
                    Require(alive == 256 && quadrants.All(n => n > 40), $"The burst goes round the circle ({alive} alive; {string.Join(", ", quadrants)}).");
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
                CurveStrips(bytes, PointSetTable.Extract(curveGraph).Sets.Single().Curve!);
                CurveParticles(curveGraph, system.Id, create, advance, release, count, particle);
                EngineCurves(curveGraph, spline.Id, system.Id, library);
                BoneSlots(library);
                SharedPoints(curveGraph, spline.Id, system.Id, library);
                Expect(() => PointSetTable.Extract(Replace(curveGraph, spline, "[{\"position\":[0,0,0]}]")), "at least two knots");
                Expect(() => PointSetTable.Extract(Replace(curveGraph, spline, "[{\"position\":[0,0]},{\"position\":[1,0,0]}]")), "needs three numbers");
                Expect(() => PointSetTable.Extract(Replace(curveGraph, spline, "nope")), "not valid JSON");

                static GraphSnapshot Replace(GraphSnapshot root, GraphNodeSnapshot node, string knots)
                {
                    var layer = root.Nodes.Single(item => item.Kind == GraphLayers.AttributeKind);
                    var replaced = layer.ChildGraph! with { Nodes = layer.ChildGraph.Nodes.Select(item => item.Id == node.Id
                        ? item with { Parameters = [new("knots", "string", JsonSerializer.SerializeToElement(knots))] } : item).ToArray() };
                    return root with { Nodes = root.Nodes.Select(item => item.Id == layer.Id ? item with { ChildGraph = replaced } : item).ToArray() };
                }
            }

            // #116 several curves in one set, before a card makes one: seven knots in twelve strips take the bytes of the eight knots, so
            // they fit into the same package. A square around x -5, an open line at x 5, and ten empty strips.
            void CurveStrips(byte[] package, ProceduralCurve ring)
            {
                static byte[] Written(ProceduralCurve curve)
                {
                    using var stream = new MemoryStream();
                    using (var writer = new BinaryWriter(stream)) curve.Write(writer);
                    return stream.ToArray();
                }
                static float[] Knot(float x, float y, float z) => [x, y, z, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1];
                var strips = new ProceduralCurve(ProceduralCurve.Bezier, false,
                    [.. Knot(-6, 0, -1), .. Knot(-4, 0, -1), .. Knot(-4, 0, 1), .. Knot(-6, 0, 1), .. Knot(5, 0, -2), .. Knot(5, 0, 0), .. Knot(5, 0, 2)])
                    { Strips = [(4, true), .. Enumerable.Repeat((0, true), 10), (3, false)] };
                byte[] before = Written(ring), after = Written(strips);
                Require(Written(ring with { Strips = [(8, true)] }).SequenceEqual(before), "One strip is written as the plain curve.");
                Expect(() => Written(strips with { Strips = [(4, true), (2, false)] }), "do not fit");
                Expect(() => Written(strips with { Strips = [(6, true), (1, false)] }), "do not fit");
                var at = package.AsSpan().IndexOf(before);
                Require(before.Length == after.Length && at > 0, "The package holds the curve as it was written.");
                var changed = package.ToArray();
                after.CopyTo(changed, at);
                Check(create(changed, (ulong)changed.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Check(advance(host, 0, 0));
                    var id = system.Id.ToByteArray(true);
                    Check(count(host, id, out var alive));
                    int square = 0, closing = 0, line = 0;
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, id, index, memory));
                        double x = CpuParticleSnapshotLayout.Lane(memory, 0), z = CpuParticleSnapshotLayout.Lane(memory, 2);
                        if (Math.Abs(x - 5) < 1e-3 && Math.Abs(z) < 2.001) ++line;
                        else if (Math.Abs(Math.Max(Math.Abs(x + 5), Math.Abs(z)) - 1) < 1e-3)
                        {
                            ++square;
                            if (x < -5.999) ++closing;
                        }
                    }
                    Require(line + square == alive && line > alive / 5 && square > alive / 2 && closing > alive / 12,
                        $"Particles lie on the closed square and on the open line, not between them ({alive}: {square} with {closing} on the closing side, {line}).");
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
                changed[at + 10] = 5; // the first strip says five knots: the sum is wrong
                Require(create(changed, (ulong)changed.Length, 32, 64 * 1024 * 1024, 4096, 10000, out _) != 0, "Strips that do not fit the knots are refused.");
            }

            // Point Set Weight: Position.y masked at 0.01 keeps the sphere's upper half (the equator ring excluded),
            // so every particle of the burst starts at y >= 0.
            void WeightedSurface()
            {
                var weighted = Weighted(graph, "Position", "y", .01, .01);
                Require(PointSetTable.Extract(weighted).Sets.Single().Weighting is { Attribute: 0, Lane: 1, Low: .01f, High: .01f },
                    "The weighting is read through the Point Set Weight.");
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(weighted));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Check(advance(host, 0, 0));
                    var id = system.Id.ToByteArray(true);
                    Check(count(host, id, out var alive));
                    var lowest = double.MaxValue;
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, id, index, memory));
                        lowest = Math.Min(lowest, CpuParticleSnapshotLayout.Lane(memory, 1));
                    }
                    Require(alive == 256 && lowest >= -1e-6, $"Every weighted sample is on the upper half ({alive} alive, lowest y {lowest}).");
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
                Expect(() => PointSetTable.Extract(Weighted(graph, "UV0", "z", 0, 1)), "has only 2 channels");
                Expect(() => PointSetTable.Extract(Weighted(graph, "Color", "x", 1, 0)), "High must be at least Low");
            }

            // Attribute → Field: the tagged sphere's points are collected by the Field "Body"; sparks crossing the
            // shell (|r - 1| < 0.1) glow (alpha = fade × (0.12 + influence)) far more than the young ones deep inside.
            void FieldRoute()
            {
                var graph = LiberaFx.Tests.RouteFixtures.PointSetField();
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                var package = SpawnableGroupPackage.Compile(graph);
                Require(BitConverter.ToUInt32(package.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage, "A tagged Point Set is written in the scope table.");
                var bytes = SpawnableGroupPackageBinary.Serialize(package);
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    for (var step = 0; step <= 12; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    Check(count(host, sparks, out var alive));
                    double shell = 0, inner = 0;
                    int shellCount = 0, innerCount = 0;
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, sparks, index, memory));
                        var p = Enumerable.Range(0, 3).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray();
                        var alpha = CpuParticleSnapshotLayout.Lane(memory, 6);
                        var radius = Math.Sqrt(p.Sum(value => value * value));
                        if (Math.Abs(radius - 1) < .1) { shell += alpha; shellCount++; }
                        else if (radius < .4) { inner += alpha; innerCount++; }
                    }
                    Require(shellCount > 0 && innerCount > 0, $"Sparks reach the shell ({shellCount}) and the inside ({innerCount}).");
                    Require(shell / shellCount > 2 * (inner / innerCount),
                        $"Sparks glow on the sphere's shell: mean alpha {shell / shellCount:F3} there, {inner / innerCount:F3} inside.");
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }

                // Carried colour: the sparks take the Field's Color, the nearest sphere point's colour. A procedural
                // mesh's points are white, and a spark with no point in range reads transparent black.
                GraphSnapshot Carry(GraphSnapshot scope)
                {
                    var field = scope.Nodes.FirstOrDefault(node => node.Name == "Near the stream");
                    var output = scope.Nodes.FirstOrDefault(node => node.Name == "Update output");
                    if (field is not null && output is not null)
                        return scope with
                        {
                            Connections = scope.Connections.Select(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "color"
                                ? edge with { SourceNodeId = field.Id, SourcePortId = "color" } : edge).ToArray()
                        };
                    return scope with { Nodes = scope.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Carry(child) } : node).ToArray() };
                }
                var carried = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Carry(graph)));
                Check(create(carried, (ulong)carried.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
                memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    for (var step = 0; step <= 12; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    Check(count(host, sparks, out var alive));
                    int white = 0, clear = 0;
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, sparks, index, memory));
                        var p = Enumerable.Range(0, 3).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray();
                        var color = Enumerable.Range(0, 4).Select(lane => CpuParticleSnapshotLayout.Lane(memory, 3 + lane)).ToArray();
                        var radius = Math.Sqrt(p.Sum(value => value * value));
                        if (Math.Abs(radius - 1) < .1 && color.All(value => value == 1)) white++;
                        else if (radius < .4 && color.All(value => value == 0)) clear++;
                        else if (Math.Abs(radius - 1) < .1 || radius < .4)
                            throw new InvalidOperationException($"A spark at radius {radius:F3} carries ({string.Join(", ", color)}).");
                    }
                    Require(white > 0 && clear > 0, $"Sparks carry the sphere's white on the shell ({white}) and nothing inside ({clear}).");
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            }

            // Attribute → Field → Topology → Emission: the torus's points are remembered by the Field Seeds; the topology
            // Lattice joins what Seeds holds; Topology Points make it the line set Lattice Lines, where the sparks are born.
            void FieldTopologyRoute()
            {
                var graph = RouteFixtures.PointSetFieldTopology();
                var table = PointSetTable.Extract(graph);
                Require(table.Sets.Count == 2 && table.Sets[1].TopologyRoute is { Rule: "spatial", PointSet: -1 },
                    "Topology Points resolve the Lattice topology over the Seeds Field.");
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var snapshots = new byte[CpuParticleSnapshotLayout.Size * 4096];
                try
                {
                    for (var step = 0; step <= 10; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    var none = new byte[16];
                    Check(fieldRead(host, none, 0, 0, 0, snapshots, 4096, out var remembered));
                    Check(fieldRead(host, none, 0, 0x10001, 0, snapshots, 4096, out var linePoints));
                    Require(remembered > 100 && linePoints > 0, $"Seeds remembers the torus ({remembered} points) and Lattice Lines holds {linePoints} strip points.");
                    Check(count(host, sparks, out var alive));
                    Require(alive > 0, "The sparks are born on Lattice Lines.");
                }
                finally { Check(release(host)); }
            }

            // Attribute → Topology → Emission: the Shell sphere's points joined by Spatial (topology Web) become the
            // line set Web Lines; its points are Shell vertices (on the unit sphere) and the sparks are born on its lines.
            void TopologyRoute()
            {
                var graph = RouteFixtures.PointSetTopology();
                var table = PointSetTable.Extract(graph);
                Require(table.Sets.Count == 2 && table.Sets[1].TopologyRoute is { Rule: "spatial", PointSet: 0 },
                    "Topology Points resolve the Web topology over the Shell Point Set.");
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var snapshots = new byte[CpuParticleSnapshotLayout.Size * 4096];
                try
                {
                    for (var step = 0; step <= 6; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    var none = new byte[16];
                    Check(fieldRead(host, none, 0, 0x10000, 0, snapshots, 4096, out var shellPoints));
                    Check(fieldRead(host, none, 0, 0x10001, 0, snapshots, 4096, out var linePoints));
                    Require(shellPoints > 100 && linePoints > shellPoints, $"Web Lines hold the strip points ({linePoints}) of the Shell's {shellPoints} points.");
                    for (var index = 0; index < linePoints; index++)
                    {
                        var radius = Math.Sqrt(Enumerable.Range(0, 3).Sum(lane => Math.Pow(CpuParticleSnapshotLayout.Lane(snapshots, index, lane), 2)));
                        Require(Math.Abs(radius - 1) < 1e-3, $"Every line point is a Shell vertex ({radius}).");
                    }
                    Check(count(host, sparks, out var alive));
                    var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                    try
                    {
                        var away = 0;
                        for (uint index = 0; index < alive; ++index)
                        {
                            Check(particle(host, sparks, index, memory));
                            var x = CpuParticleSnapshotLayout.Lane(memory, 0);
                            var z = CpuParticleSnapshotLayout.Lane(memory, 2);
                            if (x * x + z * z > 1e-6) away++;
                        }
                        Require(alive > 10 && away == alive, $"The sparks are born on the Web lines, not at the origin ({away} of {alive}).");
                    }
                    finally { Marshal.FreeHGlobal(memory); }
                }
                finally { Check(release(host)); }
            }

            // Engine Mesh: the sample's sphere replaced by an engine mesh identity. The host lists it; until the engine
            // supplies the mesh the set is empty (particles start at the emitter), then they start on the given quad (y = 5).
            // Skeletal Mesh (#103 phase 5): the same quad on one bone, which the pose lifts by 3: particles start at y = 8.
            // bones: a Point Set Weight by the bone group "Hand*" — the quad's right edge (points 1, 2) is on Hand_L, so the
            // triangle holding both weighs twice the other and the particles lean to +x.
            void EngineMesh(bool skinned, bool bones = false, bool morph = false)
            {
                var identity = skinned ? "/Game/Test/SK_Quad.SK_Quad" : "/Game/Test/SM_Quad.SM_Quad";
                var attributes = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
                var child = attributes.ChildGraph!;
                var model = child.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
                var definition = GraphNodeDefinition.Find(new(skinned ? PointSetTable.SkeletalMeshKind : PointSetTable.EngineMeshKind))!;
                var mesh = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Rock", 0, 0, definition.PortType, definition.PortCategory,
                    Parameters: [new("mesh", "string", JsonSerializer.SerializeToElement(identity))]);
                child = child with
                {
                    Nodes = [.. child.Nodes.Where(node => node.Id != model.Id), mesh],
                    Connections = child.Connections.Select(edge => edge.SourceNodeId == model.Id ? edge with { SourceNodeId = mesh.Id, SourcePortId = "points" } : edge).ToArray()
                };
                var engineGraph = graph with { Nodes = graph.Nodes.Select(node => node.Id == attributes.Id ? node with { ChildGraph = child } : node).ToArray() };
                if (bones)
                {
                    Expect(() => PointSetTable.Extract(Weighted(graph, "Bones", "x", .5, .5, "Hand*")), "needs a Skeletal Mesh");
                    Expect(() => PointSetTable.Extract(Weighted(engineGraph, "Bones", "x", .5, .5, " , ")), "name the bones");
                    engineGraph = Weighted(engineGraph, "Bones", "x", .5, .5, "Hand*, Spine");
                    Require(PointSetTable.Extract(engineGraph).Sets.Single().Weighting is { Attribute: 6, Names: ["Hand*", "Spine"] },
                        "The bone group is read from the Point Set Weight.");
                }
                else
                {
                    // #101 sections: material sections by name pattern or "#k"; the package carries the names.
                    var sectioned = Weighted(engineGraph, "Sections", "x", .5, .5, "Body*, #2");
                    Require(PointSetTable.Extract(sectioned).Sets.Single().Weighting is { Attribute: 7, Names: ["Body*", "#2"] },
                        "The section group is read from the Point Set Weight.");
                    Expect(() => PointSetTable.Extract(Weighted(engineGraph, "Sections", "x", .5, .5, " , ")), "name the");
                    var sectionBytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(sectioned));
                    Check(create(sectionBytes, (ulong)sectionBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var sectionHost));
                    Check(release(sectionHost));
                }
                Require(PointSetTable.Extract(engineGraph).EngineMeshes.SequenceEqual([identity]), "The table names the engine mesh.");
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(engineGraph));
                var id = system.Id.ToByteArray(true);
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Require(meshIdentities(host, null, 0, out var size, out var names) == 4 /* insufficient work */ && names == 1, "One mesh is needed.");
                    var buffer = new byte[size];
                    Check(meshIdentities(host, buffer, size, out _, out _));
                    Require(System.Text.Encoding.UTF8.GetString(buffer, 0, (int)size - 1) == identity, "The host names the mesh.");
                    double Highest()
                    {
                        Check(count(host, id, out var alive));
                        var highest = double.MinValue;
                        for (uint index = 0; index < alive; ++index)
                        {
                            Check(particle(host, id, index, memory));
                            highest = Math.Max(highest, CpuParticleSnapshotLayout.Lane(memory, 1));
                        }
                        return alive == 0 ? double.NaN : highest;
                    }
                    // A 2 x 2 quad at y = 5 facing up: 18 floats a vertex (position, normal, tangent, uv, uv2, color).
                    var vertices = new float[4 * 18];
                    float[][] corners = [[-1, 5, -1], [1, 5, -1], [1, 5, 1], [-1, 5, 1]];
                    for (var v = 0; v < 4; v++)
                    {
                        corners[v].CopyTo(vertices, v * 18);
                        vertices[v * 18 + 4] = 1;   // normal +Y
                        vertices[v * 18 + 6] = 1;   // tangent +X
                        vertices[v * 18 + 9] = 1;
                        for (var lane = 0; lane < 4; lane++) vertices[v * 18 + 14 + lane] = 1;
                    }
                    Require(setMesh(host, "", vertices, 4, [0, 2, 1], 3) != 0, "An empty identity is rejected.");
                    Check(setMesh(host, identity, vertices, 4, [0, 2, 1, 0, 3, 2], 6));
                    Require(skinnedIdentities(host, null, 0, out var skinnedSize, out var skinnedNames) == (skinned ? 4 : 0) &&
                            skinnedNames == (skinned ? 1u : 0u), "Only a Skeletal Mesh is listed as skinned.");
                    if (skinned)
                    {
                        var pose = new float[] { 1, 0, 0, 0, 0, 1, 0, 3, 0, 0, 1, 0 };
                        Require(setPose(host, identity, pose, 1) != 0, "A pose needs the skin first.");
                        Require(setSkin(host, identity, new ushort[12], new float[12], 3, 1, null, 0) != 0, "The skin covers every vertex.");
                        if (bones)
                        {
                            var boneNames = System.Text.Encoding.UTF8.GetBytes("Root\0Hand_L\0");
                            Require(setSkin(host, identity, new ushort[16], new float[16], 4, 2, boneNames, 5) != 0, "Bone names fill their bytes exactly.");
                            Check(setSkin(host, identity, [0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0],
                                [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0], 4, 2, boneNames, (uint)boneNames.Length));
                            Check(setPose(host, identity, [.. pose, .. pose], 2));
                        }
                        else
                        {
                            Check(setSkin(host, identity, new ushort[16], [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0], 4, 1, null, 0));
                            Require(setPose(host, identity, pose, 2) != 0, "The pose has one matrix per bone.");
                            Check(setPose(host, identity, pose, 1));
                        }
                    }
                    if (morph)
                    {
                        // One morph lifting every vertex by 2: weight 0 leaves the quad, 1 lifts it to y = 7.
                        var deltas = new float[4 * 6];
                        for (var v = 0; v < 4; v++) deltas[v * 6 + 1] = 2;
                        Require(setMorphWeights(host, identity, [1], 1) != 0, "Morph weights need the morphs first.");
                        Require(setMorphs(host, identity, deltas, 3, 1) != 0, "The morph covers every vertex.");
                        Check(setMorphs(host, identity, deltas, 4, 1));
                        Require(setMorphWeights(host, identity, [1, 1], 2) != 0, "One weight a morph.");
                        Check(setMorphWeights(host, identity, [1], 1));
                    }
                    for (var step = 0; step <= 3; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    var expected = skinned ? 7.5 : morph ? 6.5 : 4.5;
                    Require(Highest() > expected && Highest() < expected + 1.5, $"The particles start on the mesh the engine supplied ({Highest()}).");
                    if (bones)
                    {
                        // Unweighted the mean x is 0; weighted 2:1 toward the triangle with mean x 1/3 it is 1/9.
                        Check(count(host, id, out var alive));
                        var meanX = 0d;
                        for (uint index = 0; index < alive; ++index)
                        {
                            Check(particle(host, id, index, memory));
                            meanX += CpuParticleSnapshotLayout.Lane(memory, 0) / alive;
                        }
                        Require(alive == 256 && meanX > .05 && meanX < .2, $"The bone group favours the Hand_L edge (mean x {meanX:F3}).");
                    }
                }
                finally { Check(release(host)); }
                // With no mesh supplied the set is empty and the burst starts at the emitter.
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
                try
                {
                    for (var step = 0; step <= 3; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    Check(count(host, id, out var alive));
                    Check(particle(host, id, 0, memory));
                    Require(alive > 0 && Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 1)) < 2, "Without the mesh the particles start at the emitter.");
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            }

            // Particle Points: Echo emits from the Sparks fountain's particles of the previous frame. Sparks rise from
            // the origin, so Echo particles start above it; an empty or unread Trail would leave them at the origin.
            void ParticlePoints()
            {
                var trail = LiberaFx.Tests.RouteFixtures.ParticlePoints();
                Reject(trail with { Nodes = trail.Nodes.Select(node => node.Name == "Sparks" ? node with { Name = "Embers" } : node).ToArray() },
                    "not a particle system of this effect");
                var echo = trail.Nodes.Single(node => node.Name == "Echo").Id.ToByteArray(true);
                var sparks = trail.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(trail));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    for (var step = 0; step <= 10; ++step) Check(advance(host, step * .1, step == 0 ? 0 : .1));
                    Check(count(host, sparks, out var sparkCount));
                    Check(count(host, echo, out var echoCount));
                    var raised = 0;
                    for (uint index = 0; index < echoCount; ++index)
                    {
                        Check(particle(host, echo, index, memory));
                        if (CpuParticleSnapshotLayout.Lane(memory, 1) > .2) raised++;
                    }
                    Require(sparkCount > 50 && echoCount > 50 && raised > echoCount * .8,
                        $"Echo emits from the Sparks particles ({raised} of {echoCount} Echo particles above the origin, {sparkCount} sparks).");
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            }

            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            static void Expect(Action action, string message)
            {
                try { action(); }
                catch (InvalidDataException exception) when (exception.Message.Contains(message, StringComparison.Ordinal)) { return; }
                throw new InvalidOperationException("Expected an error containing: " + message);
            }

            double[] Evaluate(GraphSnapshot source, bool onSurfaceAfterStep = false)
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(source));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Check(advance(host, 0, 0));
                    var id = system.Id.ToByteArray(true);
                    Check(count(host, id, out var alive));
                    Require(alive == 256, "The Point Set sample must spawn its complete burst.");
                    double[]? firstPosition = null;
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, id, index, memory));
                        var position = Position();
                        if (ReferenceEquals(source, graph))
                        {
                            var radius = Math.Sqrt(position.Sum(value => value * value));
                            Require(radius > .96 && radius < 1.001, "Particles must originate on the triangulated sphere surface.");
                        }
                        firstPosition ??= position;
                    }
                    Check(particle(host, id, 0, memory));
                    var before = Position();
                    Check(advance(host, .1, .1));
                    Check(particle(host, id, 0, memory));
                    var after = Position();
                    if (onSurfaceAfterStep)
                    {
                        var radius = Math.Sqrt(after.Sum(value => value * value));
                        Require(radius > .96 && radius < 1.001 && Math.Sqrt(after.Zip(before, (a, b) => (a-b)*(a-b)).Sum()) < 1e-9,
                            "A stored Location must read back the same surface point in Update.");
                    }
                    else Require(Math.Sqrt(after.Zip(before, (a, b) => (a-b)*(a-b)).Sum()) > .25,
                        "The surface normal must produce outward particle velocity.");
                    return firstPosition!;
                    double[] Position() => Enumerable.Range(0, 3).Select(lane =>
                        CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray();
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            }
        }
        finally { NativeLibrary.Free(library); }
    }
    private static GraphSnapshot MapStages(GraphSnapshot graph, Func<string, GraphSnapshot, GraphSnapshot> map) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Kind.Value != "CpuParticle" ? node : node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = node.ChildGraph.Nodes.Select(stage => CpuParticleSchema.IsStage(stage.Kind)
                    ? stage with { ChildGraph = map(CpuParticleSchema.Name(stage.Kind), stage.ChildGraph!) } : stage).ToArray()
            }
        }).ToArray()
    };

    private static GraphSnapshot Rename(GraphSnapshot graph, string name) => MapStages(graph, (_, stage) => stage with
    {
        Nodes = stage.Nodes.Select(node => node.Kind.Value != "PointSetSample" ? node : node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != "pointSet"),
                new NodeParameterSnapshot("pointSet", "string", JsonSerializer.SerializeToElement(name))]
        }).ToArray()
    });

    // Spawn stores its Location; Update reads Position back from it instead of moving the particle.
    private static GraphSnapshot Stick(GraphSnapshot graph) => MapStages(graph, (name, stage) =>
    {
        if (name == "CpuParticleSpawn")
        {
            var sample = stage.Nodes.Single(node => node.Kind.Value == "PointSetSample");
            var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            return stage with { Connections = [.. stage.Connections, new GraphConnectionSnapshot(sample.Id, output.Id, "location", "location")] };
        }
        var input = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var updateOutput = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var definition = GraphNodeDefinition.Find(new("PointSetRead"))!;
        var read = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Stored place", 0, 0, definition.PortType, definition.PortCategory);
        return stage with
        {
            Nodes = [.. stage.Nodes, read],
            Connections = [.. stage.Connections.Where(edge => !(edge.TargetNodeId == updateOutput.Id && edge.TargetPortId == "position")),
                new GraphConnectionSnapshot(input.Id, read.Id, "location", "location"),
                new GraphConnectionSnapshot(read.Id, updateOutput.Id, "position", "Position")]
        };
    });

    // The root with one Attribute-graph node replaced.
    private static GraphSnapshot WithAttributeNode(GraphSnapshot root, GraphNodeSnapshot replacement)
    {
        var layer = root.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph! with { Nodes = layer.ChildGraph!.Nodes.Select(node => node.Id == replacement.Id ? replacement : node).ToArray() };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    private static void Reject(GraphSnapshot graph, string message)
    {
        try { SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error) when (error.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"A Point Set error mentioning \"{message}\" was expected.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native Point Set particle operation failed: " + result);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int MeshIdentities(ulong host, byte[]? buffer, uint capacity, out uint bytes, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl, CharSet = CharSet.Ansi)] private delegate int SetMesh(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, float[] vertices, uint vertexCount, uint[] indices, uint indexCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSkin(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, ushort[] bones, float[] weights, uint vertexCount, uint boneCount, byte[]? boneNames, uint boneNamesBytes);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetMorphs(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, float[] deltas, uint vertexCount, uint morphCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetMorphWeights(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, float[] weights, uint morphCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetPose(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, float[] matrices, uint boneCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FieldRead(ulong host, byte[] container, ulong instance, uint field, uint first, byte[] output, uint capacity, out uint written);
}
