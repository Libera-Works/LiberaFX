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

    /// <summary>
    /// #356: the same ball, green while its material reads the right picture from each of its textures and red elsewhere. Texture k is (k + 1) / 16 everywhere and
    /// counts k + 1 times, so two that change places, or one that is white, change the sum. One texture is on two pins, and the pins of the first ball go up to the last one.
    /// </summary>
    public static readonly string[] TextureNames = ["TexturesBall5", "TexturesBall12"];
    public static GraphSnapshot CreateTextures(string name) => name == TextureNames[0] ? CreateTextures([0, 3, 7, 12, 31], 20) : CreateTextures([.. Enumerable.Range(0, 12)], 12);

    /// <param name="slots">The pin of each texture.</param>
    /// <param name="again">Another pin, with the first texture.</param>
    public static GraphSnapshot CreateTextures(int[] slots, int? again = null)
    {
        var operations = new List<ProceduralPixelOperation>();
        uint Operation(uint kind, uint a, uint b, params float[] values)
        {
            var op = ProceduralResourceSchema.CreatePixel(kind, a) with { InputB = b };
            values.CopyTo(op.Values, 0);
            operations.Add(op);
            return (uint)operations.Count;
        }
        var (sum, right) = (Operation(1, 0, 0, 0, 0, 0, 0), 0f);
        foreach (var (slot, k) in slots.Select((slot, k) => (slot, k)).Concat(again is { } other ? [(other, 0)] : []))
        {
            var weight = Operation(1, 0, 0, k + 1, k + 1, k + 1, k + 1);
            sum = Operation(17, sum, Operation(18, Operation(30, 0, 0, slot), weight));
            right += (k + 1) * (k + 1) / 16f;
        }
        var wrong = Operation(25, Operation(18, Operation(26, sum, 0, right - .03f, right - .02f), Operation(25, Operation(26, sum, 0, right + .02f, right + .03f), 0)), 0);
        var green = Operation(25, wrong, 0);
        var (none, one) = (Operation(1, 0, 0, 0, 0, 0, 0), Operation(1, 0, 0, 1, 1, 1, 1));
        var colour = Operation(42, wrong, green, none, one);
        var ball = Create(ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "opaque", Emission = 1, DoubleSided = true, OutputRegister = colour, Operations = [.. operations]
        });
        var material = ball.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").Id;
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralTexture");
        GraphNodeSnapshot[] textures = [.. slots.Select((_, k) =>
        {
            var value = ProceduralResourceSchema.CreatePixel(1, 0);
            new[] { (k + 1) / 16f, (k + 1) / 16f, (k + 1) / 16f, 1 }.CopyTo(value.Values, 0);
            return ProceduralGraph.WithRecipe(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Picture " + (k + 1), -400, 120 * k, definition.PortType, definition.PortCategory),
                ProceduralResourceSchema.Default("ProceduralTexture") with { Resolution = 16, Operations = [value], OutputRegister = 1 });
        })];
        return ball with
        {
            Nodes = [.. ball.Nodes, .. textures],
            Connections = [.. ball.Connections, .. slots.Select((slot, k) => new GraphConnectionSnapshot(textures[k].Id, material, "texture" + slot, "value")),
                .. again is { } pin ? [new GraphConnectionSnapshot(textures[0].Id, material, "texture" + pin, "value")] : Array.Empty<GraphConnectionSnapshot>()]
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
