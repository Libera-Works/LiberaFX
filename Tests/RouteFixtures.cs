using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static TestGraphs;

namespace LiberaFx.Tests;

// Samples that #368 took out of the list, because one could not see in them what they show; they are test graphs now.
internal static class RouteFixtures
{
    internal const string Shell = "Shell", Web = "Web", WebLines = "Web Lines", Seeds = "Seeds", Torus = "Torus", Lattice = "Lattice", LatticeLines = "Lattice Lines";

    /// <summary>One CPU particle system for each particle topology rule, side by side, each with a ribbon of its own (#91).</summary>
    internal static GraphSnapshot TopologyRibbons()
    {
        var root = new GraphBuilder();
        var owner = root.Add(OwnerMatrixLowering.KindName, "Owner Matrix");
        var topology = new GraphBuilder();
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
        var root = new GraphBuilder();
        root.System(true, 0, 160, 1.6, [1, .6, .25, 1], name: "Sparks", worldFieldRead: "Body");
        var attributes = new GraphBuilder();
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
        var fields = new GraphBuilder();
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
        var root = new GraphBuilder();
        // Particle Points (#103): the Sparks fountain's live particles become the Point Set "Trail"; Echo
        // emits from its points (one frame late), flying on along each spark's direction of travel.
        root.System(true, 0, 120, 2, [1, .55, .15, 1], name: "Sparks");
        root.System(false, 0, 240, .8, [.3, .7, 1, 1], pointSet: "Trail", pointSetDomain: "vertex", name: "Echo", size: .08);
        var attributes = new GraphBuilder();
        var points = attributes.Add(PointSetTable.ParticlesKind, "Spark points", ("system", "string", "Sparks"));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", "Trail"));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return Place(root.Graph, "CpuParticlePoints");
    }

