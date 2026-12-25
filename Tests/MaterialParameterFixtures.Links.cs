using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #479 (docs/design/ribbon-materials.md, Between two joined particles): each link of a net has a random value of its own.
//   values-{cpu,gpu}-net.lfxp   values-*-chain with Spatial, which joins the same particles: their values change along a link as there
//   links-direct-net.lfxp       a Direct Ribbon over the merged corners of a thin box, 1.2 m wide and 2 m above the effect. The material
//                               shows Particle Seed: a grey for each link, though a Point Set has no particles
internal static partial class MaterialParameterFixtures
{
    private static GraphSnapshot NetGraph(string engine, ProceduralRecipe values)
    {
        var graph = RibbonGraph(engine, "TopologySpatial", values);
        return Linked(graph with { Nodes = [.. graph.Nodes.Select(node => node.Kind != GraphLayers.TopologyKind ? node
            : Changed(node, kind => kind == TopologyLayer.SpatialKind, rule => rule with { Parameters = [Parameter("radius", "float", 1.2)] }))] }, values);
    }

    // Particle Seed as a grey with an alpha of exactly 1: an engine whose target does not clamp it would show another grey.
    private static ProceduralRecipe OwnNumber()
    {
        ProceduralPixelOperation Constant(params float[] value)
        {
            var constant = ProceduralResourceSchema.CreatePixel(1, 0);
            value.CopyTo(constant.Values, 0);
            return constant;
        }
        return new()
        {
            Operations = [ProceduralResourceSchema.CreatePixel(36, 0), Constant(1, 1, 1, 0), ProceduralResourceSchema.CreatePixel(18, 1) with { InputB = 2 },
                Constant(0, 0, 0, 1), ProceduralResourceSchema.CreatePixel(17, 3) with { InputB = 4 }], OutputRegister = 5
        };
    }

    internal static GraphSnapshot PointNet()
    {
        var root = new ParticleSamples.Builder();
        var lines = root.DirectRibbon("Net", (TopologyLayer.DrawParameter, "string", "Net"), ("width", "float", .1d));
        root.WireRibbon(root.AddProcedural("ProceduralMaterial", "Own number", OwnNumber()), lines);
        var above = root.Add("Transform", "Two metres up", ("position", "vector3", new[] { 0d, 2, 0 }));
        root.Wire(root.Add("OwnerMatrix", "Owner Matrix"), above, "parent", "value");
        root.Wire(above, lines, "drawMatrix", "value");
        var attributes = new ParticleSamples.Builder();
        var box = attributes.AddProcedural("ProceduralModel", "Thin box", new ProceduralRecipe
        {
            Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Box"), Size = [1.2f, 1.2f, .001f], SegmentsU = 1, SegmentsV = 1
        });
        attributes.Wire(box, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", "Corners"), ("mergeDistance", "float", .01)), "model", "value");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new ParticleSamples.Builder();
        var source = topology.Add("TopologySource", "Corners", (TopologyLayer.SourceParameter, "string", "Corners"));
        var rule = topology.Add(TopologyLayer.SurfaceEdgesKind.Value, "Edges");
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, topology.Add("TopologyOutput", "Net", (TopologyLayer.OutputParameter, "string", "Net")), TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { AutoDestroyWhenIdle = false, Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node)] };
    }
}
