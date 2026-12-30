using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #270: whether F-Curves become tables (<see cref="FCurveLut"/>) and at what resolution and precision. The effect
/// sets the defaults (root Advanced settings); a Scalar F-Curve node may override each one in its own Advanced
/// parameters (<see cref="ModeParameterId"/>, <see cref="SamplesParameterId"/>, <see cref="BitsParameterId"/>).
/// </summary>
public sealed record CurveLutSettings(bool Enabled = true, int Samples = FCurveLut.DefaultSamples, int Bits = FCurveLut.DefaultBits)
{
    public const string ModeParameterId = "lut";
    public const string SamplesParameterId = "lutSamples";
    public const string BitsParameterId = "lutBits";

    public static CurveLutSettings Default { get; } = new();

    private static readonly AsyncLocal<CurveLutSettings?> CurrentValue = new();

    /// <summary>The effect's defaults while a package compiles (<see cref="Use"/>); otherwise <see cref="Default"/>.</summary>
    public static CurveLutSettings Current => CurrentValue.Value ?? Default;

    /// <summary>Makes <paramref name="settings"/> (null: <see cref="Default"/>) the effect defaults until the returned scope is disposed.</summary>
    public static IDisposable Use(CurveLutSettings? settings)
    {
        var previous = CurrentValue.Value;
        CurrentValue.Value = settings ?? Default;
        // GPU particle F-Curves always bake a table, at the effect's resolution and precision.
        var gpu = LiberaFx.Converter.Gpu.GpuCurveTable.UseResolution((settings ?? Default).Samples, (settings ?? Default).Bits);
        return new Scope(() =>
        {
            gpu.Dispose();
            CurrentValue.Value = previous;
        });
    }

    public void Validate()
    {
        if (Samples < FCurveLut.MinSamples || Samples > FCurveLut.MaxSamples)
            throw new InvalidDataException($"F-Curve table samples must be {FCurveLut.MinSamples}-{FCurveLut.MaxSamples}.");
        if (!FCurveLut.ValidBits(Bits)) throw new InvalidDataException("F-Curve table precision must be 8, 16 or 24 bits.");
    }

    /// <summary>The settings for <paramref name="node"/>: these defaults with the node's own overrides applied.</summary>
    public CurveLutSettings For(GraphNodeSnapshot node) => For(node.Parameters, node.Name);

    /// <summary>The settings for a node with <paramref name="parameters"/>, named <paramref name="name"/> in errors.</summary>
    public CurveLutSettings For(IReadOnlyList<NodeParameterSnapshot>? parameters, string name)
    {
        var result = this;
        if (Text(parameters, ModeParameterId) is { } mode)
            result = mode switch
            {
                "" => result,
                "on" => result with { Enabled = true },
                "off" => result with { Enabled = false },
                _ => throw new InvalidDataException($"Node '{name}' has an invalid F-Curve table setting.")
            };
        if (Number(parameters, SamplesParameterId) is { } samples && samples != 0) result = result with { Samples = samples };
        if (Text(parameters, BitsParameterId) is { Length: > 0 } bits)
            result = result with
            {
                Bits = int.TryParse(bits, out var parsed) ? parsed
                    : throw new InvalidDataException($"Node '{name}' has an invalid F-Curve table precision.")
            };
        result.Validate();
        return result;
    }

    private static string? Text(IReadOnlyList<NodeParameterSnapshot>? parameters, string id) =>
        parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() : null;

    private static int? Number(IReadOnlyList<NodeParameterSnapshot>? parameters, string id) =>
        parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value
            ? value.GetInt32() : null;

    private sealed class Scope(Action restore) : IDisposable
    {
        public void Dispose() => restore();
    }
}
