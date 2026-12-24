namespace LiberaFx.Converter.Gpu;

/// <summary>
/// World Field reads in GPU programs (#82 W6-1). <c>worldField("Pull:force", position)</c> reads an
/// output of a Field from the effect's Field Graph, like the CPU World Field node. The output
/// selectors match the native op (influence 0 … capture order 19, velocity 20, color 23, channels 27, density 31, temperature 32); Direction,
/// Nearest Point, Force, Tangent and Velocity are Float3, Color and Channels Float4, the rest Float. Positions and results are in simulation space.
/// </summary>
public static class GpuWorldFields
{
    public static IReadOnlyDictionary<string, int> Outputs { get; } = new Dictionary<string, int>(StringComparer.Ordinal)
    {
        ["influence"] = 0, ["inside"] = 1, ["distance"] = 2, ["count"] = 3, ["direction"] = 4, ["nearest"] = 7,
        ["force"] = 10, ["along"] = 13, ["tangent"] = 14, ["captured"] = 17, ["sinceCaptured"] = 18, ["captureOrder"] = 19,
        ["velocity"] = 20, ["color"] = 23, ["channels"] = 27, ["density"] = 31, ["temperature"] = 32
    };

    /// <summary>What a fluid publishes: the outputs of <see cref="Outputs"/> that its own editor lists.</summary>
    public static IReadOnlyList<string> Fluid { get; } = ["velocity", "density", "temperature"];

    public static bool IsVector(int selector) => selector is 4 or 7 or 10 or 14 or 20;
    // color (#103): the nearest point's carried colour; channels (#100): the nearest external shape's channels. Float4.
    public static GpuType Type(int selector) => selector is 23 or 27 ? GpuType.Float4 : IsVector(selector) ? GpuType.Float3 : GpuType.Float;

    /// <summary>Splits "Field:output" (output defaults to influence).</summary>
    public static bool TryParse(string text, out string field, out int selector)
    {
        var colon = text.LastIndexOf(':');
        field = (colon < 0 ? text : text[..colon]).Trim();
        var output = colon < 0 ? "influence" : text[(colon + 1)..].Trim();
        selector = Outputs.TryGetValue(output, out var found) ? found : -1;
        return field.Length > 0 && selector >= 0;
    }

    public static string Format(string field, int selector) =>
        selector == 0 ? field : field + ":" + Outputs.First(pair => pair.Value == selector).Key;

    /// <summary>Distinct Field names a program reads, in first-use order (the default Field table).</summary>
    public static IReadOnlyList<string> Used(GpuProgram program) =>
        program.Kernels.SelectMany(kernel => kernel.Nodes).Where(node => node.Op == GpuOp.WorldField && node.Resource is not null)
            .Select(node => node.Resource!).Distinct(StringComparer.Ordinal).ToArray();

    internal static int Index(IReadOnlyList<string> table, string field)
    {
        for (var index = 0; index < table.Count; ++index)
            if (string.Equals(table[index], field, StringComparison.Ordinal)) return index;
        throw new InvalidOperationException($"World Field '{field}' is not in the effect's Field table.");
    }
}
