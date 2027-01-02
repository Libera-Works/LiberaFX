using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

public static partial class ConstraintTests
{
    // #524: the links of a Constraint and the Topology Points of a Spatial with a Group. The rope's particles are joined with the next ones;
    // the attribute Half is 0 for the first four and 1 for the others, so the same group gives two ropes, of which one falls.
    private static void VerifyLinksOfGroups()
    {
        GraphSnapshot Joined(params (string Id, string Type, object Value)[] group) => Halves(Rope(rule: TopologyLayer.SpatialKind), [("radius", "float", .3), .. group]);
        (string, string, object) half = ("group", "string", "Half");
        using var native = new Native();
        foreach (var (name, rope, links) in new[]
                 {
                     ("all", Joined(), RopeParticles - 1), ("same", Joined(half, ("joinGroup", "string", "same")), RopeParticles - 2),
                     ("other", Joined(half), 1), ("apart", Joined(("minDistance", "float", .28)), 0)
                 })
        {
            var lines = WithLines(rope);
            var points = native.Points(lines, (uint)PointSetTable.Extract(lines).IndexOf("Snaps"), 0)[0].Length / 12;
            Require(points == links * 2, $"Topology Points, {name}: {points} points for {links} links.");
            var end = native.Run(rope, 30)[^1];
            var gap = Distance(end[RopeParticles / 2], end[RopeParticles / 2 + 1]);
            // With a link for each step, or with none at all, the halves stay together; "same" holds the first and lets the other fall.
            Require(name == "same" ? gap > RopeSpacing * 2 : gap < RopeSpacing * 1.5, $"Constraint links, {name}: the halves are {gap:F2} m apart.");
        }
    }

    private static GraphSnapshot Halves(GraphSnapshot rope, (string Id, string Type, object Value)[] settings)
    {
        rope = ParticleAttributeFixtures.With(rope, ("Spare", "Color"), ("Half", "Float"));
        rope = EditStage(rope, "CpuParticleSpawn", stage =>
        {
            var later = Node("Subtract", ("b", "float", (double)(RopeParticles / 2)));
            var (from, to) = (Node("Max", ("b", "float", 0d)), Node("Min", ("b", "float", 1d)));
            return stage with
            {
                Nodes = [.. stage.Nodes, later, from, to],
                Connections = [.. stage.Connections, new(Single(stage, "CpuParticleAttributesInput").Id, later.Id, "a", "id"), new(later.Id, from.Id, "a"),
                    new(from.Id, to.Id, "a", "value"), new(to.Id, Single(stage, "CpuParticleAttributesOutput").Id, ParticleAttributeFixtures.Pin("Half"), "value")]
            };
        });
        return Changed(rope);

        GraphSnapshot Changed(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(node =>
            node.Kind == TopologyLayer.SpatialKind ? node with { Parameters = [.. settings.Select(item => Parameter(item.Id, item.Type, item.Value))] }
            : node.ChildGraph is { } child ? node with { ChildGraph = Changed(child) } : node)] };
    }
}
