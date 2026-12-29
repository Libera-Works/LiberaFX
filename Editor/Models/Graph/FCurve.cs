using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

public enum CurveInterpolation
{
    Constant,
    Linear,
    Cubic
}

[JsonConverter(typeof(FCurveKeyJsonConverter))]
public sealed record FCurveKey(
    Guid Id,
    double TimeSeconds,
    double Value,
    double InSlope,
    double OutSlope,
    CurveInterpolation Interpolation,
    double InWeight = FCurve.DefaultTangentWeight,
    double OutWeight = FCurve.DefaultTangentWeight);

public sealed class FCurveKeyJsonConverter : JsonConverter<FCurveKey>
{
    private const double LegacyFramesPerSecond = 60;

    public override FCurveKey Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
    {
        using var document = JsonDocument.ParseValue(ref reader);
        var root = document.RootElement;
        var id = GuidValue(root, "Id");
        var value = Number(root, "Value");
        var interpolationElement = Property(root, "Interpolation");
        var interpolation = JsonSerializer.Deserialize<CurveInterpolation>(interpolationElement.GetRawText(), options);
        var hasSeconds = TryNumber(root, "TimeSeconds", out var timeSeconds);
        var legacyFrame = hasSeconds ? 0 : Number(root, "Frame");
        var slopeScale = hasSeconds ? 1 : LegacyFramesPerSecond;
        var inWeight = TryNumber(root, "InWeight", out var parsedInWeight) ? parsedInWeight : FCurve.DefaultTangentWeight;
        var outWeight = TryNumber(root, "OutWeight", out var parsedOutWeight) ? parsedOutWeight : FCurve.DefaultTangentWeight;
        return new FCurveKey(id, hasSeconds ? timeSeconds : legacyFrame / LegacyFramesPerSecond, value,
            Number(root, "InSlope") * slopeScale, Number(root, "OutSlope") * slopeScale, interpolation,
            inWeight, outWeight);
    }

    public override void Write(Utf8JsonWriter writer, FCurveKey value, JsonSerializerOptions options)
    {
        writer.WriteStartObject();
        writer.WriteString("Id", value.Id);
        writer.WriteNumber("TimeSeconds", value.TimeSeconds);
        writer.WriteNumber("Value", value.Value);
        writer.WriteNumber("InSlope", value.InSlope);
        writer.WriteNumber("OutSlope", value.OutSlope);
        writer.WritePropertyName("Interpolation");
        JsonSerializer.Serialize(writer, value.Interpolation, options);
        if (Math.Abs(value.InWeight - FCurve.DefaultTangentWeight) > 1e-9)
        {
            writer.WriteNumber("InWeight", value.InWeight);
        }
        if (Math.Abs(value.OutWeight - FCurve.DefaultTangentWeight) > 1e-9)
        {
            writer.WriteNumber("OutWeight", value.OutWeight);
        }
        writer.WriteEndObject();
    }

    private static Guid GuidValue(JsonElement root, string name)
    {
        var property = Property(root, name);
        return property.ValueKind == JsonValueKind.String && property.TryGetGuid(out var value)
            ? value
            : throw new JsonException($"FCurve {name} must be a GUID.");
    }

    private static double Number(JsonElement root, string name)
    {
        var property = Property(root, name);
        return property.ValueKind == JsonValueKind.Number && property.TryGetDouble(out var value)
            ? value
            : throw new JsonException($"FCurve {name} must be a number.");
    }

    private static bool TryNumber(JsonElement root, string name, out double value)
    {
        if (root.ValueKind == JsonValueKind.Object)
            foreach (var property in root.EnumerateObject())
                if (string.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase) &&
                    property.Value.ValueKind == JsonValueKind.Number && property.Value.TryGetDouble(out value))
                    return true;
        value = 0;
        return false;
    }

    private static JsonElement Property(JsonElement root, string name)
    {
        if (root.ValueKind == JsonValueKind.Object)
            foreach (var property in root.EnumerateObject())
                if (string.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase))
                    return property.Value;
        throw new JsonException($"FCurve {name} is missing.");
    }
}

public sealed record FCurveSnapshot(IReadOnlyList<FCurveKey> Keys)
{
    /// <param name="ignoreIds">The ids of the keys are not in a file (#395), so two copies of one curve may have others.</param>
    public bool SameKeys(FCurveSnapshot other, bool ignoreIds) =>
        ignoreIds ? Keys.Select(key => key with { Id = Guid.Empty }).SequenceEqual(other.Keys.Select(key => key with { Id = Guid.Empty })) : Keys.SequenceEqual(other.Keys);
}

public static class FCurve
{
    public const double DefaultTangentWeight = 1.0 / 3.0;
    public const double SplitPairToleranceSeconds = 5e-4;

    public static FCurveSnapshot CreateDefault() => new([
        new(Guid.NewGuid(), 0, 0, 0, 0, CurveInterpolation.Linear),
        new(Guid.NewGuid(), 1, 1, 0, 0, CurveInterpolation.Linear)
    ]);

    public static void Validate(FCurveSnapshot curve)
    {
        if (curve.Keys is null || curve.Keys.Count > 10000)
        {
            throw new InvalidDataException("The F-Curve has invalid keyframes.");
        }

        var ids = new HashSet<Guid>();
        var previousTime = double.NegativeInfinity;
        foreach (var key in curve.Keys)
        {
            if (key is null || key.Id == Guid.Empty || !ids.Add(key.Id) ||
                !double.IsFinite(key.TimeSeconds) || Math.Abs(key.TimeSeconds) > 1_000_000 ||
                !double.IsFinite(key.Value) || Math.Abs(key.Value) > 1_000_000 ||
                !double.IsFinite(key.InSlope) || Math.Abs(key.InSlope) > 1_000_000 ||
                !double.IsFinite(key.OutSlope) || Math.Abs(key.OutSlope) > 1_000_000 ||
                !double.IsFinite(key.InWeight) || key.InWeight < 0.01 || key.InWeight > 0.99 ||
                !double.IsFinite(key.OutWeight) || key.OutWeight < 0.01 || key.OutWeight > 0.99 ||
                !Enum.IsDefined(key.Interpolation) || key.TimeSeconds <= previousTime)
            {
                throw new InvalidDataException("The F-Curve contains an invalid or overlapping keyframe.");
            }

            previousTime = key.TimeSeconds;
        }
    }

    /// <summary>The curve's value at a time, evaluated by Core (<see cref="CoreCurve"/>, #291).</summary>
    public static double Evaluate(FCurveSnapshot curve, double timeSeconds) => CoreCurve.Of(curve).Evaluate(timeSeconds);

    /// <summary>The keys with each weighted cubic segment split into 16 unweighted cubic segments, as packages hold
    /// them; computed by Core (<see cref="CoreCurve.ExpandWeighted"/>, #291). Authored keys come back as the same
    /// objects; a curve with no weighted segment comes back as it is.</summary>
    public static IReadOnlyList<FCurveKey> ExpandWeightedCurves(IReadOnlyList<FCurveKey> keys) => CoreCurve.ExpandWeighted(keys);
}
