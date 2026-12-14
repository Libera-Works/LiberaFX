using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

// #105 curve samples (docs/site/point-sets.md, Use a curve): a Procedural Spline "Loop" in the Attribute Graph and
//   CpuCurveSweep: sparks emitted from a point that runs round the loop in 2 s (Point Set Sample, Curve sweep);
//   CpuCurveRibbon: 96 particles spread evenly along the loop (Curve uniform), joined by a Chain and drawn as a closed
//   ribbon (the renderer's Loop, #186);
//   CpuCurveOrbit: the same particles circle the loop as they ride it (Follow Curve), so the ribbon is a turning spiral.
public static partial class ParticleSamples
{
    public const string CurvePointSet = "Loop";
    private const string CurveTopology = "Rail";

    private static GraphSnapshot Curve(string name)
    {
        var root = new Builder();
        Guid particle;
        if (name == "CpuCurveSweep")
        {
            particle = root.System(false, 0, 150, 1.4, [1, .7, .3, 1], pointSet: CurvePointSet, pointSetDomain: "sweep",
                pointSetDuration: 2, name: "Sweep sparks", size: .1).Node;
            root.Comment("CpuCurveSweep · Attribute Graph (Procedural Spline) → CPU particles\n" +
                "The Attribute Graph names a closed Catmull-Rom curve as the Point Set Loop. Point Set Sample picks Curve sweep (over time) with 2 seconds, so the sparks are born where a point running round the loop is, and fly out along the curve's Normal. Double-click the Point Set Output to edit the knots.\n" +
                "Attribute Graph の閉じた Catmull-Rom 曲線を Point Set「Loop」にします。Point Set Sample は「曲線スイープ（時間で進む）」で 2 秒。曲線を回る点の位置で火花が生まれ、曲線の法線の向きに飛びます。Point Set Output をダブルクリックすると knot を編集できます。");
        }
        else
        {
            var orbit = name == "CpuCurveOrbit";
            particle = CurveRibbonSystem(root, orbit);
            root.Comment(orbit
                ? "CpuCurveOrbit · Procedural Spline → Follow Curve → Ribbon\n" +
                  "96 particles are born evenly along the Point Set Loop (Curve uniform) and keep their Location. In Update, Follow Curve moves each one along the loop from its own u (Speed 0.05) while it circles the curve (Radius 0.35, 240 degrees a second). The Topology graph joins the particles in birth order (Chain ◆ Rail) and the CPU Ribbon Renderer draws it with Loop on: a closed spiral turning round the loop.\n" +
                  "96 個のパーティクルが Point Set「Loop」に等間隔に生まれ（曲線に等間隔）、Location を覚えます。Update の Follow Curve が、それぞれの u から曲線に沿って進めながら（速さ 0.05）、曲線のまわりを回します（半径 0.35、毎秒 240 度）。Topology グラフが生まれた順につなぎ（Chain ◆ Rail）、CPU Ribbon Renderer がループをオンにして描きます。曲線のまわりを回る、閉じたらせんになります。"
                : "CpuCurveRibbon · Procedural Spline → Ribbon\n" +
                  "96 particles are born evenly along the Point Set Loop (Point Set Sample: Curve uniform) and stay there. The Topology graph joins them in birth order (Chain ◆ Rail) and the CPU Ribbon Renderer draws the curve as a ribbon; its Loop setting joins the last particle back to the first, so the ring has no gap. Edit the knots (double-click the Point Set Output) and the ribbon follows.\n" +
                  "96 個のパーティクルが Point Set「Loop」に等間隔に生まれ（Point Set Sample：曲線に等間隔）、そこにとどまります。Topology グラフが生まれた順につなぎ（Chain ◆ Rail）、CPU Ribbon Renderer が曲線をリボンとして描きます。「ループ」設定で最後のパーティクルを最初につなぐので、輪にすき間ができません。knot を編集すると（Point Set Output をダブルクリック）リボンも追従します。");
        }
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", CurveAttributes());
        var graph = root.Graph;
        return name == "CpuCurveSweep" ? graph : WithChainRibbon(graph, particle, CurveTopology, .06);
    }

