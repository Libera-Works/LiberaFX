using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;

/// <summary>
/// #348: an effect for each kind of tile that checks the Cell value of tiles where it is drawn. The numbers that Core gives in the editor stand in Color Ramps.
/// The material and a texture both calculate the tiles again: the picture is green where they are the same and red where one is not. It goes along a row
/// and a column, from inside the last tile over the first one to the last and over the seam again, with a large seed.
/// </summary>
internal static class TileCellFixture
{
    /// <summary>The names of the effects, in the order of the kinds.</summary>
    public static readonly string[] Names = ["TileCellsHexagons", "TileCellsBricks", "TileCellsTriangles", "TileCellsRhombuses", "TileCellsSphere"];
    private const uint LargeSeed = 4294967291;
    private const float Before = .125f; // how much of the next picture is seen on each side
    private const uint Tiles = ProceduralResourceSchema.TilesKind;

    public static void Check()
    {
        for (var kind = 0; kind < Names.Length; ++kind)
        {
            Colours(Texture(kind, LargeSeed), out var green, out var red);
            if (green < 16000 || red > 0) throw new InvalidOperationException($"{Names[kind]}: Core does not get its own numbers again: {green} green and {red} red pixels.");
            // With another seed the picture is red: the check sees a difference.
            Colours(Texture(kind, LargeSeed - 1), out _, out red);
            if (red < 1000) throw new InvalidOperationException($"{Names[kind]}: a wrong seed is not seen: {red} red pixels.");
        }
    }

    /// <summary>How many pixels of the texture say that the numbers are right, and how many that they are not.</summary>
    internal static void Colours(List<ProceduralPixelOperation> checks, out int green, out int red) => Colours(Texture(checks), out green, out red);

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

    public static GraphSnapshot Create(int kind) => Create(() => Checks(kind, LargeSeed));

    /// <summary>The same effect for other checks: operations whose last one is 0 where the numbers are right, 1 where not.</summary>
    internal static GraphSnapshot Create(Func<List<ProceduralPixelOperation>> checks)
    {
        var sample = ProceduralSamples.Create("Slash");
        // The material's own check, and the texture's over it.
        var material = checks();
        var last = (uint)material.Count;
        material.Add(ProceduralResourceSchema.CreatePixel(30, 0));
        material.Add(ProceduralResourceSchema.CreatePixel(28, last + 1)); // its red
        material.Add(ProceduralResourceSchema.CreatePixel(21, last) with { InputB = last + 2 });
        Finish(material);
        return sample with
        {
            Nodes = [.. sample.Nodes.Select(node => ProceduralResourceSchema.Name(node.Kind) switch
            {
                "ProceduralModel" => ProceduralGraph.WithRecipe(node with { ChildGraph = null }, new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Box"), Size = [1.5f, 1.5f, 1.5f] }),
                "ProceduralTexture" => ProceduralGraph.WithRecipe(node with { ChildGraph = null }, Texture(checks())),
                "ProceduralMaterial" => ProceduralGraph.WithRecipe(node with { ChildGraph = null },
                    ProceduralResourceSchema.Default("ProceduralMaterial") with { Blend = "opaque", Emission = 1, Operations = [.. material], OutputRegister = (uint)material.Count }),
                _ => node
            })]
        };
    }

    private static ProceduralRecipe Texture(int kind, uint seed) => Texture(Checks(kind, seed));

    private static ProceduralRecipe Texture(List<ProceduralPixelOperation> operations)
    {
        Finish(operations);
        return ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [.. operations], OutputRegister = (uint)operations.Count };
    }

    // Red from the last number, green from what is left of 1.
    private static void Finish(List<ProceduralPixelOperation> operations)
    {
        operations.Add(ProceduralResourceSchema.CreatePixel(24, (uint)operations.Count));
        var error = (uint)operations.Count;
        operations.Add(ProceduralResourceSchema.CreatePixel(25, error));
        operations.Add(Grey(0));
        operations.Add(Grey(1));
        operations.Add(ProceduralResourceSchema.CreatePixel(42, error) with { InputB = error + 1, Values = [error + 2, error + 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] });
    }

    private static ProceduralPixelOperation Grey(float value) => ProceduralResourceSchema.CreatePixel(1, 0) with { Values = [value, value, value, 1, 0, 0, 0, 0, 0, 0, 0, 0] };

