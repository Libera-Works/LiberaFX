using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;

/// <summary>
/// #405: an effect that checks the Distance to Lines step where it is drawn. The distances that Core gives along a row and a column of the picture stand in
/// Color Ramps; a baked texture calculates them again, with sharp and with round corners. It is green where they are the same and red where one is not.
/// </summary>
internal static class LineDistanceFixture
{
    public const string Name = "LineDistances";
    private const float Across = .47f;
    private const int Steps = 512;

    /// <summary>A bolt with a branch, a closed frame and a line that lights less far, in three sets.</summary>
    public static readonly PictureLineStrip[] Strips =
    [
        new([new(.3f, .02f, .07f), new(.62f, .3f, .06f), new(.4f, .41f, .05f), new(.66f, .72f, .04f), new(.55f, .98f, 0)]),
        new([new(.62f, .3f, .03f, 2), new(.8f, .45f, .02f, 3), new(.92f, .47f, 0, 4)]),
        new([new(.12f, .35f, .02f), new(.3f, .35f, .02f), new(.3f, .6f, .02f), new(.12f, .6f, .02f)], Closed: true, Set: 1),
        new([new(.1f, .9f, .1f), new(.9f, .1f, .02f)], Set: 3)
    ];

    public static void Check()
    {
        Colours(Texture(Strips), out var green, out var red);
        if (green < 16000 || red > 0) throw new InvalidOperationException($"{Name}: Core does not get its own numbers again: {green} green and {red} red pixels.");
        // With one point moved by a hundredth the picture is red in places: the check sees a difference.
        PictureLineStrip[] moved = [Strips[0] with { Points = [.. Strips[0].Points.Select((point, at) => at == 2 ? point with { X = point.X + .01f } : point)] }, .. Strips[1..]];
        Colours(Texture(moved), out _, out red);
        if (red < 200) throw new InvalidOperationException($"{Name}: a moved point is not seen: {red} red pixels.");
    }

    private static void Colours(ProceduralRecipe texture, out int green, out int red)
    {
        var pixels = NoiseKindPictures.Render(texture, 128).Pixels; // blue, green, red, alpha
        (green, red) = (0, 0);
        for (var i = 0; i < pixels.Length; i += 4)
        {
            if (pixels[i + 1] > 250 && pixels[i + 2] < 5) ++green;
            if (pixels[i + 2] > 50) ++red;
        }
    }

    public static GraphSnapshot Create()
    {
        var sample = ProceduralSamples.Create("Slash");
        return sample with
        {
            Nodes = [.. sample.Nodes.Select(node => ProceduralResourceSchema.Name(node.Kind) switch
            {
                "ProceduralModel" => ProceduralGraph.WithRecipe(node with { ChildGraph = null },
                    new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Box"), Size = [2, 2, 2] }),
                "ProceduralTexture" => ProceduralGraph.WithRecipe(node with { ChildGraph = null }, Texture(Strips)),
                "ProceduralMaterial" => ProceduralGraph.WithRecipe(node with { ChildGraph = null }, ProceduralResourceSchema.Default("ProceduralMaterial") with
                    { Blend = "opaque", Emission = 1, Operations = [ProceduralResourceSchema.CreatePixel(30, 0)], OutputRegister = 1 }),
                _ => node
            })]
        };
    }

    private static ProceduralRecipe Texture(PictureLineStrip[] strips)
    {
        var operations = new List<ProceduralPixelOperation>();
        uint Add(ProceduralPixelOperation op) { operations.Add(op); return (uint)operations.Count; }
        uint Value(uint kind, uint a, uint b, params float[] values)
        {
            var op = ProceduralResourceSchema.CreatePixel(kind, a) with { InputB = b };
            values.CopyTo(op.Values, 0);
            return Add(op);
        }
        var worst = 0u;
        for (var corners = 0; corners < 2; ++corners)
            for (var axis = 0; axis < 2; ++axis)
            {
                ProceduralPixelOperation Lines(PictureLineStrip[] of, uint uv) => ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.LinesKind, uv) with { Mode = corners, Strips = of };
                // All pixels of a column (a row) stand on one place of the other direction.
                var place = Value(3, 0, 0, axis == 0 ? 1 : 0, axis == 0 ? 0 : 1, axis == 0 ? 0 : Across - .5f, axis == 0 ? Across - .5f : 0, 0, .5f, .5f);
                var got = PixelSource.Of(Add(Lines(strips, place)), LineStripsParameter.Sets);
                var expected = Expected(Lines(Strips, 0), axis);
                var ramp = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.ColorRampKind, Value(28, 0, 0, axis));
                var wanted = Add(PictureColorRamp.Write(ramp, expected, Array.IndexOf(ProceduralResourceSchema.PixelMode(ProceduralResourceSchema.ColorRampKind)!.Value.Names, "linear")));
                var apart = Value(19, got, wanted);
                var square = Value(18, apart, apart);
                // The four distances: the largest difference counts.
                for (var lane = 0; lane < 4; ++lane)
                {
                    var one = Value(28, square, 0, lane);
                    worst = worst == 0 ? one : Value(21, worst, one);
                }
            }
        // Between two of its keys a ramp is straight and a distance bends a little: up to a thousandth of the picture is the same.
        var much = Value(26, worst, 0, 1e-6f, 2e-6f);
        var rest = Value(25, much, 0);
        var (none, full) = (Value(1, 0, 0, 0, 0, 0, 1), Value(1, 0, 0, 1, 1, 1, 1));
        var output = ProceduralResourceSchema.CreatePixel(42, much) with { InputB = rest };
        (output.Values[0], output.Values[1]) = (none, full);
        Add(output);
        return ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [.. operations], OutputRegister = (uint)operations.Count };
    }

    private static PictureColorKey[] Expected(ProceduralPixelOperation lines, int axis)
    {
        var picture = DistanceToLinesTests.Draw(PixelRecipe(lines));
        return [.. Enumerable.Range(0, Steps + 1).Select(step =>
        {
            var along = (float)step / Steps;
            var four = picture(axis == 0 ? along : Across, axis == 0 ? Across : along);
            return new PictureColorKey(along, four[0], four[1], four[2], four[3]);
        })];
    }

    private static ProceduralRecipe PixelRecipe(ProceduralPixelOperation lines) => new() { Operations = [lines], OutputRegister = PixelSource.Of(1, LineStripsParameter.Sets) };
}
