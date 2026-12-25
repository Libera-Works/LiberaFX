using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// CpuPointSetTopology (docs/site/point-sets.md, fields.md): a wire planet with a ring, two ways from points to lines.
//   Ball  Point Set "Shell" → Topology "Web". The Derived Field "Pull" reads Web, and dust gathers on its lines.
//   Ring  Point Set "Ring" (tagged) → Field "Seeds" that remembers its points → Topology "Lattice" → Point Set "Lattice Lines", on
//         which sparks are born.
public static partial class ParticleSamples
{
    public const string PointSetTopologyShell = "Shell", PointSetTopologyName = "Web", WebPull = "Pull";
    public const string PointSetFieldTopologySeeds = "Seeds", PointSetFieldTopologyRing = "Ring", PointSetFieldTopologyName = "Lattice",
        PointSetFieldTopologyLines = "Lattice Lines";
    private const string SeedTag = "Libera.Seeds";

    private static GraphSnapshot PointSetTopology()
    {
        var root = new Builder();
        var spawn = new FireStage(update: false);
        var way = spawn.G.Add("NormalizeVector3", "Direction");
        spawn.G.Wire(spawn.G.RandomInBall("Random direction"), way, "a", "value");
        var place = spawn.G.Add("MultiplyVector3", "1.5 m away", ("b", "vector3", new[] { 1.5, 1.5, 1.5 }));
        spawn.G.Wire(way, place, "a", "value");
        spawn.Set("position", place, null);
        Looks(spawn, life: 5, size: [.07, .07], color: [1, 1, 1, 1]);
        FireSystem(root, "Dust", 1024, ParticleEmission.Create(Guid.NewGuid(), 130, 0).ChildGraph!, spawn, BlownBy(WebPull, .92),
            FireMaterial(root, "Dust material", GlowingLineMaterial.Create([.6f, .9f, 1.2f], round: true, cooling: true)));
        root.System(false, 0, 160, 1.2, [1, .6, .2, 1], pointSet: PointSetFieldTopologyLines, name: "Sparks", size: .07);
        root.DirectRibbon(PointSetTopologyName, (TopologyLayer.DrawParameter, "string", PointSetTopologyName),
            ("width", "float", .012d), ("tint", "vector4", new[] { .16, .34, .75, .8 }));
        root.DirectRibbon(PointSetFieldTopologyName, (TopologyLayer.DrawParameter, "string", PointSetFieldTopologyName),
            ("width", "float", .02d), ("tint", "vector4", new[] { 1, .5, .14, .9 }));
        root.Comment("CpuPointSetTopology · two ways from points to lines\n" +
            "Ball (blue): the Attribute Graph names a ball (a Box with Round, so its points lie evenly) as the Point Set Shell. The Topology graph joins each point to its nearest neighbours (Spatial): Web. In the World Field graph, Pull is a Derived Field from Web; it draws the dust to the nearest line.\n" +
            "Ring (orange): the Point Set Ring is tagged Libera.Seeds. The World Field Seeds remembers the tagged points within 3 m, the Topology graph joins what Seeds holds: Lattice. Topology Points turn Lattice into the Point Set Lattice Lines, and the sparks are born along it.\n" +
            "球（青）：Attribute Graph の球（Box に Round を付けたもの。点がほぼ均等に並びます）が Point Set「Shell」です。Topology Graph が各点を近い点とつなぎ（Spatial）、「Web」にします。World Field の Pull は Web から作る Derived Field で、ちりを最寄りの線へ引き寄せます。\n" +
            "輪（オレンジ）：Point Set「Ring」には Libera.Seeds タグがあります。World Field の Seeds が 3 m 以内のタグ付きの点を覚え、Topology Graph がそれをつないで「Lattice」にします。Topology Points が Lattice を Point Set「Lattice Lines」に戻し、火花がその上で生まれます。");

        var attributes = new Builder();
        // A box blown up to a ball (Round): its points lie about evenly, so every place has neighbours within the same reach. A Sphere's
        // points crowd at its poles, and the nearest ones there are the pole's own copies: its lines would end before the poles.
        var ball = attributes.AddProcedural("ProceduralModel", "Ball", new ProceduralRecipe
        {
            Shape = 15, Size = [2, 2, 2], SegmentsU = 4, Modifiers = [new() { Kind = 6, Values = [1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }]
        });
        attributes.Wire(ball, attributes.Add(PointSetTable.OutputKind, "Point Set (ball)", ("name", "string", PointSetTopologyShell)), "model", "value");
        var ring = attributes.AddProcedural("ProceduralModel", "Ring", new ProceduralRecipe { Shape = 4, Size = [3.9f, 1, 3.9f], InnerRadius = .62f, SegmentsU = 48, SegmentsV = 2 });
        var seeds = attributes.Add(PointSetTable.OutputKind, "Point Set (ring)", ("name", "string", PointSetFieldTopologyRing));
        attributes.Wire(ring, seeds, "model", "value");
        var lines = attributes.Add(PointSetTable.TopologyKind, "Lattice as points", ("topology", "string", PointSetFieldTopologyName));
        attributes.Wire(lines, attributes.Add(PointSetTable.OutputKind, "Point Set (lines)", ("name", "string", PointSetFieldTopologyLines)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", WithTag(attributes.Graph, seeds));

        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        var remembered = fields.Add("WorldFieldCollectParticles", PointSetFieldTopologySeeds, ("fieldName", "string", PointSetFieldTopologySeeds),
            ("radius", "float", 3d), ("excludeSelf", "bool", false), ("memory", "bool", true), ("forget", "float", 0d), ("maxSources", "int", 1024));
        fields.Add("WorldFieldDerived", WebPull, ("fieldName", "string", WebPull), ("source", DerivedEnum, 1),
            ("topology", "string", PointSetTopologyName), ("radius", "float", 1.5), ("strength", "float", 8d));
        graph = WithChild(graph, fieldLayer.Id, WithTag(fields.Graph, remembered));

        var topology = new Builder();
        Joined(PointSetTopologyShell, PointSetTopologyName, .6, 4);
        // The reach is shorter than the way from one circle to the next: three clean circles.
        Joined(PointSetFieldTopologySeeds, PointSetFieldTopologyName, .3, 4);
        graph = GraphLayers.Ensure(graph, GraphLayer.Topology, out var topologyLayer);
        return WithChild(graph, topologyLayer.Id, topology.Graph);

        void Joined(string from, string to, double radius, int neighbours)
        {
            var source = topology.Add("TopologySource", from, (TopologyLayer.SourceParameter, "string", from));
            var rule = topology.Add("TopologySpatial", "Nearest neighbours", ("radius", "float", radius), ("maxNeighbors", "int", neighbours));
            topology.Wire(source, rule, TopologyLayer.DrawPort);
            topology.Wire(rule, topology.Add("TopologyOutput", to, (TopologyLayer.OutputParameter, "string", to)), TopologyLayer.DrawPort);
        }

        static GraphSnapshot WithTag(GraphSnapshot graph, Guid tagged) => graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == tagged ? node with { Parameters = GraphLayers.WithTags(node.Parameters, [SeedTag]) } : node)]
        };
    }
}
