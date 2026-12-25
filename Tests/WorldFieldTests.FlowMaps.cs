using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;

namespace LiberaFx.Tests;

// Flow Maps in Spawnable Groups, for the engines (#455, docs/design/fluid-fields.md). A Flow Map is a fluid that is made once for
// each of its readers, so these fixtures ask what happens when there are many of them and when a reader comes later.
internal static partial class WorldFieldTests
{
    /// <summary>More groups at once than the 16 flat fluids that Godot steps in one effect.</summary>
    internal const int FlowMapGroups = 20;

    /// <summary>One group, started <see cref="FlowMapGroups"/> times at once. Each instance has a Flow Map of the same texture and a
    /// CPU particle that reads it.</summary>
    internal static GraphSnapshot FlowMapInEachGroup()
    {
        var group = Node("SpawnableGroup") with { Name = "Many", ChildGraph = MapReader("ManyLeaf", WithLocalFields(new GraphSnapshot([], []), [FlowMapNode()])) };
        var start = Node("OnStart");
        var each = Node("Sequence", Parameter("outputs", "int", FlowMapGroups));
        return new GraphSnapshot([start, each, group], [new(start.Id, each.Id, "signal", "then"),
            .. Enumerable.Range(0, FlowMapGroups).Select(index => new GraphConnectionSnapshot(each.Id, group.Id, "spawn", "then_" + index))]) { AutoDestroyWhenIdle = false };
    }

    /// <summary>The Flow Map belongs to the effect; its only reader is a CPU particle in a group that ends after 1.5 s, when its particle
    /// dies. The group starts at once and again after 3 s, so for a time nobody reads.</summary>
    internal static GraphSnapshot FlowMapReadAgain()
    {
        var reader = MapReader("AgainLeaf", new GraphSnapshot([], []));
        var group = Node("SpawnableGroup") with
        {
            Name = "Again", ChildGraph = reader with { Nodes = [.. reader.Nodes, Node("LifeTime", Parameter("seconds", "float", .5))] }
        };
        var start = Node("OnStart");
        var each = Node("Sequence", Parameter("outputs", "int", 2));
        var delay = Node("Delay", Parameter("seconds", "float", 3));
        return WithLocalFields(new GraphSnapshot([start, each, delay, group], [new(start.Id, each.Id, "signal", "then"), new(each.Id, group.Id, "spawn", "then_0"),
            new(each.Id, delay.Id, "signal", "then_1"), new(delay.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false }, [FlowMapNode()]);
    }

    private static GraphNodeSnapshot FlowMapNode() => Node(FlowMapFieldSchema.Kind.Value, Parameter("assetPath", "string", FlowMapTexture),
        Parameter("axisU", "int", 0), Parameter("axisV", "int", 1), Parameter("worldMinimum", "vector2", new[] { -1d, -1 }),
        Parameter("worldMaximum", "vector2", new[] { 3d, 3 })) with { Name = "Map" };

    private static GraphSnapshot MapReader(string name, GraphSnapshot graph) =>
        Reader(name, graph, "Map", ("velocity", "x"), ("velocity", "y"), ("velocity", "z"), ("count", null));

    private static void WriteFlowMaps(string directory)
    {
        foreach (var (name, graph) in new[] { ("many", FlowMapInEachGroup()), ("again", FlowMapReadAgain()) })
            File.WriteAllBytes(Path.Combine(directory, $"flow-map-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    /// <summary>A bake whose fastest place is over the largest Scale of the card stops with a message; the largest Scale itself passes.</summary>
    private static void FlowMapBakeLimit(GraphSnapshot live, GraphNodeSnapshot flowMap, string native)
    {
        GraphSnapshot Strong(double push) => EachNode(live, node => node.Parameters?.Any(item => item.Id == "fieldName" && item.Value.ToString() == "Push") == true
            ? node with { Parameters = [.. node.Parameters!.Where(item => item.Id != "strength"), Parameter("strength", "float", push)] } : node);
        Require(Math.Abs(FlowMapBaker.Bake(Strong(FlowMapFieldSchema.MaximumScale), flowMap, native).Scale - FlowMapFieldSchema.MaximumScale) < .1, "The largest Scale bakes.");
        Expect(() => FlowMapBaker.Bake(Strong(2 * FlowMapFieldSchema.MaximumScale), flowMap, native), "more than the 1000 m/s");
    }

    private static GraphSnapshot EachNode(GraphSnapshot graph, Func<GraphNodeSnapshot, GraphNodeSnapshot> change) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => change(node) is var changed && changed.ChildGraph is { } child ? changed with { ChildGraph = EachNode(child, change) } : changed)]
    };
}
