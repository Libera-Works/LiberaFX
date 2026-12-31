namespace LiberaFx.Converter.Gpu;

/// <summary>
/// What a read of a World Field may meet, one bit for each branch of LiberaWorldFieldEvaluate (Core/Shared/Shaders/WorldField/WorldField.lsl). A row of an effect's Field table
/// has its kind from the package for good: the scene fills a row that collects (shapes, particles, fluids, what other effects publish), but it never adds a row or changes a kind.
/// </summary>
[Flags]
public enum GpuFieldKinds : uint
{
    None = 0, Ribbon = 1, Points = 2, Published = 4, Shapes = 8, Procedural = 16, Simulation = 32, Sdf = 64, Fluid = 128, Composite = 256, Carry = 512,
    /// <summary>Also what is not known: the whole function stays.</summary>
    All = 1023
}

/// <summary>The function of the World Fields without the kinds that a program never meets. Its text for the kinds that stay is the shipped one.</summary>
internal static class GpuFieldShader
{
    // The whole condition of a branch, so that a kind that is not here simply stays.
    private static readonly (GpuFieldKinds Kinds, string Text, string Without)[] Parts =
    [
        (GpuFieldKinds.Ribbon, "if (kind == 1u && shape == 1u)", "if (false)"),
        (GpuFieldKinds.Points, "else if (kind == 1u && count > 0u)", "else if (false)"),
        (GpuFieldKinds.Published, "else if (kind == 2u || kind == 3u)", "else if (false)"),
        (GpuFieldKinds.Shapes, "else if (kind == 4u)", "else if (false)"),
        (GpuFieldKinds.Procedural, "else if (kind == 6u)", "else if (false)"),
        (GpuFieldKinds.Simulation, "else if (kind == 7u)", "else if (false)"),
        (GpuFieldKinds.Sdf, "else if (kind == 9u)", "else if (false)"),
        (GpuFieldKinds.Fluid, "else if (kind == 8u)", "else if (false)"),
        (GpuFieldKinds.Ribbon | GpuFieldKinds.Points, "if (kind == 1u && (flags & 4u) != 0u)", "if (false)"),
        (GpuFieldKinds.Composite, "bool composite = LiberaWorldFieldWord(d LIBERA_CONTEXT_ARGS) == 5u;", "bool composite = false;"),
        (GpuFieldKinds.Carry, "uint carry = composite ? min(LiberaWorldFieldWord(d + 7u LIBERA_CONTEXT_ARGS), steps) : 0u;", "uint carry = 0u;")
    ];

    public static string With(string source, GpuFieldKinds kinds)
    {
        foreach (var (part, text, without) in Parts)
        {
            // Also for a kind that stays: the table and the shader may not drift apart unseen.
            var at = source.IndexOf(text, StringComparison.Ordinal);
            if (at < 0 || source.IndexOf(text, at + 1, StringComparison.Ordinal) >= 0) throw new InvalidDataException($"WorldField.lsl does not have once: {text}");
            if ((kinds & part) == 0) source = source[..at] + without + source[(at + text.Length)..];
        }
        return source;
    }
}
