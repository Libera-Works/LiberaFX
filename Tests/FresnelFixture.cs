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

    /// <summary>
    /// #490: the same ball, red where the normal's X in the axes of the world is above 0.3, green where its Y is and blue where its Z is. The colour of a pixel follows
    /// from the place where its ray meets the ball, however the owner is turned or mirrored, so the engines need no table.
    /// </summary>
    public const string NormalName = "SurfaceNormalBall";
    /// <summary>The same with the axes of the camera that draws: right and up in the picture, and towards the viewer.</summary>
    public const string CameraNormalName = "SurfaceNormalBallCamera";
    public static ProceduralRecipe NormalMaterial(bool camera = false)
    {
        var above = ProceduralResourceSchema.CreatePixel(26, 1);
        (above.Values[0], above.Values[1]) = (.3f - 1e-4f, .3f + 1e-4f);
        return ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "opaque", Emission = 1, DoubleSided = true, OutputRegister = 2,
            Operations = [ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.SurfaceNormalKind, 0) with { Mode = camera ? 1 : 0 }, above]
        };
    }

    /// <summary>
    /// The ball of <see cref="NormalName"/> with a wire in the Normal slot. Picture: it leans everywhere the same way, by (0.6, 0.3) along U and V. World direction: the
    /// surface's own normal with its axes changed round, (y, z, x), so every direction of the world is on the ball. In both a normal that would point away from the
    /// camera stops at the rim.
    /// </summary>
    public const string BentName = "BentNormalBall", BentWorldName = "BentNormalBallWorld";
    public static ProceduralRecipe BentMaterial(bool world)
    {
        ProceduralPixelOperation Operation(uint kind, uint a, params float[] values)
        {
            var op = ProceduralResourceSchema.CreatePixel(kind, a);
            values.CopyTo(op.Values, 0);
            return op;
        }
        var above = Operation(26, 3, .3f - 1e-4f, .3f + 1e-4f);
        return ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "opaque", Emission = 1, DoubleSided = true, OutputRegister = 4, NormalRegister = 2, NormalInWorld = world,
            Operations = [Operation(ProceduralResourceSchema.SurfaceNormalKind, 0), world ? Operation(ProceduralResourceSchema.MaskKind, 1, 1, 2, 0, 3) : Operation(1, 0, .8f, .65f, .8708f, 1),
                Operation(ProceduralResourceSchema.SurfaceNormalKind, 0), above]
        };
    }

    public static GraphSnapshot Create() => Create(Material());
    public static GraphSnapshot Create(ProceduralRecipe material)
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
                "ProceduralMaterial" => ProceduralGraph.WithRecipe(node with { ChildGraph = null }, material),
                _ => node
            })]
        };
    }
}
