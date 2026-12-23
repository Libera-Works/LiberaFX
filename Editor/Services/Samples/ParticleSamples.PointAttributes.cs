using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #106 CpuPointAttributes (docs/site/point-sets.md, Colour the points): the Attribute Graph's card flow
// sphere → Point Attributes (Point Noise into Color) → Point Set Weight (alpha at least 0.55) → Point Set Output "Patches".
// Sparks are born only on the patches and take each point's colour.
public static partial class ParticleSamples
{
    public const string PointAttributesPointSet = "Patches";

    private static GraphSnapshot PointAttributes()
    {
        var root = new Builder();
        // Many that stay near the surface, so that one sees the patches.
        root.System(false, 0, 1500, 2, [1, 1, 1, 1], pointSet: PointAttributesPointSet, name: "Patch sparks", size: .045,
            colorFromPointSet: true, outward: .1, fall: 0);
        root.Comment("CpuPointAttributes · Attribute Graph (Point Attributes) → CPU particles\n" +
            "The Attribute Graph flows from top to bottom: a procedural sphere → Point Attributes → Point Set Weight → Point Set Output Patches. Point Attributes (Edit Graph on its card) works out a colour for every point from two Point Noises: Hue picks orange or blue, and Patches goes into alpha. Point Set Weight keeps the points whose alpha is at least 0.55, so the sparks are born only on the patches and take each point's colour. Change the noise Seed or Frequency to move the patches; double-click the Output card to see the coloured points.\n" +
            "Attribute Graph は上から下へ流れます。球 → Point Attributes → Point Set Weight → Point Set Output「Patches」。Point Attributes（カードの「グラフを編集」）が 2 つの Point Noise で各点の色を決めます。Hue がオレンジか青かを選び、Patches がアルファに入ります。Point Set Weight がアルファ 0.55 以上の点だけを残すので、火花はまだらの上だけに生まれ、点の色になります。ノイズの Seed や Frequency を変えると模様が動きます。Output カードをダブルクリックすると色の付いた点を確認できます。");
        var attributes = new Builder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 48, SegmentsV = 24 });
        var colour = attributes.AddChild(PointSetTable.AttributesKind, "Noise colour", NoiseColourGraph());
        var weight = attributes.Add(PointSetTable.WeightKind, "Patches only", ("attribute", "string", "Color"), ("lane", "string", "w"),
            ("low", "float", .55), ("high", "float", .55));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", PointAttributesPointSet));
        attributes.Wire(mesh, colour, "value", "value");
        attributes.Wire(colour, weight, "value", "points");
        attributes.Wire(weight, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return root.Graph;
    }

    // Two noises: Patches goes into alpha, where the Point Set Weight reads it, and Hue picks orange or blue.
    private static GraphSnapshot NoiseColourGraph()
    {
        var owner = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.AttributesKind))!;
        var graph = new Builder();
        var patches = graph.Add(PointAttributeCompilation.NoiseKind, "Patches", ("frequency", "float", 1.2), ("octaves", "int", 3), ("seed", "int", 7));
        var hue = graph.Add(PointAttributeCompilation.NoiseKind, "Hue", ("frequency", "float", .7), ("octaves", "int", 1), ("seed", "int", 3));
        var side = graph.Add("Smoothstep", "One or the other", ("b", "float", .47), ("c", "float", .53));
        var blend = graph.Add("LerpVector3", "Orange or blue", ("a", "vector3", new[] { 1, .3, .03 }), ("b", "vector3", new[] { .05, .4, 1 }));
        var lanes = graph.Add("BreakVector3", "Red, green, blue");
        var compose = graph.Add("ComposeVector4", "Colour and patches");
        var toColor = graph.Add("Vector4ToColor", "To colour");
        var output = graph.Add(RenderGraphSchema.OutputKind, "Render Output", (RenderGraphSchema.RendererTypeParameter, "string", owner.TypeId.ToString("D")));
        graph.Wire(hue, side, "a", "value");
        graph.Wire(side, blend, "c", "value");
        graph.Wire(blend, lanes, "a", "value");
        graph.Wire(lanes, compose, "r", "x");
        graph.Wire(lanes, compose, "g", "y");
        graph.Wire(lanes, compose, "b", "z");
        graph.Wire(patches, compose, "a", "value");
        graph.Wire(compose, toColor, "a", "value");
        graph.Wire(toColor, output, "color");
        return graph.Graph;
    }
}
