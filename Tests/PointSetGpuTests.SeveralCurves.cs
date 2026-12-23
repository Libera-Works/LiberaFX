using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// #116 Several curves in one Point Set: a set of three gives what three sets of one give, on the CPU and the GPU.
internal static partial class PointSetGpuTests
{
    // One "letter" of three closed curves in the XY plane around the origin, 2048 units a metre: a square of 2 m, a circle of
    // radius 2 m that begins at +X, and a square of 1 m.
    private static readonly TextCurves.Knot[][] Three =
    [
        [new(-2048, -2048), new(2048, -2048), new(2048, 2048), new(-2048, 2048)],
        [.. Enumerable.Range(0, 8).Select(i =>
        {
            var (sin, cos) = Math.SinCos(i * Math.PI / 4);
            const double Handle = 1086.33; // 4/3 tan(pi / 16) of the radius
            int Whole(double value) => (int)Math.Round(value);
            return new TextCurves.Knot(Whole(4096 * cos), Whole(4096 * sin), Whole(Handle * sin), Whole(-Handle * cos), Whole(-Handle * sin), Whole(Handle * cos));
        })],
        [new(-1024, -1024), new(1024, -1024), new(1024, 1024), new(-1024, 1024)]
    ];

    /// <summary>The circle of gpu-point-set-curve.lfxp, stood up and laid down again. Number 4 is the second of three curves.</summary>
    public const string SeveralSpawn = """
        let where = pointSetSample("Sphere:uniform", 0, 4);
        let tangent = pointSetRead("Tangent", where);
        let at = pointSetRead("Position", where);
        @Position = float3(at.x, at.z, at.y);
        @Velocity = float3(0, 0, 0);
        @Lifetime = 100;
        @Size = float2(1, 1);
        @Color = float4(tangent.x, tangent.y, pointSetRead("UV0", where).x, pointSetRead("UV1", where).x * 12.5118885 / 12.5663706);
        """;

    /// <summary>The Attribute Graph's shape replaced by a Text that gives <see cref="Three"/>.</summary>
    public static GraphSnapshot Several(GraphSnapshot graph)
    {
        var letters = new TextCurves("O", "", "", 700) { CapHeight = 0, Letters = [new("O", TextLetterState.Drawn, 0, Three)], Lines = [[0]] };
        return Source(graph, TextPointSource.TextKind, ("text", "string", "O"), ("curves", NodeParameter.BakedDataType, Convert.ToBase64String(letters.Encode())),
            ("size", "float", 2), ("points", "string", "curves"));
    }

    private static GraphSnapshot Source(GraphSnapshot graph, string kind, params (string Id, string Type, object Value)[] values)
    {
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph!;
        var output = child.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var old = child.Connections.Single(edge => edge.TargetNodeId == output.Id).SourceNodeId;
        var definition = GraphNodeDefinition.Find(new(kind))!;
        var source = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Curves", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
        child = child with
        {
            Nodes = [.. child.Nodes.Where(node => node.Id != old), source],
            Connections = [.. child.Connections.Select(edge => edge.SourceNodeId == old ? edge with { SourceNodeId = source.Id, SourcePortId = "points" } : edge)]
        };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node)] };
    }

    private static void SeveralCurves(Func<GraphSnapshot, uint[]> pack)
    {
        var words = pack(Several(Graph()));
        var header = words[26] + 1;
        Require(words[header] == 16 && words[header + 1] == 16 && (words[header + 11] & 9) == 9 && (words[header + 21] & 512) != 0, "Three closed curves pack 16 knots, 16 segments and their table.");
        var together = new Reference(words);
        var knot = 0u;
        for (var number = 0; number < Three.Length; number++)
        {
            var curve = TextCurves.Curve(Three[number], 2);
            for (var up = 11; up < curve.Knots.Length; up += ProceduralCurve.KnotFloats) curve.Knots[up] = -1;
            var alone = new Reference(pack(Source(Graph(), PointSetTable.ProceduralSplineKind, ("curveType", "string", "bezier"), ("closed", "bool", true),
                ("knots", "string", ProceduralSplineKnots.Write(curve.Knots)))));
            foreach (var u in new[] { 0f, .1f, .25f, .37f, .5f, .8f, .99f, 1.3f, -.2f })
                foreach (var column in new uint[] { 0, 1, 2, 3, 4, 6, 7 })
                    foreach (var name in new[] { number, number + 3, number - 6, number + .5f })
                    {
                        var (a, b) = (together.Read(together.CurveLocation(0, u, name), column), alone.Read(alone.CurveLocation(0, u), column));
                        Require(a.Zip(b).All(pair => Math.Abs(pair.First - pair.Second) < 2e-4), $"Curve {name} at u {u}, column {column}: {string.Join(", ", a)}, alone {string.Join(", ", b)}.");
                    }
            for (var i = 0u; i < curve.KnotCount; i++, knot++)
                foreach (var column in new uint[] { 0, 1, 2, 3, 4, 6, 7 })
                    Require(together.Read([0, knot, 0, 0], column).Zip(alone.Read([0, i, 0, 0], column)).All(pair => Math.Abs(pair.First - pair.Second) < 2e-4), $"Knot {i} of curve {number}, column {column}.");
            for (var spawn = 0u; spawn < 8; spawn++)
                Require(Math.Abs(together.Read(together.CurvePick(0, 4, 0, 0, 0, spawn, 8, number), 3)[0] - spawn / 8f) < 1e-4, $"Uniform spreads the particles on curve {number}.");
        }
        // A random pick by length reaches all of them: 8, 4 pi and 4 m.
        var hits = new int[3];
        for (var particle = 0u; particle < 4000; particle++)
        {
            var at = (uint)together.Sample(0, 1, -1, particle * 2654435761u, 0)[1];
            hits[at < 4 ? 0 : at < 12 ? 1 : 2]++;
        }
        var whole = 12 + 4 * Math.PI;
        Require(Math.Abs(hits[0] / 4000d - 8 / whole) < .03 && Math.Abs(hits[2] / 4000d - 4 / whole) < .03, $"Each curve gets its part of the particles ({string.Join(", ", hits)}).");
        // A curve without knots, as a game or a sorted set may have one, reads zeros.
        var table = words[26] + words[header + 23] + 2 + words[header] * 5;
        var holed = (uint[])words.Clone();
        Array.Copy(holed, table + 1 + 8, holed, table + 1 + 4, 2);
        var empty = new Reference(holed);
        Require(empty.Read(empty.CurveLocation(0, .3f, 1), 0).All(value => value == 0) && empty.Read(empty.CurveLocation(0, .3f, 2), 0).SequenceEqual(together.Read(together.CurveLocation(0, .3f, 2), 0)),
            "An empty curve reads zeros, and the ones behind it stay.");

        // The number is a second input of the curve picks.
        const string Numbered = "let a = pointSetSample(\"Sphere:curve\", 0.5, floor(particleId)); @Position = pointSetRead(\"Position\", a);";
        var kernel = GpuDsl.Compile(Numbered, "spawn", KernelStage.Spawn);
        Require(kernel.Nodes.Single(node => node.Op == GpuOp.PointSetSample).Inputs.Count == 2, "pointSetSample takes the number of the curve.");
        Expect(() => GpuDsl.Compile("let a = pointSetSample(\"Sphere:surface\", -1, 1); @Position = pointSetRead(\"Position\", a);", "spawn", KernelStage.Spawn), "second input");
    }
}