    /// <summary>World Field of the shape Ribbon (#82): sparks glow while they drift near a tagged particle stream.</summary>
    internal static GraphSnapshot RibbonGlow()
    {
        var root = new GraphBuilder();
        root.System(true, 0, 90, 1.6, [.35, .7, 1, 1], launch: true, name: "Ribbon stream", size: .06);
        root.System(false, 0, 60, 3, [1, .75, .3, 1], name: "Sparks", worldFieldRead: "Stream");
        var graph = root.Graph;
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Name == "Ribbon stream"
                ? node with { Parameters = WritingToWorldField(node.Parameters, ["Libera.Trail"]) } : node).ToArray()
        };
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var container);
        var fields = new GraphBuilder();
        fields.Add("WorldFieldCollectParticles", "Stream", ("fieldName", "string", "Stream"), ("radius", "float", .8d),
            ("excludeSelf", "bool", false), ("shape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e15", 1), ("maxSources", "int", 4096));
        var child = fields.Graph;
        child = child with
        {
            Nodes = child.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Trail"]) }).ToArray()
        };
        return Place(graph with { Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = child } : node).ToArray() }, "CpuRibbonGlow");
    }

    /// <summary>Attribute, Topology, particles (#103): the points of a sphere joined by a Spatial rule; sparks are born along the lines.</summary>
    internal static GraphSnapshot PointSetTopology()
    {
        var root = new GraphBuilder();
        root.System(false, 0, 120, 1.2, [.55, .85, 1, 1], pointSet: WebLines, name: "Sparks", size: .06);
        root.DirectRibbon(Web, (TopologyLayer.DrawParameter, "string", Web),
            ("width", "float", .02d),
            ("tint", "vector4", new[] { .35, .6, 1, .8 }));
        var attributes = new GraphBuilder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Shell sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 16, SegmentsV = 8 });
        var shell = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", Shell));
        attributes.Wire(mesh, shell, "model", "value");
        var lines = attributes.Add(PointSetTable.TopologyKind, "Web as points", ("topology", "string", Web));
        var linesOut = attributes.Add(PointSetTable.OutputKind, "Point Set (lines)", ("name", "string", WebLines));
        attributes.Wire(lines, linesOut, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new GraphBuilder();
        var source = topology.Add("TopologySource", Shell, (TopologyLayer.SourceParameter, "string", Shell));
        var rule = topology.Add("TopologySpatial", "Nearest neighbours", ("radius", "float", .5d), ("maxNeighbors", "int", 3));
        var output = topology.Add("TopologyOutput", Web, (TopologyLayer.OutputParameter, "string", Web));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output, TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return Place(graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() }, "CpuPointSetTopology");
    }

    /// <summary>Attribute, Field, Topology, particles (#103): a Field remembers the tagged points of a torus, and the topology joins what it holds.</summary>
    internal static GraphSnapshot PointSetFieldTopology()
    {
        var root = new GraphBuilder();
        root.System(false, 0, 140, 1.2, [1, .7, .35, 1], pointSet: LatticeLines, name: "Sparks", size: .06);
        root.DirectRibbon(Lattice, (TopologyLayer.DrawParameter, "string", Lattice),
            ("width", "float", .02d),
            ("tint", "vector4", new[] { 1, .55, .25, .8 }));
        var attributes = new GraphBuilder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Seed torus", new ProceduralRecipe { Shape = 7, Size = [2, .6f, 2], SegmentsU = 24, SegmentsV = 8 });
        var seeds = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", Torus));
        attributes.Wire(mesh, seeds, "model", "value");
        var lines = attributes.Add(PointSetTable.TopologyKind, "Lattice as points", ("topology", "string", Lattice));
        var linesOut = attributes.Add(PointSetTable.OutputKind, "Point Set (lines)", ("name", "string", LatticeLines));
        attributes.Wire(lines, linesOut, "model", "points");
        var attributeGraph = attributes.Graph;
        attributeGraph = attributeGraph with
        {
            Nodes = attributeGraph.Nodes.Select(node => node.Id == seeds ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Seeds"]) } : node).ToArray()
        };
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributeGraph);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new GraphBuilder();
        fields.Add("WorldFieldCollectParticles", Seeds, ("fieldName", "string", Seeds), ("radius", "float", 3d),
            ("excludeSelf", "bool", false), ("memory", "bool", true), ("forget", "float", 0d), ("maxSources", "int", 1024));
        var fieldGraph = fields.Graph;
        fieldGraph = fieldGraph with
        {
            Nodes = fieldGraph.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Seeds"]) }).ToArray()
        };
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == fieldLayer.Id ? node with { ChildGraph = fieldGraph } : node).ToArray() };
        var topology = new GraphBuilder();
        var source = topology.Add("TopologySource", Seeds, (TopologyLayer.SourceParameter, "string", Seeds));
        var rule = topology.Add("TopologySpatial", "Nearest neighbours", ("radius", "float", .6d), ("maxNeighbors", "int", 2));
        var output = topology.Add("TopologyOutput", Lattice, (TopologyLayer.OutputParameter, "string", Lattice));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output, TopologyLayer.DrawPort);
        graph = GraphLayers.Ensure(graph, GraphLayer.Topology, out var layer);
        return Place(graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() }, "CpuPointSetFieldTopology");
    }

    /// <summary>An explosion that pushes at once, for 0.15 s, gives the game's rigid bodies one push, and leaves its push in the air for 1.5 s (Linger).</summary>
    internal static GraphSnapshot Explosion()
    {
        var root = new GraphBuilder();
        root.System(false, 160, 0, .7, [1, .6, .25, 1], name: "Flash", size: .16);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var layer);
        var fields = new GraphBuilder();
        fields.Add("WorldFieldPublishAttractor", "Blast", ("fieldName", "string", "Blast"), ("radius", "float", 6d), ("strength", "float", -50d),
            ("timeShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e14", 1), ("duration", "float", .15), ("physics", "bool", true), ("linger", "float", 1.5));
        var child = fields.Graph;
        child = child with { Nodes = [.. child.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Wind"]) })] };
        return Place(graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node)] }, "FieldExplosion");
    }
}
