using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

// #106 CpuPointAttributes (docs/site/point-sets.md, Colour the points): the Attribute Graph's card flow
// sphere → Point Attributes (Point Noise into Color) → Point Set Weight (red at least 0.55) → Point Set Output "Patches".
// Sparks are born only on the bright patches and take each point's colour.
public static partial class ParticleSamples
{
    public const string PointAttributesPointSet = "Patches";

    private static GraphSnapshot PointAttributes()
    {
        var root = new Builder();
        root.System(false, 0, 220, 1.2, [1, 1, 1, 1], pointSet: PointAttributesPointSet, name: "Patch sparks", size: .08,
            colorFromPointSet: true);
        root.Comment("CpuPointAttributes · Attribute Graph (Point Attributes) → CPU particles\n" +
            "The Attribute Graph flows from top to bottom: a procedural sphere → Point Attributes → Point Set Weight → Point Set Output Patches. Point Attributes (Edit Graph on its card) gives every point a colour from Point Noise. Point Set Weight keeps the points whose red is at least 0.55, so the sparks are born only on the bright patches and take each point's colour. Change the noise Seed or Frequency to move the patches; double-click the Output card to see the coloured points.\n" +
            "Attribute Graph は上から下へ流れます。球 → Point Attributes → Point Set Weight → Point Set Output「Patches」。Point Attributes（カードの「グラフを編集」）が Point Noise で各点に色を付けます。Point Set Weight が赤が 0.55 以上の点だけを残すので、火花は明るいまだらの上だけに生まれ、点の色になります。ノイズの Seed や Frequency を変えると模様が動きます。Output カードをダブルクリックすると色の付いた点を確認できます。");
        var attributes = new Builder();
        var mesh = attributes.Add("ProceduralModel", "Sphere", ("proceduralState", "proceduralState",
            ProceduralResourceSchema.Encode(new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 48, SegmentsV = 24 })));
        var colour = attributes.AddChild(PointSetTable.AttributesKind, "Noise colour", NoiseColourGraph());
        var weight = attributes.Add(PointSetTable.WeightKind, "Bright patches only", ("attribute", "string", "Color"), ("lane", "string", "x"),
            ("low", "float", .55), ("high", "float", .55));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", PointAttributesPointSet));
        attributes.Wire(mesh, colour, "value", "value");
        attributes.Wire(colour, weight, "value", "points");
        attributes.Wire(weight, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return root.Graph;
    }

    // Point Noise into red and green, blue and alpha 1: soft blue-white patches.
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
        graph.Wire(toColor, output, "color", "value");
        return graph.Graph;
    }
}
