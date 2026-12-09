using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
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
        var swept = Run(Spawn(WithRate(curveGraph, 20), stage => Pick(stage, "sweep", 2)), (0, 0), (1, 1));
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

        Spark[] Run(GraphSnapshot graph, params (double Time, double Delta)[] steps)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(80);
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
                        BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, 8)),
                        BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, 16)),
                        BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, 24)));
                }
                return sparks;
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
        }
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

    private static GraphSnapshot Pick(GraphSnapshot stage, string pick, double duration) => stage with
    {
        Nodes = stage.Nodes.Select(node => node.Kind.Value != "PointSetSample" ? node
            : With(node, ("domain", "string", pick), ("duration", "float", duration))).ToArray()
    };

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
    private static GraphSnapshot Follow(GraphSnapshot stage, string end, double speed)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var signal = stage.Connections.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "signal");
        var follow = New("PointSetCurveFollow", ("pointSet", "string", ParticleSamples.MeshSurfacePointSet), ("end", "string", end), ("speed", "float", speed),
            ("radius", "float", .5), ("angularSpeed", "float", 90d));
        return stage with
        {
            Nodes = [.. stage.Nodes, follow],
            Connections = [.. stage.Connections.Where(edge => edge != signal && !(edge.TargetNodeId == output.Id && edge.TargetPortId == "position")),
                signal with { TargetNodeId = follow.Id }, new(follow.Id, output.Id, "signal", "then")]
        };
    }
}
