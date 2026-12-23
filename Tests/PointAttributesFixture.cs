using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Services.Samples.ParticleSamples;

// The Point Attributes card of the sample CpuPointAttributes until #368: Point Noise into red and green, blue and alpha 1.
// The engine tests check these numbers (gpu-point-set-attributes.lfxp).
internal static class PointAttributesFixture
{
    internal static GraphNodeSnapshot Card()
    {
        var graph = new Builder();
        return graph.Node(graph.AddChild(PointSetTable.AttributesKind, "Noise colour", NoiseColourGraph()));
    }

    private static GraphSnapshot NoiseColourGraph()
    {
        var owner = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.AttributesKind))!;
        var graph = new Builder();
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
