using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #647: scopes and Sort Groups of one effect have one point to sort by, so with equal Global Orders the place in the Draw Stack, which is one list for
// the whole document, says which draw covers the other (sort-order.md §1, §6).
public static partial class DrawOrderTests
{
    private static void PlacesInTheStack()
    {
        foreach (var turned in new[] { false, true })
        {
            var render = Render(TwoGroups(turned, out var near, out var far));
            Require(Target(render, near).GetProperty("order").GetInt32() == 0 && Target(render, far).GetProperty("order").GetInt32() == 1,
                "The second Sort Group comes after the first, in whatever order the graph has the nodes.");
        }
    }

    /// <summary>
    /// tie-groups.lfxp and tie-groups-turned.lfxp: the two cards of draw-order.lfxp, "Near" in the first and "Far" in the second of two Sort Groups with one
    /// Global Order; turned: the graph has the nodes of Far first. tie-group-far.lfxp and tie-group-near.lfxp: that card is in a Spawnable Group, the other
    /// one in the effect. tie-blast.lfxp: the sample FieldParentExplosion, whose sparks are in the effect and whose dust is in a Spawnable Group; in
    /// tie-blast-over.lfxp and tie-blast-under.lfxp the Global Order of the dust is 1 and −1.
    /// </summary>
    private static void WriteTieFixtures(string directory)
    {
        void Write(string name, GraphSnapshot graph) =>
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        Write("tie-groups", RibbonTestGraphs.Direct(TwoGroups(turned: false, out _, out _)));
        Write("tie-groups-turned", RibbonTestGraphs.Direct(TwoGroups(turned: true, out _, out _)));
        Write("tie-group-far", RibbonTestGraphs.Direct(InGroup(nearInGroup: false)));
        Write("tie-group-near", RibbonTestGraphs.Direct(InGroup(nearInGroup: true)));
        foreach (var (name, order) in new[] { ("tie-blast", 0), ("tie-blast-over", 1), ("tie-blast-under", -1) })
        {
            var sample = BundledSamples.Open("FieldParentExplosion");
            Write(name, sample with
            {
                Nodes = [.. sample.Nodes.Select(node => node.Kind != GraphNodeKind.SpawnableGroup ? node : node with
                {
                    Parameters = Set(node.Parameters, DrawOrder.ScopeGroupsParameterId, "string", DrawOrder.Serialize([new(DrawOrder.DefaultGroupName, order)]))
                })]
            });
        }
    }

    private static GraphNodeSnapshot Card(GraphSnapshot pair, string name) => pair.Nodes.Single(node => node.Name == name);

    private static GraphSnapshot TwoGroups(bool turned, out Guid near, out Guid far)
    {
        var pair = Pair(0);
        near = Card(pair, "Near").Id;
        far = Card(pair, "Far").Id;
        var second = far;
        var nodes = pair.Nodes.Select(node => node.Id == second ? WithRenderer(node, 0, "Second") : node);
        return pair with { Nodes = turned ? [.. nodes.Reverse()] : [.. nodes], SortGroups = [new("First", 0), new("Second", 0)] };
    }

    private static GraphSnapshot InGroup(bool nearInGroup)
    {
        var pair = Pair(0);
        var moved = Card(pair, nearInGroup ? "Near" : "Far");
        var placed = pair.Connections.Single(edge => edge.TargetNodeId == moved.Id).SourceNodeId;
        var local = pair.Connections.Single(edge => edge.TargetNodeId == placed && edge.TargetPortId == "local").SourceNodeId;
        var owner = pair.Connections.Single(edge => edge.TargetNodeId == placed && edge.TargetPortId == "parent").SourceNodeId;
        bool Inside(Guid id) => id == moved.Id || id == placed || id == local;
        // The child has an Owner Matrix of its own; the group is placed by the effect's, so both sort from one point.
        var inner = pair.Nodes.Single(node => node.Id == owner) with { Id = Guid.NewGuid() };
        var spawned = Node(GraphNodeKind.SpawnableGroup, new GraphSnapshot([inner, .. pair.Nodes.Where(node => Inside(node.Id))],
            [.. pair.Connections.Where(edge => Inside(edge.TargetNodeId)).Select(edge => edge.SourceNodeId == owner ? edge with { SourceNodeId = inner.Id } : edge)])
        { AutoDestroyWhenIdle = false }) with { Name = "Card" };
        var start = Node(GraphNodeDefinition.Core.Single(definition => definition.Kind.Value == "OnStart").Kind, null);
        return new GraphSnapshot([.. pair.Nodes.Where(node => !Inside(node.Id)), start, spawned],
            [.. pair.Connections.Where(edge => !Inside(edge.TargetNodeId)), new(start.Id, spawned.Id, "spawn", "then"),
                new(owner, spawned.Id, InstanceMatrixLowering.PortId, "value")]) { AutoDestroyWhenIdle = false };
    }
}
