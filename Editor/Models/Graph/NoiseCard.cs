namespace LiberaFx.Models.Graph;

/// <summary>
/// #357: what the Noise card knows about its kinds: which values belong to one, what it changes to stay tileable, and the
/// presets (docs/design/procedural-textures-2.md, section 3). The kinds themselves are <see cref="ProceduralResourceSchema.PixelMode"/>.
/// </summary>
public static class NoiseCard
{
    public const string Kind = "ImageNoise", CurlKind = "ImageCurlNoise", KindParameter = "noise", StretchParameter = "stretch";
    /// <summary>The kinds as the shader counts them (PixelNoise.lsl); the last two are made from other steps.</summary>
    public const int Value = 1, Simplex = 3, WorleyF1 = 4, VoronoiBorders = 7, Gabor = 8, Fbm = 9, Turbulence = 10, Ridged = 11, VoronoiCells = 12, Blue = 13;
    /// <summary>The kinds in the order of the picture list.</summary>
    public static IReadOnlyList<string> Kinds => GraphNodeDefinition.Find(new(Kind))!.Parameters
        .Single(parameter => parameter.Id == KindParameter).Editor!.Choices!.Select(choice => choice.Value).ToArray();

    public static bool Has(uint kind) => kind is ProceduralResourceSchema.NoiseKind or ProceduralResourceSchema.CurlNoiseKind;

    /// <summary>Whether a value does something with the node's other choices. One that does not is not shown and is no pin.</summary>
    public static bool Uses(ProceduralPixelOperation op, int value) => !Has(op.Kind) || value switch
    {
        1 => op.Stretch,
        4 or 5 => op.Kind == ProceduralResourceSchema.CurlNoiseKind || op.Mode is Fbm or Turbulence or Ridged,
        6 => op.Mode is >= WorleyF1 and < VoronoiBorders or VoronoiCells,
        8 or 9 or 10 => op.Mode == Gabor,
        _ => true
    };

    /// <summary>A half goes away from 0, as in the program (LiberaFormulaRound): a value and a wire with the same number draw the same.</summary>
    public static float Rounded(float value) => MathF.Round(value, MidpointRounding.AwayFromZero);

    /// <summary>The Scale that is drawn: whole, 1 or more, and what the kind needs to tile.</summary>
    public static (int Across, int Up) DrawnScale(ProceduralPixelOperation op)
    {
        static int Whole(float value) => (int)Math.Clamp(Rounded(value), 1, 4096);
        var (across, up) = (Whole(op.Values[0]), Whole(op.Values[op.Stretch ? 1 : 0]));
        if (op.Kind != ProceduralResourceSchema.NoiseKind) return (across, up);
        // The rows of Simplex are half a corner apart, so an odd number of them does not meet.
        if (op.Mode == Simplex && up % 2 != 0) return (across == up ? across + 1 : across, up + 1);
        return op.Mode == Blue ? (BlueNoise.Grains(across), BlueNoise.Grains(up)) : (across, up);
    }

    /// <summary>Texts of the card about this node: translation keys below "PictureNodes." with their numbers.</summary>
    /// <param name="resolution">The pixels of the picture, or null where it is drawn at any size.</param>
    public static IEnumerable<(string Key, object[] Numbers)> Notes(ProceduralPixelOperation op, int? resolution)
    {
        if (!Has(op.Kind)) yield break;
        var (across, up) = DrawnScale(op);
        if (op.Kind == ProceduralResourceSchema.NoiseKind && op.Mode is Simplex or Blue && (across != op.Values[0] || up != op.Values[op.Stretch ? 1 : 0]))
            yield return (op.Mode == Simplex ? "NoiseNote.Simplex" : "NoiseNote.Blue", across == up ? [across] : [$"{across} × {up}"]);
        if (resolution is not { } pixels || !Uses(op, 4)) yield break;
        // Turned layers are the square root of 5 finer each, doubled ones twice as fine.
        var finer = across == up ? Math.Sqrt(5) : 2;
        var useful = 1 + (int)Math.Floor(Math.Log(Math.Max(1.0, pixels / (double)Math.Min(across, up)), finer));
        if (op.Values[4] > useful) yield return ("NoiseNote.Octaves", [useful]);
    }
}
