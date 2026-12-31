namespace LiberaFx.Models.Graph;

/// <summary>
/// #357: the presets of the Noise card. Four are values of the card; the other three also put a few nodes around it.
/// Seed, its pin and Scroll stay as they are.
/// </summary>
public static class NoisePresets
{
    private const uint Smoothstep = 26, Multiply = 18;

    public static IReadOnlyList<string> Ids { get; } = ["clouds", "warpedClouds", "billow", "wisps", "ridges", "stone", "cells"];
    public static bool AddsNodes(string preset) => preset is "warpedClouds" or "wisps" or "stone";
    public static string NameKey(string preset) => "PictureNodes.Preset." + char.ToUpperInvariant(preset[0]) + preset[1..];

    /// <summary>The recipe with the preset on the Noise at <paramref name="index"/>. What read the noise reads the preset's last node.</summary>
    public static ProceduralRecipe Apply(ProceduralRecipe recipe, int index, string preset)
    {
        var noise = recipe.Operations[index];
        if (noise.Kind != ProceduralResourceSchema.NoiseKind) throw new ArgumentException("A noise preset needs a Noise.", nameof(index));
        ProceduralPixelOperation Set(int mode, int scale, int octaves = 4, float gain = .5f, int up = 0)
        {
            var values = (float[])noise.Values.Clone();
            (values[0], values[1], values[4], values[5], values[6]) = (scale, up == 0 ? scale : up, octaves, gain, 0);
            return noise with { Mode = mode, Stretch = up != 0, Values = values };
        }
        // Nodes that the noise gets around it read the same UV and seed. Registers below are counted as if the new nodes
        // before the noise were already there.
        var place = (uint)index;
        ProceduralPixelOperation New(uint kind, uint a, uint b = 0, params (int Index, float Value)[] set)
        {
            var made = ProceduralResourceSchema.CreatePixel(kind, a) with { InputB = b, Seed = noise.Seed };
            foreach (var (at, value) in set) made.Values[at] = value;
            return made;
        }
        ProceduralPixelOperation Flow(int scale) => New(ProceduralResourceSchema.CurlNoiseKind, noise.InputA, noise.InputB, (0, scale), (1, scale), (4, 2));
        // Displace reads its map as a direction (red and green).
        ProceduralPixelOperation Move(uint picture, uint map, float strength) => New(ProceduralResourceSchema.DisplaceKind, picture, map, (0, strength)) with { Mode = 1 };
        ProceduralPixelOperation Contrast(uint source, float lower, float upper) => New(Smoothstep, source, 0, (0, lower), (1, upper));

        return preset switch
        {
            "clouds" => Around(recipe, index, [], Set(Fbm, 3, 6, .55f), []),
            "billow" => Around(recipe, index, [], Set(Turbulence, 3, 5), []),
            "ridges" => Around(recipe, index, [], Set(Ridged, 3, 6), []),
            "cells" => Around(recipe, index, [], Set(NoiseCard.WorleyF1, 5), []),
            "warpedClouds" => Around(recipe, index, [Flow(2)], Set(Fbm, 3, 6, .55f), [Move(place + 2, place + 1, .25f)]),
            "wisps" => Around(recipe, index, [Flow(3)], Set(Ridged, 6, 3, .45f, up: 2),
                [Move(place + 2, place + 1, .15f), Contrast(place + 3, .45f, 1)]),
            "stone" => Around(recipe, index, [Flow(4), New(ProceduralResourceSchema.NoiseKind, noise.InputA, noise.InputB, (0, 4), (1, 4), (4, 6), (5, .6f)) with { Mode = Fbm }],
                Set(NoiseCard.VoronoiBorders, 4),
                [Move(place + 3, place + 1, .06f), Contrast(place + 4, 0, .16f), New(Multiply, place + 5, place + 2)]),
            _ => throw new ArgumentException($"There is no noise preset '{preset}'. There are: {string.Join(", ", Ids)}.", nameof(preset))
        };
    }

    private const int Fbm = NoiseCard.Fbm, Turbulence = NoiseCard.Turbulence, Ridged = NoiseCard.Ridged;

    private static ProceduralRecipe Around(ProceduralRecipe recipe, int index, ProceduralPixelOperation[] before, ProceduralPixelOperation noise, ProceduralPixelOperation[] after)
    {
        // Registers count from 1; the noise's own is index + 1.
        uint Moved(uint row) => row <= index ? row : row + (uint)(before.Length + after.Length);
        // The last added node takes the place of the noise's picture. Its other outputs stay the noise's own.
        uint MovedSource(uint source) => PixelSource.Output(source) > 0 && PixelSource.Row(source) == index + 1 ? PixelSource.Map(source, row => row + (uint)before.Length) : PixelSource.Map(source, Moved);
        return recipe with
        {
            Operations = [.. recipe.Operations[..index], .. before, noise, .. after,
                .. recipe.Operations[(index + 1)..].Select(op => ProceduralResourceSchema.MapPixelWires(op, MovedSource))],
            OutputRegister = MovedSource(recipe.OutputRegister),
            NormalRegister = MovedSource(recipe.NormalRegister),
            Repeat = recipe.Repeat is { } repeat ? repeat with { Start = MovedSource(repeat.Start), Next = MovedSource(repeat.Next) } : null,
            OutputChannels = recipe.OutputChannels?.Select(channel => channel.Register is { } register ? channel with { Register = MovedSource(register) } : channel).ToArray()
        };
    }
}
