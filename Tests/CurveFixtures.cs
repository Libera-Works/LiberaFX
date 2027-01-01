using LiberaFx.Services.Samples;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// The curve samples that were merged by #368 and are test graphs now: 96 particles joined along the closed curve Loop.
internal static class CurveFixtures
{
    private const string Topology = "Rail";

    /// <summary>One thin ribbon that faces the camera (Ribbon Facing). The sample CpuRibbonFaceCamera draws three.</summary>
    internal static GraphSnapshot FaceCamera()
    {
        var root = new Builder();
        var particle = CurveRibbonSystem(root, .06);
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", CurveAttributes());
        var card = LoopRibbon("CPU Ribbon Renderer", Topology, ("width", "float", .3));
        card = card with { ChildGraph = ParticleSamples.WithRibbonFacing(card.ChildGraph!, ("mode", RenderGraphOrientationLowering.RibbonCamera)) };
        return Place(WithChainRibbon(root.Graph, particle, Topology, card), "CpuRibbonFaceCamera");
    }

    /// <summary>The particles ride the loop and circle it (Follow Curve), so that the ribbon is a turning spiral.</summary>
    internal static GraphSnapshot Orbit()
    {
        var root = new Builder();
        var particle = CurveRibbonSystem(root, .06);
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", CurveAttributes());
        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var output = update.Add("CpuParticleAttributesOutput", "Update output");
        var attributes = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var follow = update.Add("PointSetCurveFollow", "Ride and circle the loop", ("pointSet", "string", CurvePointSet), ("end", "string", "loop"),
            ("start", "float", 0d), ("speed", "float", .05), ("radius", "float", .35), ("angularSpeed", "float", 240d), ("phase", "float", 0d));
        update.Wire(tick, follow, "signal", "then");
        update.Wire(attributes, follow, "location", "location");
        update.Wire(attributes, follow, "age", "age");
        update.Wire(follow, output, "signal", "then");
        var node = root.Node(particle);
        root.Replace(particle, node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = node.ChildGraph.Nodes.Select(stage => stage.Kind.Value == "CpuParticleUpdate" ? stage with { ChildGraph = update.Graph } : stage).ToArray()
            }
        });
        return Place(WithChainRibbon(root.Graph, particle, Topology, LoopRibbon("CPU Ribbon Renderer", Topology, ("width", "float", .06))), "CpuCurveOrbit");
    }
}
