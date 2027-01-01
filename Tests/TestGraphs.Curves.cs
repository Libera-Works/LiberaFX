using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;

// #105: a Procedural Spline "Loop" in the Attribute Graph, and particles that draw it as a ribbon or ride it.
internal static partial class TestGraphs
{
    public const string CurvePointSet = "Loop";

    // A closed Catmull-Rom loop in the XZ plane, rising and falling twice.
    internal static GraphSnapshot CurveAttributes(double radius = 2, double rise = .5)
    {
        var knots = "[" + string.Join(",", Enumerable.Range(0, 8).Select(index =>
        {
            var angle = index * Math.PI / 4;
            return string.Format(CultureInfo.InvariantCulture, "{{\"position\":[{0:0.###},{1:0.###},{2:0.###}]}}",
                radius * Math.Cos(angle), 1 + rise * Math.Sin(2 * angle), radius * Math.Sin(angle));
        })) + "]";
        var attributes = new GraphBuilder();
        var spline = attributes.Add(PointSetTable.ProceduralSplineKind, "Loop curve", ("curveType", "string", "catmullRom"),
            ("closed", "bool", true), ("knots", "string", knots));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", CurvePointSet));
        attributes.Wire(spline, output, "model", "points");
        return attributes.Graph;
    }

    // 96 particles on the loop (Curve uniform), each keeping its Location; they stay where they are born.
    internal static Guid CurveRibbonSystem(GraphBuilder root, double width)
    {
        var spawn = new GraphBuilder();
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

        var update = new GraphBuilder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");

        var particle = new GraphBuilder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        return root.AddChild("CpuParticle", "Loop ribbon", particle.Graph,
            ("capacity", "int", 256), ("burst", "int", 96), ("rate", "float", 0d));
    }

    // The particle's Topology Graph joins its particles in birth order (Chain, named `topology`), and the CPU Ribbon
    // Renderers in its Flow draw it, one below the other.
    internal static GraphSnapshot WithChainRibbon(GraphSnapshot graph, Guid particleId, string topology, params GraphNodeSnapshot[] cards) =>
        WithRuleRibbon(graph, particleId, topology, rules => rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order"), cards);

    private static GraphSnapshot WithRuleRibbon(GraphSnapshot graph, Guid particleId, string topology, Func<GraphBuilder, Guid> rule, params GraphNodeSnapshot[] cards)
    {
        var particle = graph.Nodes.Single(node => node.Id == particleId);
        var withTopology = GraphLayers.EnsureParticleTopology(particle, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new GraphBuilder();
        var trail = rule(rules);
        var output = rules.Add(TopologyLayer.OutputKind.Value, "Topology Output", (TopologyLayer.OutputParameter, "string", topology));
        rules.Wire(trail, output, TopologyLayer.DrawPort);
        var ruleGraph = rules.Graph;
        var topologyGraph = new GraphSnapshot([source, .. ruleGraph.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [.. ruleGraph.Nodes.Where(node => ruleGraph.Connections.All(edge => edge.TargetNodeId != node.Id)).Select(node => new GraphConnectionSnapshot(source.Id, node.Id, TopologyLayer.DrawPort)), .. ruleGraph.Connections]);
        withTopology = ParticleConnect.WithGraph(withTopology, container.Id, topologyGraph);
        var child = withTopology.ChildGraph!;
        var updated = withTopology with
        {
            ChildGraph = GraphBuilder.WithRendererInputs(child with
            {
                Nodes = [.. child.Nodes,
                    .. cards.Select((card, index) => card with { X = 720, Y = 600 + index * 400 })]
            })
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == particleId ? updated : node).ToArray() };
    }

    // #186: the curve is closed, so the renderer's Loop joins the last particle to the first (no gap in the ring).
    internal static GraphNodeSnapshot LoopRibbon(string name, string topology, params (string Id, string Type, object Value)[] values)
    {
        var card = new GraphBuilder();
        card.Add(RibbonRendererSchema.CpuKindName, name, [(TopologyLayer.DrawParameter, "string", topology), ("loop", "bool", true), .. values]);
        return card.Graph.Nodes.Single();
    }
}
