using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #192 DirectVine (docs/site/procedural-resources.md): a Sweep along the Point Set Path, a Procedural Spline of the Attribute
// Graph, and a Leaf on each knot of the same Point Set. The Sweep's End is a pin of the model. No particles.
public static partial class ParticleSamples
{
    public const string VineName = "DirectVine";
    private const string VinePointSet = "Path";

    private static GraphSnapshot Vine()
    {
        var root = new Builder();
        var model = root.AddChild("ProceduralModel", "Vine", VineGeometry(out var sweep, out var leafSize));
        var age = root.Add("InstanceAge", "Seconds since the start");
        var grow = root.Add("Mad", "Grow along the path", ("b", "float", .4), ("c", "float", .05));
        root.Wire(age, grow, "a", "value");
        var whole = root.Add("Min", "Not longer than the path", ("b", "float", 1d));
        root.Wire(grow, whole, "a", "value");
        root.Wire(whole, model, ProceduralResourceSchema.ScalarPort(sweep, 3), "value");
        var unfold = AgeCurve(root, age, "Leaves unfold", (0, .001), (2.4, .001), (2.9, .75), (3.2, 1.08), (3.5, 1));
        foreach (var axis in Enumerable.Range(6, 3)) root.Wire(unfold, model, ProceduralResourceSchema.ScalarPort(leafSize, axis));
        var material = root.AddProcedural("ProceduralMaterial", "Green", ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "opaque", Emission = 1,
            Operations = [Pixel(4, 0, 0, [0, 1, 0]), Pixel(27, 1, 0, [.1f, .3f, .12f, 1, .55f, .9f, .35f, 1, 0, 1])], OutputRegister = 2
        });
        var draw = root.AddChild(DirectDrawSchema.KindName, "Vine draw", DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(model, draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        var attributes = new Builder();
        var spline = attributes.Add(PointSetTable.ProceduralSplineKind, "Path of the vine", ("curveType", "string", "catmullRom"), ("knots", "string",
            """[{"position":[0.36,0.02,0]},{"position":[0.18,0.3,0.288]},{"position":[-0.14,0.58,0.288]},{"position":[-0.298,0.86,0.031]},{"position":[-0.172,1.14,-0.221]},{"position":[0.089,1.42,-0.244]},{"position":[0.235,1.7,-0.05]},{"position":[0.153,1.98,0.158]},{"position":[-0.048,2.26,0.194]},{"position":[-0.171,2.54,0.056]}]"""));
        attributes.Wire(spline, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", VinePointSet)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        root.Comment("DirectVine · a section swept along a spline (#192)\n" +
            "The Attribute Graph has a Procedural Spline with the name Path. In the Procedural Model \"Vine\" a Sweep moves a round section along it, thick at the start and thin at the end, and Solidify gives the flat leaf a thickness, and Copy to Points puts one on each knot of the same Point Set. Move a knot (double-click the Point Set Output) and the vine follows. End is exposed as a pin, so Instance Age lets the vine grow. The scale of the leaf is a pin too: the leaves unfold when the stem has arrived.\n" +
            "Attribute Graph に「Path」という名前の Procedural Spline があります。Procedural Model「Vine」では、スイープが丸い断面をその線に沿って動かします。始まりは太く、終わりは細くなります。平らな葉には「厚みをつける」で厚みを付け、点にコピーが、同じ Point Set の knot ごとに葉を 1 枚置きます。knot を動かすと（Point Set Output をダブルクリック）、つるも変わります。「終わり」をピンに出しているので、Instance Age でつるが伸びます。葉の大きさもピンです。茎が伸びきると葉が開きます。");
        return root.Graph;
    }

    private static GraphSnapshot VineGeometry(out Guid sweep, out Guid leafSize)
    {
        var graph = new Builder();
        sweep = graph.Add(ProceduralGeometryGraph.SweepKind, "Stem", ("path", "string", ProceduralGeometryGraph.FromPointSet), (ProceduralGeometryGraph.PointSet, "string", VinePointSet),
            ("segments", "int", 96), ("sides", "int", 10), ("radius", "float", .06), ("capped", "bool", true),
            ("radiusCurve", "curve", new object[] { new { time = 0, value = 1 }, new { time = 1, value = .25 } }), (ProceduralGraph.ExposedParameter, "string", "end"));
        var leaf = graph.Add("GeometryShape", "Leaf", ("shape", "string", "Leaf"), ("segmentsU", "int", 6), ("segmentsV", "int", 2),
            ("size", "vector3", new[] { .26, .42, .2 }), ("pivotMode", "string", "Base"));
        var copies = graph.Add(ProceduralGeometryGraph.CopyKind, "A leaf on each knot", (ProceduralGeometryGraph.PointsFrom, "string", ProceduralGeometryGraph.FromPointSet),
            (ProceduralGeometryGraph.PointSet, "string", VinePointSet), ("scaleFrom", "float", .8), ("scaleTo", "float", 1.2), ("rotationFrom", "vector3", new[] { 50d, 0, 0 }),
            ("rotationTo", "vector3", new[] { 75d, 360, 0 }), ("seed", "int", 3));
        // Its scale is a pin: the leaves unfold when the stem has arrived.
        leafSize = graph.Add("GeometryTransform", "Unfold", (ProceduralGraph.ExposedParameter, "string", "scaleX,scaleY,scaleZ"));
        var thick = graph.Add("GeometrySolidify", "Thickness of the leaf", ("thickness", "float", .015));
        graph.Wire(leaf, thick, "geometry", "value");
        graph.Wire(thick, leafSize, "geometry", "value");
        graph.Wire(leafSize, copies, "geometry", "value");
        var merge = graph.Add(ProceduralGeometryGraph.MergeKind, "Stem and leaves");
        graph.Wire(sweep, merge, "geometry1", "value");
        graph.Wire(copies, merge, "geometry2", "value");
        graph.Wire(merge, graph.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
        (double X, double Y)[] places = [(0, 0), (0, 420), (1120, 420), (1480, 0), (1840, 0), (760, 420), (400, 420)];
        var made = graph.Graph;
        return made with { Nodes = [.. made.Nodes.Select((node, index) => node with { X = places[index].X, Y = places[index].Y })] };
    }
}
