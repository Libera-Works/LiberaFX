using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;

/// <summary>
/// #410: a ball of 2 m around the effect that is red where Fresnel with exponent 1 is above 0.4 and green elsewhere. How much of the ball is red follows from
/// the camera alone, so the engines need no table: 0.36 with an orthographic camera, 0.503 with a perspective one that is 1.5 m from its middle, and nothing with
/// the camera in its middle, where every back face is looked at straight.
/// </summary>
internal static class FresnelFixture
{
    public const string Name = "FresnelBall";
    private const float Threshold = .4f;

    public static ProceduralRecipe Material()
    {
        ProceduralPixelOperation Operation(uint kind, uint a, uint b, params float[] values)
        {
            var op = ProceduralResourceSchema.CreatePixel(kind, a) with { InputB = b };
            values.CopyTo(op.Values, 0);
            return op;
        }
        // Red, green, no blue, opaque.
        var colour = Operation(42, 2, 3);
        (colour.Values[0], colour.Values[1]) = (4, 5);
        return ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "opaque", Emission = 1, DoubleSided = true, OutputRegister = 6,
            Operations = [Operation(ProceduralResourceSchema.FresnelKind, 0, 0, 1), Operation(26, 1, 0, Threshold - 1e-4f, Threshold + 1e-4f), Operation(25, 2, 0),
                Operation(1, 0, 0, 0, 0, 0, 0), Operation(1, 0, 0, 1, 1, 1, 1), colour]
        };
    }

    public static GraphSnapshot Create()
    {
        var sample = ProceduralSamples.Create("Slash");
        // The ball's material reads no texture, so it has no input for the sample's.
        var texture = sample.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture").Id;
        return sample with
        {
            Connections = [.. sample.Connections.Where(wire => wire.SourceNodeId != texture && wire.TargetNodeId != texture)],
            Nodes = [.. sample.Nodes.Where(node => node.Id != texture).Select(node => ProceduralResourceSchema.Name(node.Kind) switch
            {
                "ProceduralModel" => ProceduralGraph.WithRecipe(node with { ChildGraph = null },
                    new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Sphere"), Size = [2, 2, 2], SegmentsU = 128, SegmentsV = 64 }),
                "ProceduralMaterial" => ProceduralGraph.WithRecipe(node with { ChildGraph = null }, Material()),
                _ => node
            })]
        };
    }
}
