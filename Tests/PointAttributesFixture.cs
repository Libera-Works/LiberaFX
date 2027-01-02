using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static TestGraphs;

// The Point Attributes card of the sample CpuPointAttributes until #368: Point Noise into red and green, blue and alpha 1.
// The engine tests check these numbers (gpu-point-set-attributes.lfxp).
internal static class PointAttributesFixture
{
    /// <summary>
    /// #491: a card that writes only Normal. Up: (0, 2, 0) at every point, which comes out at length 1. Round: the up axis x the Position, which
    /// runs round the axis and has no direction on it. Nothing: (0, 0, 0), so that every point keeps its own.
    /// </summary>
    internal enum Normals { Up, Round, Nothing }

    internal static GraphNodeSnapshot Card(Normals normals)
    {
        var owner = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.AttributesKind))!;
        var rule = new GraphBuilder();
        var output = rule.Add(RenderGraphSchema.OutputKind, "Render Output", (RenderGraphSchema.RendererTypeParameter, "string", owner.TypeId.ToString("D")));
        var axis = rule.Add("FloatX3", "Axis", ("value", "vector3", new[] { 0d, normals == Normals.Nothing ? 0d : 2d, 0d }));
        if (normals == Normals.Round)
        {
            var point = rule.Add(PointAttributeCompilation.PointKind, "This point");
            var cross = rule.Add("CrossVector3", "Round the axis");
            rule.Wire(axis, cross, "a");
            rule.Wire(point, cross, "b", "position");
            rule.Wire(cross, output, "normal", "value");
        }
        else rule.Wire(axis, output, "normal");
        var graph = new GraphBuilder();
        return graph.Node(graph.AddChild(PointSetTable.AttributesKind, $"Normal {normals}", rule.Graph));
    }

    internal static GraphNodeSnapshot Card()
    {
        var graph = new GraphBuilder();
        return graph.Node(graph.AddChild(PointSetTable.AttributesKind, "Noise colour", NoiseColourGraph()));
    }

    private static GraphSnapshot NoiseColourGraph()
    {
        var owner = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.AttributesKind))!;
        var graph = new GraphBuilder();
        var noise = graph.Add(PointAttributeCompilation.NoiseKind, "Point Noise", ("frequency", "float", 1.2), ("octaves", "int", 3), ("seed", "int", 7));
        var compose = graph.Add("ComposeVector4", "Noise to RGBA", ("b", "float", 1d), ("a", "float", 1d));
        var toColor = graph.Add("Vector4ToColor", "To colour");
        var output = graph.Add(RenderGraphSchema.OutputKind, "Render Output", (RenderGraphSchema.RendererTypeParameter, "string", owner.TypeId.ToString("D")));
        graph.Wire(noise, compose, "r", "value");
        graph.Wire(noise, compose, "g", "value");
        graph.Wire(compose, toColor, "a", "value");
        graph.Wire(toColor, output, "color");
        return graph.Graph;
    }
}