    // Operations whose last one is 0 where the cell values of tiles with this seed are those of Core with the large seed.
    private static List<ProceduralPixelOperation> Checks(int kind, uint seed)
    {
        var operations = new List<ProceduralPixelOperation>();
        uint Add(ProceduralPixelOperation op) { operations.Add(op); return (uint)operations.Count; }
        var worst = 0u;
        for (var axis = 0; axis < 2; ++axis)
        {
            var tiles = ProceduralResourceSchema.CreatePixel(Tiles, 0) with { Mode = kind };
            tiles.Values[0] = tiles.Values[1] = kind == TileCard.Sphere ? 15 : 4;
            const float across = .3f;
            var expected = Expected(tiles with { Seed = LargeSeed }, axis, across);
            float[] move = axis == 0 ? [1 + 2 * Before, 0, 0, across - .5f, 0, .5f, .5f, 0, 0, 0, 0, 0] : [0, 1 + 2 * Before, across - .5f, 0, 0, .5f, .5f, 0, 0, 0, 0, 0];
            var place = Add(ProceduralResourceSchema.CreatePixel(3, 0) with { Values = move });
            var row = Add(tiles with { InputA = place, Seed = seed });
            var along = Add(ProceduralResourceSchema.CreatePixel(28, 0) with { Values = [axis, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] });
            var ramp = ProceduralResourceSchema.CreatePixel(27, along) with { Mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(27)!.Value.Names, "step") };
            var (first, last) = (expected[0].Value, expected[^1].Value);
            (ramp.Values[0], ramp.Values[1], ramp.Values[2], ramp.Values[3], ramp.Values[4], ramp.Values[5], ramp.Values[6]) = (first, first, first, 1, last, last, last);
            var wanted = Add(ramp with { Keys = [.. expected[1..].Select(key => new PictureColorKey(key.At, key.Value, key.Value, key.Value, 1))] });
            var apart = Add(ProceduralResourceSchema.CreatePixel(19, PixelSource.Of(row, TileCard.CellValue)) with { InputB = wanted });
            var square = Add(ProceduralResourceSchema.CreatePixel(18, apart) with { InputB = apart });
            var much = Add(ProceduralResourceSchema.CreatePixel(26, square) with { Values = [0, 1e-6f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] });
            // Not on the edges, where a rounding decides between two tiles.
            var inside = ProceduralResourceSchema.CreatePixel(26, PixelSource.Of(row, TileCard.Distance));
            (inside.Values[0], inside.Values[1]) = (.05f, .1f);
            var counted = Add(ProceduralResourceSchema.CreatePixel(18, much + 1) with { InputA = much, InputB = Add(inside) });
            worst = worst == 0 ? counted : Add(ProceduralResourceSchema.CreatePixel(21, worst) with { InputB = counted });
        }
        return operations;
    }

    // The cell values that Core gives along the line, each from where its tile begins.
    private static (float At, float Value)[] Expected(ProceduralPixelOperation tiles, int axis, float across)
    {
        var material = NoiseCardTests.Material([tiles], PixelSource.Of(1, TileCard.CellValue));
        float Value(double at)
        {
            var along = (float)(at * (1 + 2 * Before) - Before);
            return NoiseCardTests.At(material, axis == 0 ? along : across, axis == 0 ? across : along)[0];
        }
        const int steps = 400;
        var keys = new List<(float At, float Value)> { (0, Value(0)) };
        for (var i = 1; i <= steps; ++i)
        {
            var (low, high) = ((i - 1d) / steps, (double)i / steps);
            var value = Value(high);
            if (value == keys[^1].Value) continue;
            for (var n = 0; n < 16; ++n)
            {
                var middle = (low + high) / 2;
                if (Value(middle) == keys[^1].Value) low = middle; else high = middle;
            }
            keys.Add(((float)high, value));
        }
        // The first tile beyond the end is the first one, and the last one before the beginning the last.
        var (start, end) = (Before / (1 + 2 * Before), (1 + Before) / (1 + 2 * Before));
        // (A ball ends at its poles: nothing follows above and below.)
        for (var i = 1; i < 8 && (tiles.Mode != TileCard.Sphere || axis == 0); ++i)
        {
            var beyond = Before * i / 8 / (1 + 2 * Before);
            if (Value(end + beyond) != Value(start + beyond) || Value(start - beyond) != Value(end - beyond))
                throw new InvalidOperationException($"The cell value of tiles {tiles.Mode} has a seam along {(axis == 0 ? "a row" : "a column")}.");
        }
        return [.. keys];
    }
}
