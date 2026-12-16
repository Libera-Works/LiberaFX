using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

// #193 DirectRubberBand (docs/site/constraints.md): the Constraint domain on a Point Set, no particles. A Disk's rim
// (Sort Points: one strip a ring) is joined into the closed ring ◆ Band by Point Order. Constrain Points on the Point Set
// "Band" takes ◆ Band as its links, so the ring hangs like a rubber band from its two pinned ends (Point Attributes:
// InvMass 0 at |x| > 0.95 and at the Disk's centre) and stretches under gravity. A Direct Ribbon draws ◆ Band, which
// joins the constrained points every frame.
public static partial class ParticleSamples
{
    public const string RubberBandName = "DirectRubberBand";
    public const string RubberBandSet = "Band";
    public const string RubberBandTopology = "Band";

    private static GraphSnapshot RubberBand()
    {
        var root = new Builder();
        root.DirectRibbon("Rubber band", (TopologyLayer.DrawParameter, "string", RubberBandTopology),
            ("width", "float", .04d), ("tint", "vector4", new[] { 1.6, .55, .25, 1 }));
        root.Comment("DirectRubberBand · Attribute Graph → Topology → Constrain Points → Direct Ribbon, no particles\n" +
            "The Attribute Graph makes a procedural Disk the Point Set Band: Sort Points orders the rim by angle (one strip a ring), Point Attributes pins the two ends and the centre (InvMass 0 where |x| > 0.95, and at the centre), and Constrain Points makes the Constraint own the points. The Topology graph's Point Order joins Band into the closed ring ◆ Band; Constrain Points takes ◆ Band as its Stretch links (read from the previous frame), so the ring sags under gravity like a rubber band hung from two pins and stretches by its Compliance. The Direct Ribbon draws ◆ Band, built from the constrained points.\n" +
            "Attribute Graph で Procedural Disk を Point Set「Band」にします。Sort Points が縁を角度順に並べ（輪ごとに 1 ストリップ）、Point Attributes が両端と中心を固定し（|x| > 0.95 と中心で InvMass 0）、Constrain Points で点の位置を Constraint が持ちます。Topology グラフの Point Order が Band を閉じた輪 ◆ Band にし、Constrain Points はそれを Stretch links に使う（前のフレームのつながり）ので、輪は 2 点で吊ったゴムひものように重力でたわみ、Compliance だけ伸びます。Direct Ribbon は制約後の点から作った ◆ Band を描きます。");
        var attributes = new Builder();
        var disk = attributes.Add("ProceduralModel", "Disk", ("proceduralState", "proceduralState",
            ProceduralResourceSchema.Encode(new ProceduralRecipe { Shape = 6, Size = [2, 1, 2], SegmentsU = 64, SegmentsV = 1 })));
        var sort = attributes.Add(PointSetTable.SortKind, "Around Y, a strip a ring", ("sortBy", "string", "angle"), ("axis", "string", "y"),
            ("strips", "string", "attribute"), ("stripAttribute", "string", "UV0"), ("stripLane", "string", "y"), ("stripStep", "float", .5d));
        var pins = attributes.AddChild(PointSetTable.AttributesKind, "Pin the ends and the centre", PinGraph());
        var constrain = attributes.Add(PointSetConstraintCompilation.Kind, "Rubber band", ("stretchTopology", "string", RubberBandTopology),
            ("gravity", "vector3", new[] { 0, -9.81, 0d }), ("iterations", "int", 32), ("substeps", "int", 4),
            ("compliance", "float", .0001), ("damping", "float", .05));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", RubberBandSet));
        attributes.Wire(disk, sort, "value", "value");
        attributes.Wire(sort, pins, "value", "points");
        attributes.Wire(pins, constrain, "value", "points");
        attributes.Wire(constrain, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new Builder();
        var source = topology.Add("TopologySource", RubberBandSet, (TopologyLayer.SourceParameter, "string", RubberBandSet));
        var rule = topology.Add(TopologyLayer.PointOrderKind.Value, "In the set's order, closed", ("closed", "bool", true));
        var band = topology.Add("TopologyOutput", RubberBandTopology, (TopologyLayer.OutputParameter, "string", RubberBandTopology));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, band, TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }

    // InvMass = saturate((0.95 − |x|) × 1000) × saturate((|x| + |z| − 0.5) × 1000): 0 at both ends and at the centre.
    private static GraphSnapshot PinGraph()
    {
        var owner = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.AttributesKind))!;
        var graph = new Builder();
        var point = graph.Add(PointAttributeCompilation.PointKind, "This point");
        var lanes = graph.Add("BreakVector3", "Position lanes");
        graph.Wire(point, lanes, "a", "position");
        var x = graph.Add("Abs", "|x|");
        graph.Wire(lanes, x, "a", "x");
        var z = graph.Add("Abs", "|z|");
        graph.Wire(lanes, z, "a", "z");
        var inside = graph.Add("Subtract", "0.95 − |x|", ("a", "float", .95));
        graph.Wire(x, inside, "b", "value");
        var insideSharp = graph.Add("Multiply", "× 1000 (ends)", ("b", "float", 1000d));
        graph.Wire(inside, insideSharp, "a");
        var ends = graph.Add("Saturate", "Free inside the ends");
        graph.Wire(insideSharp, ends, "a");
        var reach = graph.Add("Add", "|x| + |z|");
        graph.Wire(x, reach, "a", "value");
        graph.Wire(z, reach, "b", "value");
        var rim = graph.Add("Subtract", "− 0.5", ("b", "float", .5));
        graph.Wire(reach, rim, "a");
        var rimSharp = graph.Add("Multiply", "× 1000 (centre)", ("b", "float", 1000d));
        graph.Wire(rim, rimSharp, "a");
        var notCentre = graph.Add("Saturate", "Free on the rim");
        graph.Wire(rimSharp, notCentre, "a");
        var mass = graph.Add("Multiply", "InvMass");
        graph.Wire(ends, mass, "a", "value");
        graph.Wire(notCentre, mass, "b", "value");
        var output = graph.Add(RenderGraphSchema.OutputKind, "Render Output", (RenderGraphSchema.RendererTypeParameter, "string", owner.TypeId.ToString("D")),
            (PointAttributeColumns.Parameter, "string", "InvMass:Float"));
        graph.Wire(mass, output, PointAttributeColumns.PinPrefix + "InvMass");
        return graph.Graph;
    }
}
