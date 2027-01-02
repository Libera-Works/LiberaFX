using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

public static partial class ConstraintTests
{
    private const string TetherTopology = "To the first";

    // #174: tethers from every particle of the rope to the first, which is pinned. With one iteration the links alone let the rope get long;
    // the tethers hold it at the length that it was born with, times Tether Length.
    private static void VerifyTethers()
    {
        Reject(EditSolver(Rope(), ("tetherTopology", "string", RopeTopology)), "as Tether links and as Stretch links");
        Reject(EditSolver(Tethered(), ("bendTopology", "string", TetherTopology)), "as Tether links and as Bend links");
        Reject(EditSolver(Tethered(), ("tetherLength", "float", 0d)), "Tether Length must be above 0");
        using var native = new Native();
        double Length(GraphSnapshot rope)
        {
            var end = native.Run(EditSolver(rope, ("iterations", "int", 1), ("substeps", "int", 1)), 90)[^1];
            return Enumerable.Range(2, RopeParticles - 1).Max(id => Distance(end[1], end[(ulong)id]) / ((id - 1) * RopeSpacing));
        }
        var (without, with, slack) = (Length(Rope()), Length(Tethered()), Length(EditSolver(Tethered(), ("tetherLength", "float", 1.2))));
        Console.WriteLine($"Rope of one iteration, farthest from its first particle: {without:P1}, with tethers {with:P1}, with a Tether Length of 1.2 {slack:P1}");
        Require(without > 1.25 && with < 1.05 && slack > with && slack < 1.25, "Tethers hold the rope at their length.");
    }

    /// <summary>The rope with a second ◆ that joins every particle with the first one, a Custom Topology with Link To = 0, as its tethers.</summary>
    internal static GraphSnapshot Tethered()
    {
        return EditSolver(With(Rope()), ("tetherTopology", "string", TetherTopology));

        static GraphSnapshot With(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(node =>
            node.ChildGraph is not { } child ? node : node.Kind != GraphLayers.ParticleTopologyKind ? node with { ChildGraph = With(child) } : node with { ChildGraph = Joined(child) })] };

        static GraphSnapshot Joined(GraphSnapshot graph)
        {
            var first = Node("Float", ("value", "float", 0d));
            var linkTo = Node(RenderGraphSchema.OutputKind, (RenderGraphSchema.RendererTypeParameter, "string", GraphNodeDefinition.Find(TopologyLayer.CustomKind)!.TypeId.ToString("D")));
            var rule = Node(TopologyLayer.CustomKind.Value) with { ChildGraph = new([first, linkTo], [new(first.Id, linkTo.Id, "linkTo", "value")]) };
            var named = Node(TopologyLayer.OutputKind.Value, (TopologyLayer.OutputParameter, "string", TetherTopology));
            var source = graph.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
            return new([.. graph.Nodes, rule, named],
                [.. graph.Connections, new(source.Id, rule.Id, TopologyLayer.DrawPort), new(rule.Id, named.Id, TopologyLayer.DrawPort)]);
        }
    }
}
