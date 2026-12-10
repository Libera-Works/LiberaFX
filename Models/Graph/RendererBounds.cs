using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Bounds per renderer (docs/design/bounds.md, #133). Every renderer card carries boundsMode (Auto: the engine measures
/// the drawn instances; Fixed: the authored box), boundsPadding (metres on every side) and the Fixed box boundsCenter /
/// boundsExtent (half size), in the scope owner's space. GPU renderers are Fixed only (no positions on the CPU).
/// The compiler writes the package's "bounds" next to each renderer entry's "target".
/// </summary>
public static class RendererBounds
{
    public const string ModeParameterId = "boundsMode";
    public const string PaddingParameterId = "boundsPadding";
    public const string CenterParameterId = "boundsCenter";
    public const string ExtentParameterId = "boundsExtent";
    public const string Auto = "Auto";
    public const string Fixed = "Fixed";
    public static readonly IReadOnlyList<string> Modes = [Auto, Fixed];
    public static readonly IReadOnlyList<string> ParameterIds = [ModeParameterId, PaddingParameterId, CenterParameterId, ExtentParameterId];

    public const double CpuPadding = 0.5;
    public const double GpuPadding = 0;
    public const double GpuExtent = 5;

    /// <summary>
    /// A GPU renderer definition: one whose renderer cards are all GPU particle cards. Its positions stay on the GPU,
    /// so it is Fixed only. A renderer that also has CPU or Direct Draw cards (Ribbon Draw) defaults to Auto; drawn by
    /// GPU particles it must be Fixed (a compile error otherwise).
    /// </summary>
    public static bool IsGpuOnly(IReadOnlyDictionary<string, RendererCard> cards) =>
        cards.Count > 0 && cards.Keys.All(context => context == RendererCardContext.GpuParticle);

    /// <summary>The GPU defaults a renderer gets when it is placed in a GPU particle (Fixed, no padding).</summary>
    public static IReadOnlyList<(string Id, JsonElement Value)> GpuDefaults =>
    [
        (ModeParameterId, JsonSerializer.SerializeToElement(Fixed)),
        (PaddingParameterId, JsonSerializer.SerializeToElement(GpuPadding))
    ];

    /// <summary>
    /// The package's "bounds" of a renderer entry. <paramref name="gpu"/>: the renderer is drawn by GPU particles.
    /// Negative padding, a non-positive extent and Auto on GPU are compile errors naming the renderer.
    /// </summary>
    public static RendererBoundsPayload Resolve(GraphNodeSnapshot renderer, bool gpu)
    {
        var definition = GraphNodeDefinition.Find(renderer.Kind);
        JsonElement? Value(string id) =>
            renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: not JsonValueKind.Undefined } value
                ? value : definition?.Parameters.FirstOrDefault(parameter => parameter.Id == id)?.DefaultValue;
        string Name() => $"Renderer '{renderer.Name}' (node {renderer.Id:D})";

        var mode = Value(ModeParameterId) is { ValueKind: JsonValueKind.String } text ? text.GetString() : gpu ? Fixed : Auto;
        if (mode is not (Auto or Fixed))
            throw new InvalidDataException($"{Name()} has bounds mode '{mode}'; use Auto or Fixed.");
        if (gpu && mode == Auto)
            throw new InvalidDataException($"{Name()} is drawn by GPU particles, whose positions the CPU never sees: " +
                "set its bounds to Fixed (a box around the effect) instead of Auto.");
        var padding = Value(PaddingParameterId) is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : gpu ? GpuPadding : CpuPadding;
        if (!double.IsFinite(padding) || padding < 0)
            throw new InvalidDataException($"{Name()} has a bounds padding of {padding}; it must be 0 or more (metres).");
        if (mode == Auto) return new RendererBoundsPayload("auto", padding);
        var center = Vector(Value(CenterParameterId), 0);
        var extent = Vector(Value(ExtentParameterId), GpuExtent);
        if (center.Any(value => !double.IsFinite(value)))
            throw new InvalidDataException($"{Name()} needs a finite bounds center.");
        if (extent.Any(value => !double.IsFinite(value) || value <= 0))
            throw new InvalidDataException($"{Name()} has a bounds extent of [{string.Join(", ", extent)}]; every half size must be more than 0 (metres).");
        return new RendererBoundsPayload("fixed", padding) { Center = center, Extent = extent };
    }

    private static double[] Vector(JsonElement? value, double fallback) =>
        value is { ValueKind: JsonValueKind.Array } array && array.GetArrayLength() == 3 &&
        array.EnumerateArray().All(item => item.ValueKind == JsonValueKind.Number)
            ? array.EnumerateArray().Select(item => item.GetDouble()).ToArray()
            : [fallback, fallback, fallback];
}

/// <summary>A renderer entry's "bounds" in a package (bounds.md §4): metres in the scope owner's effect space.</summary>
public sealed record RendererBoundsPayload(
    [property: JsonPropertyName("mode")] string Mode,
    [property: JsonPropertyName("padding")] double Padding)
{
    [JsonPropertyName("center"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public double[]? Center { get; init; }
    [JsonPropertyName("extent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public double[]? Extent { get; init; }

    /// <summary>The default of a payload record that was not resolved from a node (CPU: Auto, padding 0.5).</summary>
    public static RendererBoundsPayload CpuDefault { get; } = new("auto", RendererBounds.CpuPadding);
    /// <summary>The GPU default: a Fixed 5 m box at the owner, no padding.</summary>
    public static RendererBoundsPayload GpuDefault { get; } = new("fixed", RendererBounds.GpuPadding)
    {
        Center = [0, 0, 0], Extent = [RendererBounds.GpuExtent, RendererBounds.GpuExtent, RendererBounds.GpuExtent]
    };
}
