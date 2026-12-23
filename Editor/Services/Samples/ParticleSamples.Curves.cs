using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #105 curve sample (docs/site/point-sets.md, Use a curve): CpuCurveSweep, a Procedural Spline "Loop" in the Attribute Graph
// and sparks emitted from a point that runs round the loop in 2 s (Point Set Sample, Curve sweep). Here too: the parts of the
// samples that draw such a loop as a ribbon (CpuRibbonFaceCamera) or ride it (CpuGlowTrails).
public static partial class ParticleSamples
{
    public const string CurvePointSet = "Loop";
    private const string CurveTopology = "Rail";

    private static GraphSnapshot CurveSweep()
    {
        var root = new Builder();
        root.System(false, 0, 150, 1.4, [1, .7, .3, 1], pointSet: CurvePointSet, pointSetDomain: "sweep",
            pointSetDuration: 2, name: "Sweep sparks", size: .1);
        root.Comment("CpuCurveSweep · Attribute Graph (Procedural Spline) → CPU particles\n" +
            "The Attribute Graph names a closed Catmull-Rom curve as the Point Set Loop. Point Set Sample picks Curve sweep (over time) with 2 seconds, so the sparks are born where a point running round the loop is, and fly out along the curve's Normal. Double-click the Point Set Output to edit the knots.\n" +
            "Attribute Graph の閉じた Catmull-Rom 曲線を Point Set「Loop」にします。Point Set Sample は「曲線スイープ（時間で進む）」で 2 秒。曲線を回る点の位置で火花が生まれ、曲線の法線の向きに飛びます。Point Set Output をダブルクリックすると knot を編集できます。");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", CurveAttributes());
        return root.Graph;
    }

    // A closed Catmull-Rom loop in the XZ plane, rising and falling twice.
    internal static GraphSnapshot CurveAttributes(double radius = 2, double rise = .5)
    {
        var knots = "[" + string.Join(",", Enumerable.Range(0, 8).Select(index =>
        {
            var angle = index * Math.PI / 4;
            return string.Format(CultureInfo.InvariantCulture, "{{\"position\":[{0:0.###},{1:0.###},{2:0.###}]}}",
                radius * Math.Cos(angle), 1 + rise * Math.Sin(2 * angle), radius * Math.Sin(angle));
        })) + "]";
        var attributes = new Builder();
        var spline = attributes.Add(PointSetTable.ProceduralSplineKind, "Loop curve", ("curveType", "string", "catmullRom"),
            ("closed", "bool", true), ("knots", "string", knots));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", CurvePointSet));
        attributes.Wire(spline, output, "model", "points");
        return attributes.Graph;
    }

    // 96 particles on the loop (Curve uniform), each keeping its Location; they stay where they are born.
    internal static Guid CurveRibbonSystem(Builder root, double width)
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
        var size = spawn.Add("FloatX2", "Ribbon width", ("value", "vector2", new[] { width, width }));
        spawn.Wire(size, spawnOut, "size");
        var tint = spawn.Add("Color", "Ribbon tint", ("value", "color", new double[] { 1, .8, .35, 1 }));
        spawn.Wire(tint, spawnOut, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        return root.AddChild("CpuParticle", "Loop ribbon", particle.Graph,
            ("capacity", "int", 256), ("burst", "int", 96), ("rate", "float", 0d));
    }

    // The particle's Topology Graph joins its particles in birth order (Chain, named `topology`), and the CPU Ribbon
    // Renderers in its Flow draw it, one below the other.
    internal static GraphSnapshot WithChainRibbon(GraphSnapshot graph, Guid particleId, string topology, params GraphNodeSnapshot[] cards) =>
        WithRuleRibbon(graph, particleId, topology, rules => rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order"), cards);

    private static GraphSnapshot WithRuleRibbon(GraphSnapshot graph, Guid particleId, string topology, Func<Builder, Guid> rule, params GraphNodeSnapshot[] cards)
    {
        var particle = graph.Nodes.Single(node => node.Id == particleId);
        var withTopology = GraphLayers.EnsureParticleTopology(particle, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new Builder();
        var trail = rule(rules);
        var output = rules.Add(TopologyLayer.OutputKind.Value, "Topology Output", (TopologyLayer.OutputParameter, "string", topology));
        rules.Wire(trail, output, TopologyLayer.DrawPort);
        var ruleGraph = rules.Graph;
        var topologyGraph = new GraphSnapshot([source, .. ruleGraph.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [.. ruleGraph.Nodes.Where(node => ruleGraph.Connections.All(edge => edge.TargetNodeId != node.Id)).Select(node => new GraphConnectionSnapshot(source.Id, node.Id, TopologyLayer.DrawPort)), .. ruleGraph.Connections]);
        var child = withTopology.ChildGraph!;
        var updated = withTopology with
        {
            ChildGraph = Builder.WithRendererInputs(child with
            {
                Nodes = [.. child.Nodes.Select(node => node.Id == container.Id ? container with { ChildGraph = topologyGraph } : node),
                    .. cards.Select((card, index) => card with { X = 720, Y = 600 + index * 400 })]
            })
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == particleId ? updated : node).ToArray() };
    }

    // #186: the curve is closed, so the renderer's Loop joins the last particle to the first (no gap in the ring).
    internal static GraphNodeSnapshot LoopRibbon(string name, string topology, params (string Id, string Type, object Value)[] values)
    {
        var card = new Builder();
        card.Add(RibbonRendererSchema.CpuKindName, name, [(TopologyLayer.DrawParameter, "string", topology), ("loop", "bool", true), .. values]);
        return card.Graph.Nodes.Single();
    }
}
