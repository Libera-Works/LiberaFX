using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// Samples that #368 took out of the list, because one could not see in them what they show; they are test graphs now.
internal static class RouteFixtures
{
    /// <summary>One CPU particle system for each particle topology rule, side by side, each with a ribbon of its own (#91).</summary>
    internal static GraphSnapshot TopologyRibbons()
    {
        var root = new Builder();
        var owner = root.Add(OwnerMatrixLowering.KindName, "Owner Matrix");
        var topology = new Builder();
        (string Name, string Rule, (string Id, string Type, object Value)[] Values, double[] Color, bool Fountain)[] rows =
        [
            ("Chain", "TopologyChain", [("maxSegment", "float", 1.5d)], [.35, .75, 1, 1], true),
            ("Trail", "TopologyTrail", [("points", "int", 24), ("maxAge", "float", .6d)], [1, .6, .25, 1], true),
            ("Spatial", "TopologySpatial", [("radius", "float", .9d), ("maxNeighbors", "int", 3)], [.55, 1, .45, 1], false),
            ("Shortest Path", "TopologyShortestPath", [("radius", "float", 1.2d)], [1, .4, .85, 1], false),
            ("Propagation", "TopologyPropagation", [("radius", "float", 1d)], [1, .9, .35, 1], false)
        ];
        for (var index = 0; index < rows.Length; index++)
        {
            var row = rows[index];
            var system = root.System(row.Fountain, 0, row.Fountain ? 40 : 30, row.Fountain ? 1.6 : 2.5, row.Color, name: row.Name, size: .08).Node;
            root.SetParameter(system, TopologyLayer.ProducerParameter, "string", row.Name);
            var offset = root.Add("Transform", row.Name + " offset", ("position", "vector3", new double[] { (index - 2) * 4d, 0, 0 }));
            var placed = root.Add("MatrixMultiply", row.Name + " emitter");
            root.Wire(owner, placed, "parent", "value");
            root.Wire(offset, placed, "local", "value");
            root.Wire(placed, system, "emitterMatrix", "value");
            var ribbon = row.Name + " ribbon";
            root.DirectRibbon(ribbon, (TopologyLayer.DrawParameter, "string", ribbon),
                ("width", "float", .05d),
                ("tint", "vector4", new[] { row.Color[0], row.Color[1], row.Color[2], .9 }));
            var source = topology.Add("TopologySource", row.Name, (TopologyLayer.SourceParameter, "string", row.Name));
            var rule = topology.Add(row.Rule, row.Name + " rule", row.Values);
            var output = topology.Add("TopologyOutput", ribbon, (TopologyLayer.OutputParameter, "string", ribbon));
            topology.Wire(source, rule, TopologyLayer.DrawPort);
            topology.Wire(rule, output, TopologyLayer.DrawPort);
        }
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return Place(graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() }, "CpuTopologyRibbons");
    }

    /// <summary>Attribute, Field, particles (#103): the Field Body collects the tagged points of a sphere; sparks glow in its shell.</summary>
    internal static GraphSnapshot PointSetField()
    {
        var root = new Builder();
        root.System(true, 0, 160, 1.6, [1, .6, .25, 1], name: "Sparks", worldFieldRead: "Body");
        var attributes = new Builder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Body sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12 });
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", "Body"));
        attributes.Wire(mesh, output, "model", "value");
        var attributeGraph = attributes.Graph;
        attributeGraph = attributeGraph with
        {
            Nodes = attributeGraph.Nodes.Select(node => node.Id == output ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Body"]) } : node).ToArray()
        };
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributeGraph);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var container);
        var fields = new Builder();
        fields.Add("WorldFieldCollectParticles", "Body", ("fieldName", "string", "Body"), ("radius", "float", .4d),
            ("excludeSelf", "bool", false), ("maxSources", "int", 4096));
        var child = fields.Graph;
        child = child with
        {
            Nodes = child.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Body"]) }).ToArray()
        };
        return Place(graph with { Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = child } : node).ToArray() }, "CpuPointSetField");
    }

    /// <summary>Particle Points (#103): the live particles of Sparks are the Point Set Trail; Echo emits from it, one frame late.</summary>
    internal static GraphSnapshot ParticlePoints()
    {
        var root = new Builder();
        // Particle Points (#103): the Sparks fountain's live particles become the Point Set "Trail"; Echo
        // emits from its points (one frame late), flying on along each spark's direction of travel.
        root.System(true, 0, 120, 2, [1, .55, .15, 1], name: "Sparks");
        root.System(false, 0, 240, .8, [.3, .7, 1, 1], pointSet: "Trail", pointSetDomain: "vertex", name: "Echo", size: .08);
        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.ParticlesKind, "Spark points", ("system", "string", "Sparks"));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", "Trail"));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return Place(root.Graph, "CpuParticlePoints");
    }
}