    // A closed Catmull-Rom loop, radius 2 in the XZ plane, rising and falling twice.
    private static GraphSnapshot CurveAttributes()
    {
        var knots = "[" + string.Join(",", Enumerable.Range(0, 8).Select(index =>
        {
            var angle = index * Math.PI / 4;
            return string.Format(CultureInfo.InvariantCulture, "{{\"position\":[{0:0.###},{1:0.###},{2:0.###}]}}",
                2 * Math.Cos(angle), 1 + .5 * Math.Sin(2 * angle), 2 * Math.Sin(angle));
        })) + "]";
        var attributes = new Builder();
        var spline = attributes.Add(PointSetTable.ProceduralSplineKind, "Loop curve", ("curveType", "string", "catmullRom"),
            ("closed", "bool", true), ("knots", "string", knots));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", CurvePointSet));
        attributes.Wire(spline, output, "model", "points");
        return attributes.Graph;
    }

    // 96 particles on the loop (Curve uniform), each keeping its Location; orbit adds Follow Curve in Update.
    private static Guid CurveRibbonSystem(Builder root, bool orbit)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var sample = spawn.Add("PointSetSample", "Spread along the loop", ("pointSet", "string", CurvePointSet), ("domain", "string", "uniform"));
        var read = spawn.Add("PointSetRead", "Curve attributes");
        spawn.Wire(sample, read, "location", "location");
        var emitterIn = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        var place = spawn.Add("TransformPoint", "Move with the emitter");
        spawn.Wire(read, place, "point", "Position");
        spawn.Wire(emitterIn, place, "matrix", "matrix");
        spawn.Wire(place, spawnOut, "position", "value");
        spawn.Wire(sample, spawnOut, "location", "location");
        var life = spawn.Add("Float", "Long life", ("value", "float", 1000d));
        spawn.Wire(life, spawnOut, "life");
        var size = spawn.Add("FloatX2", "Ribbon width", ("value", "vector2", new double[] { .06, .06 }));
        spawn.Wire(size, spawnOut, "size");
        var tint = spawn.Add("Color", "Ribbon tint", ("value", "color", orbit ? new double[] { .4, .8, 1, 1 } : new double[] { 1, .8, .35, 1 }));
        spawn.Wire(tint, spawnOut, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        if (orbit)
        {
            var attributes = update.Add("CpuParticleAttributesInput", "Particle attributes");
            var follow = update.Add("PointSetCurveFollow", "Ride and circle the loop", ("pointSet", "string", CurvePointSet), ("end", "string", "loop"),
                ("start", "float", 0d), ("speed", "float", .05), ("radius", "float", .35), ("angularSpeed", "float", 240d), ("phase", "float", 0d));
            update.Wire(tick, follow, "signal", "then");
            update.Wire(attributes, follow, "location", "location");
            update.Wire(attributes, follow, "age", "age");
            update.Wire(follow, updateOut, "signal", "then");
        }
        else update.Wire(tick, updateOut, "signal", "then");

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        return root.AddChild("CpuParticle", orbit ? "Orbit ribbon" : "Loop ribbon", particle.Graph,
            ("capacity", "int", 256), ("burst", "int", 96), ("rate", "float", 0d));
    }

    // The particle's Topology Graph joins its particles in birth order (Chain, named `topology`), and a CPU Ribbon
    // Renderer in its Flow draws it.
    private static GraphSnapshot WithChainRibbon(GraphSnapshot graph, Guid particleId, string topology, double width)
    {
        var particle = graph.Nodes.Single(node => node.Id == particleId);
        var withTopology = GraphLayers.EnsureParticleTopology(particle, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new Builder();
        var trail = rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order");
        var output = rules.Add(TopologyLayer.OutputKind.Value, "Topology Output", (TopologyLayer.OutputParameter, "string", topology));
        rules.Wire(trail, output, TopologyLayer.DrawPort);
        var ruleGraph = rules.Graph;
        var topologyGraph = new GraphSnapshot([source, .. ruleGraph.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [new(source.Id, trail, TopologyLayer.DrawPort), .. ruleGraph.Connections]);
        var flow = new Builder();
        // #186: the curve is closed, so the renderer's Loop joins the last particle to the first (no gap in the ring).
        flow.Add(RibbonRendererSchema.CpuKindName, "CPU Ribbon Renderer", (TopologyLayer.DrawParameter, "string", topology),
            ("width", "float", width), ("loop", "bool", true));
        var ribbon = flow.Graph.Nodes.Single() with { X = 720, Y = 600 };
        var child = withTopology.ChildGraph!;
        var updated = withTopology with
        {
            ChildGraph = Builder.WithRendererInputs(child with
            {
                Nodes = [.. child.Nodes.Select(node => node.Id == container.Id ? container with { ChildGraph = topologyGraph } : node), ribbon]
            })
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == particleId ? updated : node).ToArray() };
    }
}
