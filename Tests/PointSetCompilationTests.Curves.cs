using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Samples;

// #105 curve picks and curve nodes on CPU particles, on the closed Catmull-Rom circle of ProceduralSpline()
// (radius 2 in the XZ plane, running from +X toward +Z). There the frame at u is about: tangent
// (-sin a, 0, cos a), normal +Y, binormal = tangent x normal = (-cos a, 0, -sin a), with a = 2 pi u.
internal static partial class PointSetCompilationTests
{
    private readonly record struct Spark(ulong Id, double X, double Y, double Z)
    {
        public double Angle => (Math.Atan2(Z, X) + 2 * Math.PI) % (2 * Math.PI);
    }

    private static void CurveParticles(GraphSnapshot curveGraph, Guid system, Create create, Advance advance, Release release,
        Count count, Particle particle)
    {
        // Uniform: the 256 of the burst spread evenly along the curve, by length (here, by angle).
        var spread = Run(Spawn(curveGraph, stage => Pick(stage, "uniform", 1)), (0, 0)).OrderBy(spark => spark.Id).ToArray();
        Require(spread.Length == 256, "Uniform keeps the burst.");
        for (var index = 0; index < spread.Length; ++index)
        {
            var expected = 2 * Math.PI * index / spread.Length;
            var error = Math.Abs(Math.IEEERemainder(spread[index].Angle - expected, 2 * Math.PI));
            Require(error < .02, $"Uniform particle {index} is at {spread[index].Angle} rad, not {expected}.");
        }

        // Sweep: particles emitted at effect time 1 of a 2 s sweep start half way round, at (-2, 0, 0).
        // Spread births (#624) is off, so all of them are born at the end of this long step and have not moved yet.
        var together = WithRate(curveGraph, 20);
        together = together with { Nodes = together.Nodes.Select(node => node.Id == system ? LiberaFx.Tests.SpreadBirthsFixtures.Off(node) : node).ToArray() };
        var swept = Run(Spawn(together, stage => Pick(stage, "sweep", 2)), (0, 0), (1, 1));
        var late = swept.Where(spark => spark.Id > 256).ToArray();
        Require(late.Length > 0 && late.All(spark => Near(spark, -2, 0, 0, .03)),
            $"Sweep places the particles of t = 1 at u = .5 ({string.Join("; ", late.Take(3))}).");

        // Sample Curve: the Curve Matrix at u = .25 maps (1, 2, 3) to position + normal + 2 binormal + 3 tangent = (-3, 1, 0).
        var placed = Run(Spawn(curveGraph, MatrixPoint), (0, 0));
        Require(placed.All(spark => Near(spark, -3, 1, 0, .05)), $"The Curve Matrix places (1, 2, 3) at {placed[0]}.");

        // Follow Curve: u = .25 age, theta = 90 age degrees, radius .5: after one second at (0, 0, 2) + .5 binormal = (0, 0, 1.5).
        var followed = Run(Update(curveGraph, stage => Follow(stage, "loop", .25)), (0, 0), (1, 1));
        Require(followed.Length == 256 && followed.All(spark => Near(spark, 0, 0, 1.5, .05)),
            $"Follow Curve circles the curve: {followed[0]} after one second.");
        Require(Run(Update(curveGraph, stage => Follow(stage, "kill", 1)), (0, 0), (.5, .5), (1.5, 1)).Length == 0,
            "Follow Curve with Kill ends the particles past the end.");
        // Clamp stops at the end (u = 1, the start of the closed circle) and keeps turning: theta = 135 degrees.
        var clamped = Run(Update(curveGraph, stage => Follow(stage, "clamp", 1)), (0, 0), (.5, .5), (1.5, 1));
        Require(clamped.Length == 256 && clamped.All(spark => Near(spark, 2 - .5 * Math.Sin(Math.PI * 3 / 4), .5 * Math.Cos(Math.PI * 3 / 4), 0, .05)),
            $"Follow Curve with Clamp holds the particles at the end: {clamped.FirstOrDefault()}.");
        Reject(Spawn(curveGraph, stage => Pick(stage, "sweep", 0)), "Sweep seconds must be above 0");

        // #359: the particle's ID chooses the ring (radius 2) or the small ring (radius 1) on the wire of Point Set.
        var two = WithSmallRing(curveGraph);
        foreach (var reader in new[] { "PointSetSample", "PointSetCurveSample" })
        {
            var chosen = Run(Spawn(two, stage => Choose(stage, reader, 2, "Small")), (0, 0));
            Require(chosen.Length == 256 && chosen.All(spark => Math.Abs(Math.Sqrt(spark.X * spark.X + spark.Z * spark.Z) - (spark.Id % 2 == 0 ? 2 : 1)) < .05),
                $"{reader} reads the shape that each particle chose: {string.Join("; ", chosen.Take(4))}.");
        }
        // A mesh beside the ring: a surface pick reads both, a curve pick names the one that is not a curve.
        var mixed = WithSmallRing(curveGraph, mesh: true);
        var both = Run(Spawn(mixed, stage => Choose(stage, "PointSetSample", 2, "Small", "surface")), (0, 0));
        Require(both.Where(spark => spark.Id % 2 == 0).All(spark => Math.Abs(Math.Sqrt(spark.X * spark.X + spark.Z * spark.Z) - 2) < .05) &&
            both.Where(spark => spark.Id % 2 == 1).Any(spark => Math.Abs(spark.Y) > .05), "A surface pick chooses between a curve and a mesh.");
        Reject(Spawn(mixed, stage => Choose(stage, "PointSetCurveSample", 2, "Small")), "'Small', which is not one");
        Reject(Spawn(two, stage => Choose(stage, "PointSetSample", 3, "Small")), "its input 2 has no wire");
        Reject(Spawn(two, stage => Choose(stage, "PointSetSample", 2, "Nowhere")), "'Nowhere' is not in the Attribute Graph");
        Reject(Spawn(two, stage => Choose(stage, "PointSetSample", 2, "")), "needs a Point Set");
        // #116 Three curves in one set (a square of 2 m, a circle of radius 2 m, a square of 1 m, in the XY plane).
        var several = LiberaFx.Tests.PointSetGpuTests.Several(curveGraph);
        var numbered = Run(Spawn(several, stage => Numbered(Pick(stage, "curve", 1), .125)), (0, 0));
        Require(numbered.Length == 256 && numbered.All(spark => (spark.Id % 3) switch
        {
            0 => Near(spark, 0, -1, 0, 1e-3),
            1 => Near(spark, Math.Sqrt(2), Math.Sqrt(2), 0, 1e-3),
            _ => Near(spark, 0, -.5, 0, 1e-3)
        }), $"The Particle ID as Curve number deals the particles out to the three curves ({string.Join("; ", numbered.Take(3))}).");
        var around = Run(Spawn(several, stage => Pick(stage, "uniform", 1, 1)), (0, 0));
        Require(around.Length == 256 && around.All(spark => Near(spark, 2 * Math.Cos((spark.Id - 1) * Math.PI / 128), 2 * Math.Sin((spark.Id - 1) * Math.PI / 128), 0, 2e-3)),
            "Uniform spreads the burst on the chosen curve alone.");
        // The Normal looks at the reader (-Z), so the Binormal at the top of the circle leads to its middle.
        var ridden = Run(Update(several, stage => Follow(stage, "loop", .25, 4)), (0, 0), (1, 1));
        Require(ridden.Length == 256 && ridden.All(spark => Near(spark, 0, 1.5, 0, 5e-3)), $"Follow Curve takes the curve with the number: {ridden[0]}.");
        var first = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Spawn(curveGraph, stage => Pick(stage, "curve", 1))));
        Require(first.SequenceEqual(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Spawn(curveGraph, stage => Pick(stage, "curve", 1, 0))))),
            "Curve number 0 is the package without a number.");
        Reject(Spawn(several, stage => Pick(stage, "surface", 1, 2)), "needs a Pick that starts with Curve");

        Spark[] Run(GraphSnapshot graph, params (double Time, double Delta)[] steps)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                foreach (var (time, delta) in steps) Check(advance(host, time, delta));
                var id = system.ToByteArray(true);
                Check(count(host, id, out var alive));
                var sparks = new Spark[alive];
                for (uint index = 0; index < alive; ++index)
                {
                    Check(particle(host, id, index, memory));
                    sparks[index] = new((ulong)Marshal.ReadInt64(memory, 0),
                        CpuParticleSnapshotLayout.Lane(memory, 0),
                        CpuParticleSnapshotLayout.Lane(memory, 1),
                        CpuParticleSnapshotLayout.Lane(memory, 2));
                }
                return sparks;
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
        }
    }

    // A second closed spline, radius 1, as the Point Set "Small"; or the mesh of a sample.
    private static GraphSnapshot WithSmallRing(GraphSnapshot graph, bool mesh = false)
    {
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph!;
        var ring = child.Nodes.Single(node => node.Kind.Value == PointSetTable.ProceduralSplineKind);
        var edge = child.Connections.First(item => item.SourceNodeId == ring.Id);
        var output = child.Nodes.Single(node => node.Id == edge.TargetNodeId);
        var knots = "[" + string.Join(",", Enumerable.Range(0, 8).Select(i =>
            FormattableString.Invariant($"{{\"position\":[{Math.Cos(i * Math.PI / 4):R},0,{Math.Sin(i * Math.PI / 4):R}]}}"))) + "]";
        var small = With(ring with { Id = Guid.NewGuid(), Name = "Small ring" }, ("knots", "string", knots));
        if (mesh) small = LiberaFx.Tests.MeshSurfaceFixture.Create().Nodes.Single(node => node.Kind == GraphLayers.AttributeKind).ChildGraph!.Nodes
            .Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        var second = With(output with { Id = Guid.NewGuid(), Name = "Small" }, ("name", "string", "Small"));
        child = child with { Nodes = [.. child.Nodes, small, second], Connections = [.. child.Connections, edge with { SourceNodeId = small.Id, TargetNodeId = second.Id, SourcePortId = mesh ? GraphNodeDefinition.Find(small.Kind)!.OutputPorts?.FirstOrDefault()?.Id : edge.SourcePortId }] };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    // The Point Set of the stage's sample (or of a Sample Curve in its place) comes from a Select over ID mod 2, through a reroute.
    private static GraphSnapshot Choose(GraphSnapshot stage, string reader, int inputs, string other, string pick = "uniform")
    {
        var read = stage.Nodes.Single(node => node.Kind.Value == "PointSetRead");
        var sample = stage.Nodes.Single(node => node.Kind.Value == "PointSetSample");
        var target = reader == "PointSetSample" ? With(sample, ("domain", "string", pick)) : New(reader, ("u", "float", .25));
        var id = New("CpuParticleId"); var modulo = New("Modulo", ("b", "float", 2d)); var reroute = New("Reroute");
        var ring = New("PointSet", ("pointSet", "string", ParticleSamples.MeshSurfacePointSet)); var small = New("PointSet", ("pointSet", "string", other));
        var select = New("Select", ("inputCount", "int", inputs));
        return stage with
        {
            Nodes = [.. stage.Nodes.Where(node => node.Id != sample.Id), target, .. target.Id == sample.Id ? [] : new[] { sample }, id, modulo, reroute, ring, small, select],
            Connections = [.. stage.Connections.Select(edge => target.Id != sample.Id && edge.SourceNodeId == read.Id && edge.SourcePortId == "Position"
                    ? edge with { SourceNodeId = target.Id, SourcePortId = "position" } : edge),
                new(id.Id, modulo.Id, "a", "value"), new(modulo.Id, select.Id, "index", GraphNodeDefinition.Find(modulo.Kind)!.OutputPorts?.FirstOrDefault()?.Id), new(ring.Id, select.Id, "in0", "value"),
                new(small.Id, reroute.Id, "in", "value"), new(reroute.Id, select.Id, "in1", "out"), new(select.Id, target.Id, "pointSet", "value")]
        };
    }

    /// <summary>The mesh sample with a second shape: every step, a particle's ID chooses the shape it goes to and its element there.</summary>
    public static GraphSnapshot ChosenShapes()
    {
        var graph = LiberaFx.Tests.MeshSurfaceFixture.Create();
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph!;
        var output = child.Nodes.Single(node => node.Kind.Value == "PointSetOutput");
        var edge = child.Connections.Single(item => item.TargetNodeId == output.Id);
        var knots = "[{\"position\":[-2,0,0]},{\"position\":[0,1,1]},{\"position\":[2,0,0]}]";
        var spline = New(PointSetTable.ProceduralSplineKind, ("knots", "string", knots));
        var second = With(output with { Id = Guid.NewGuid(), Name = "Small" }, ("name", "string", "Small"));
        child = child with { Nodes = [.. child.Nodes, spline, second], Connections = [.. child.Connections, edge with { SourceNodeId = spline.Id, SourcePortId = "points", TargetNodeId = second.Id }] };
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
        return Update(graph, stage =>
        {
            var end = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var signal = stage.Connections.Single(item => item.TargetNodeId == end.Id && item.TargetPortId == "signal");
            var (id, half, whole, sample, read, set) = (New("CpuParticleId"), New("Multiply", ("b", "float", .125)), New("Fraction"),
                New("PointSetSample", ("domain", "string", "vertex")), New("PointSetRead"), New("CpuParticleSetPosition"));
            var twice = New("Multiply", ("b", "float", 2d));
            var ring = New("PointSet", ("pointSet", "string", ParticleSamples.MeshSurfacePointSet)); var small = New("PointSet", ("pointSet", "string", "Small"));
            var select = New("Select");
            GraphConnectionSnapshot Wire(GraphNodeSnapshot from, GraphNodeSnapshot to, string port) =>
                new(from.Id, to.Id, port, GraphNodeDefinition.Find(from.Kind)!.OutputPorts?.FirstOrDefault()?.Id);
            return stage with
            {
                Nodes = [.. stage.Nodes, id, half, whole, twice, sample, read, set, ring, small, select],
                Connections = [.. stage.Connections.Where(item => item != signal && !(item.TargetNodeId == end.Id && item.TargetPortId == "position")),
                    Wire(id, half, "a"), Wire(half, whole, "a"), Wire(whole, twice, "a"), Wire(twice, select, "index"), Wire(ring, select, "in0"), Wire(small, select, "in1"),
                    Wire(select, sample, "pointSet"), Wire(id, sample, "index"), Wire(sample, read, "location"),
                    new(read.Id, set.Id, "value", "Position"), signal with { TargetNodeId = set.Id }, new(set.Id, end.Id, "signal", "then")]
            };
        });
    }

    private static bool Near(Spark spark, double x, double y, double z, double tolerance) =>
        Math.Abs(spark.X - x) < tolerance && Math.Abs(spark.Y - y) < tolerance && Math.Abs(spark.Z - z) < tolerance;

    private static GraphSnapshot Spawn(GraphSnapshot graph, Func<GraphSnapshot, GraphSnapshot> map) =>
        MapStages(graph, (name, stage) => name == "CpuParticleSpawn" ? map(stage) : stage);

    private static GraphSnapshot Update(GraphSnapshot graph, Func<GraphSnapshot, GraphSnapshot> map) =>
        MapStages(graph, (name, stage) => name == "CpuParticleUpdate" ? map(stage) : stage);

    private static GraphSnapshot WithRate(GraphSnapshot graph, double rate) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Kind.Value != "CpuParticle" ? node : node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != "rate"),
                new NodeParameterSnapshot("rate", "float", JsonSerializer.SerializeToElement(rate))]
        }).ToArray()
    };

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, params (string Id, string Type, object Value)[] values) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(parameter => values.All(value => value.Id != parameter.Id)),
            .. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]
    };

    private static GraphNodeSnapshot New(string kind, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return With(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory), values);
    }

    private static GraphSnapshot Pick(GraphSnapshot stage, string pick, double duration, double? curve = null) => stage with
    {
        Nodes = stage.Nodes.Select(node => node.Kind.Value != "PointSetSample" ? node
            : curve is { } number ? With(node, ("domain", "string", pick), ("duration", "float", duration), ("curve", "float", number))
            : With(node, ("domain", "string", pick), ("duration", "float", duration))).ToArray()
    };

    // #116: every particle at u of the curve that its ID names.
    private static GraphSnapshot Numbered(GraphSnapshot stage, double u)
    {
        var id = New("CpuParticleId");
        var sample = stage.Nodes.Single(node => node.Kind.Value == "PointSetSample");
        return stage with
        {
            Nodes = [.. stage.Nodes.Select(node => node == sample ? With(node, ("index", "float", u)) : node), id],
            Connections = [.. stage.Connections.Where(edge => edge.TargetNodeId != sample.Id || edge.TargetPortId != "index"), new(id.Id, sample.Id, "curve", "value")]
        };
    }

    // The spawn position becomes TransformPoint(Sample Curve(u = .25).Curve Matrix, (1, 2, 3)), then the emitter's.
    private static GraphSnapshot MatrixPoint(GraphSnapshot stage)
    {
        var read = stage.Nodes.Single(node => node.Kind.Value == "PointSetRead");
        var sample = stage.Nodes.Single(node => node.Kind.Value == "PointSetSample");
        var name = sample.Parameters!.Single(parameter => parameter.Id == "pointSet").Value.GetString()!;
        var curve = New("PointSetCurveSample", ("pointSet", "string", name), ("u", "float", .25));
        var point = New("TransformPoint", ("point", "vector3", new[] { 1d, 2, 3 }));
        var edge = stage.Connections.Single(item => item.SourceNodeId == read.Id && item.SourcePortId == "Position");
        return stage with
        {
            Nodes = [.. stage.Nodes, curve, point],
            Connections = [.. stage.Connections.Where(item => item != edge), new(curve.Id, point.Id, "matrix", "matrix"),
                edge with { SourceNodeId = point.Id, SourcePortId = "value" }]
        };
    }

    // Follow Curve between the Update event and the attributes output, which no longer writes the position.
    private static GraphSnapshot Follow(GraphSnapshot stage, string end, double speed, double curve = 0)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var signal = stage.Connections.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "signal");
        var follow = New("PointSetCurveFollow", ("pointSet", "string", ParticleSamples.MeshSurfacePointSet), ("end", "string", end), ("speed", "float", speed),
            ("radius", "float", .5), ("angularSpeed", "float", 90d), ("curve", "float", curve));
        return stage with
        {
            Nodes = [.. stage.Nodes, follow],
            Connections = [.. stage.Connections.Where(edge => edge != signal && !(edge.TargetNodeId == output.Id && edge.TargetPortId == "position")),
                signal with { TargetNodeId = follow.Id }, new(follow.Id, output.Id, "signal", "then")]
        };
    }
}
