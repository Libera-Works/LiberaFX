using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

// #183 Point Set → Point Order → Direct Ribbon, with no particle system: a disk's rim (Attribute Graph: Sort Points
// by the angle around Y, one strip a ring by UV0.y) joined into the ring ◆ Rim, drawn by four Direct Ribbons that
// each place, size and spin it with their own Draw Matrix. The topology is built once; only the matrices change.
public static partial class ParticleSamples
{
    public const string PointSetRingsName = "DirectPointSetRings";
    public const string PointSetRingsSet = "Disk";
    public const string PointSetRingsTopology = "Rim";

    private static GraphSnapshot PointSetRings()
    {
        var root = new Builder();
        // Radius (the Disk's 1 m radius scaled), height, turn speed (degrees a second), tilt about X and colour.
        var rings = new (double Radius, double Height, double Speed, double Tilt, double[] Color)[]
        {
            (.6, 0, 40, 0, [1.6, .7, .25, 1]),
            (1, .2, -60, 12, [1.2, 1.4, .4, 1]),
            (1.4, .4, 25, -8, [.4, 1.3, 1.6, 1]),
            (1.8, .6, -90, 18, [1, .5, 1.8, 1])
        };
        for (var index = 0; index < rings.Length; index++)
        {
            var (radius, height, speed, tilt, color) = rings[index];
            var name = $"Ring {index + 1}";
            var draw = root.DirectRibbon(name, (TopologyLayer.DrawParameter, "string", PointSetRingsTopology),
                ("width", "float", .05d), ("tint", "vector4", color));
            var age = root.Add("EffectAge", name + " age");
            var degrees = root.Add("Multiply", name + " degrees", ("b", "float", speed));
            root.Wire(age, degrees, "a", "value");
            var spin = root.Add("ScalarToVector3", name + " angle ×3");
            root.Wire(degrees, spin, "a");
            var axis = root.Add("MultiplyVector3", name + " spin axis", ("b", "vector3", new[] { 0, 1, 0d }));
            root.Wire(spin, axis, "a");
            var turn = root.Add("Transform", name + " turn");
            root.Wire(axis, turn, "rotation");
            var place = root.Add("Transform", name + " placement", ("position", "vector3", new[] { 0, height, 0 }),
                ("rotation", "vector3", new[] { tilt, 0, 0 }), ("scale", "vector3", new[] { radius, radius, radius }));
            root.Wire(place, turn, "parent", "value");
            root.Wire(turn, draw, "drawMatrix", "value");
        }
        root.Comment("DirectPointSetRings · Attribute Graph → Topology → Direct Ribbon, no particles\n" +
            "The Attribute Graph makes a procedural Disk the Point Set Disk; Sort Points orders its points by the angle around Y and splits them into one strip a ring (UV0.y). The Topology graph's Point Order joins each strip in that order into the ring ◆ Rim (the Disk's centre collapses to one point and draws nothing). Four Direct Draws each draw Rim with a Direct Ribbon Renderer, sized, tilted and turned by their own Draw Matrix. The ring is built once; every frame only the matrices move it.\n" +
            "Attribute Graph で Procedural Disk を Point Set「Disk」にします。Sort Points が点を Y 軸まわりの角度で並べ、輪ごと（UV0.y）にストリップを分けます。Topology グラフの Point Order が各ストリップを順につないでリング ◆ Rim にします（Disk の中心は 1 点にまとまり、何も描きません）。4 つの Direct Draw がそれぞれ Direct Ribbon Renderer で Rim を描き、自分の Draw Matrix で大きさ・傾き・回転を変えます。リングは一度だけ作られ、毎フレーム動くのは行列だけです。");
        var attributes = new Builder();
        var disk = attributes.Add("ProceduralModel", "Disk", ("proceduralState", "proceduralState",
            ProceduralResourceSchema.Encode(new ProceduralRecipe { Shape = 6, Size = [2, 1, 2], SegmentsU = 96, SegmentsV = 1 })));
        var sort = attributes.Add(PointSetTable.SortKind, "Around Y, a strip a ring", ("sortBy", "string", "angle"), ("axis", "string", "y"),
            ("strips", "string", "attribute"), ("stripAttribute", "string", "UV0"), ("stripLane", "string", "y"), ("stripStep", "float", .5d));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", PointSetRingsSet));
        attributes.Wire(disk, sort, "value", "value");
        attributes.Wire(sort, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new Builder();
        var source = topology.Add("TopologySource", PointSetRingsSet, (TopologyLayer.SourceParameter, "string", PointSetRingsSet));
        var rule = topology.Add(TopologyLayer.PointOrderKind.Value, "In the set's order, closed", ("closed", "bool", true));
        var rim = topology.Add("TopologyOutput", PointSetRingsTopology, (TopologyLayer.OutputParameter, "string", PointSetRingsTopology));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, rim, TopologyLayer.DrawPort);
        // The rings turn until the game stops the effect: an effect with only Direct Draws at its root never idles (#194).
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }
}
