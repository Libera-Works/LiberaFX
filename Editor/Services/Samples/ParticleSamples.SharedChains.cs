using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #193 DirectSharedChains (docs/design/constraint-domain.md §11.2): ONE effect hangs and sways the chains of every chandelier
// in the world. Each chandelier actor carries a Libera Point Source that publishes the points of its chain, from the hook
// down, under the shared name SM_Chandelier/Chain with the attribute InvMass (0 at the hook, 1 below). The effect's
// Constrain Points owns the points of all of them: the hook follows its chandelier, the rest hangs by Gravity and is pushed
// by the World Field Breeze. Point Order joins every chandelier's points into its own strip of ◆ Chains, which a Direct
// Ribbon draws. A chandelier that goes away takes its chain with it in the same frame.
public static partial class ParticleSamples
{
    public const string SharedChainsName = "DirectSharedChains";
    public const string SharedChainsSet = "Links";
    public const string SharedChainsTopology = "Chains";
    public const string SharedChainsField = "Breeze";
    public const string SharedChainsPoints = "SM_Chandelier/Chain";
    public static readonly Guid SharedChainsId = new("19300000-0000-0000-0000-0000000c0001");

    private static GraphSnapshot SharedChains()
    {
        var root = new Builder();
        root.DirectRibbon("Every chain", (TopologyLayer.DrawParameter, "string", SharedChainsTopology),
            ("width", "float", .03d), ("tint", "vector4", new[] { .9, .75, .4, 1 }));
        root.Comment("DirectSharedChains · Shared Point Set → Constrain Points (Field) → World Topology → Direct Ribbon\n" +
            "Every chandelier in the level carries a Libera Point Source that publishes the points of its chain under the shared name SM_Chandelier/Chain, from the hook down, with the attribute InvMass: 0 at the hook, 1 for the other points. This one effect owns all the chains: the hook follows its chandelier, the rest hangs by Gravity and the World Field Breeze pushes it. Each Libera Point Source is one chain, in the order of its points; Point Order gives each its own line in ◆ Chains and the Direct Ribbon draws them. Add, move or remove chandeliers while it plays: a removed one takes its chain with it at once. The project registers SM_Chandelier/Chain with the Float attribute InvMass (libera_shared_point_names; adding the sample through MCP registers it).\n" +
            "レベルの各シャンデリアには Libera Point Source が付いていて、鎖の点をフックから下へ順に、共有の名前 SM_Chandelier/Chain で公開します。属性 InvMass はフックが 0、ほかの点が 1 です。この 1 つのエフェクトがすべての鎖を持ちます。フックは自分のシャンデリアに付いて動き、残りは Gravity で垂れて World Field の Breeze に押されます。Libera Point Source 1 つが 1 本の鎖で、順番は点の順です。Point Order が 1 本ずつ ◆ Chains の線にし、Direct Ribbon が描きます。再生中にシャンデリアを足したり動かしたり消したりできます。消したシャンデリアの鎖はすぐに消えます。プロジェクトに SM_Chandelier/Chain と Float 属性 InvMass を登録してください（libera_shared_point_names。MCP でサンプルを追加すると登録されます）。");

        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.ExternalPointsKind, "Every chandelier's chain", ("source", "string", "shared"),
            ("shared", "string", SharedChainsId.ToString("D")), ("sharedName", "string", SharedChainsPoints));
        var constrain = attributes.Add(PointSetConstraintCompilation.Kind, "Hang and sway", ("stretchTopology", "string", SharedChainsTopology),
            ("gravity", "vector3", new[] { 0, -9.81, 0d }), ("field", "string", SharedChainsField), ("fieldStrength", "float", 1d),
            ("iterations", "int", 16), ("substeps", "int", 4), ("damping", "float", .02));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", SharedChainsSet));
        attributes.Wire(points, constrain, "value", "points");
        attributes.Wire(constrain, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);

        var topology = new Builder();
        var source = topology.Add("TopologySource", SharedChainsSet, (TopologyLayer.SourceParameter, "string", SharedChainsSet));
        var rule = topology.Add(TopologyLayer.PointOrderKind.Value, "Hook to end, a line a chandelier");
        var chains = topology.Add("TopologyOutput", SharedChainsTopology, (TopologyLayer.OutputParameter, "string", SharedChainsTopology));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, chains, TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        graph = WithChild(graph, layer.Id, topology.Graph);

        // Curl noise that flows with time, about a third of Gravity: the chains sway out of step with each other.
        var fields = new Builder();
        fields.Add("WorldFieldProcedural", SharedChainsField, ("fieldName", "string", SharedChainsField), ("mode", PatternEnum, 0),
            ("strength", "float", 3d), ("frequency", "float", .35), ("octaves", "int", 2), ("speed", "float", .5));
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var fieldLayer);
        return WithChild(graph, fieldLayer.Id, fields.Graph);
    }
}
