using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

public sealed record NodeParameterChoice(string Value, string Name, string? DisplayNameKey = null);
public sealed record NodeParameterEditorDefinition(string Kind, double? Minimum, double? Maximum, double? Step,
    IReadOnlyList<NodeParameterChoice>? Choices = null)
{
    /// <summary>The name of a thing (<see cref="NamedThings"/>) is typed here and not picked from the list of those names.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool Typed { get; init; }
    /// <summary>The control: the kind itself, or for the name of a thing a list. Null: what every value of that type has.</summary>
    [JsonIgnore]
    public string? Control => !NodeRoles.Things.Contains(Kind) ? Kind : Typed ? null : "choices";
}
/// <summary>Enables a parameter while another one equals <see cref="Expected"/> (or, with <see cref="Negate"/>, differs from it).
/// An array <see cref="Expected"/> lists several values: equal to any of them (or, negated, to none).</summary>
public sealed record NodeParameterCondition(string Parameter, JsonElement Expected, bool Negate = false)
{
    public IEnumerable<JsonElement> Values => Expected.ValueKind == JsonValueKind.Array ? Expected.EnumerateArray() : [Expected];
    public bool IsMet(JsonElement value) => Values.Any(expected => JsonElement.DeepEquals(value, expected)) != Negate;
}
public sealed record NodeParameterDefinition(string Id, string Name, string Type, JsonElement DefaultValue)
{
    public string? DisplayNameKey { get; init; }
    /// <summary>What the name does not say: the type, the range, a condition. In the tooltip, not in the row.</summary>
    public string? Hint { get; init; }
    /// <summary>Persisted implementation data, excluded from generic authoring inspectors.</summary>
    public bool Hidden { get; init; }
    public bool Advanced { get; init; }
    /// <summary>A "float" that means a whole number, such as a seed or a count: its box shows 3, not 3.0.</summary>
    public bool Whole { get; init; }
    /// <summary>The help text of the value (node JSON "descriptionKey").</summary>
    public string? DescriptionKey { get; init; }
    /// <summary>The value is the name of a thing that this card makes (node JSON "gives", NodeRoles.Things). Null: it is no such name.</summary>
    public string? Gives { get; init; }
    public NodeParameterEditorDefinition? Editor { get; init; }
    /// <summary>The thing whose name this value takes (<see cref="NamedThings"/>), or null.</summary>
    [JsonIgnore]
    public string? Names => Editor is { } editor && NodeRoles.Things.Contains(editor.Kind) ? editor.Kind : null;
    public NodeParameterCondition? EnabledWhen { get; init; }
}
public sealed record NodeParameterSnapshot(string Id, string Type, JsonElement Value);

/// <summary>
/// The name of an input stands in one row, so it holds only what tells it from the others (and its unit).
/// The type, the range and the like are its hint: "hint" in the node file, the key of the name + ".Hint" in the translations.
/// </summary>
public static class ParameterNames
{
    public const string HintSuffix = ".Hint";

    public static string Full(string name, string? hint) => string.IsNullOrEmpty(hint) ? name : $"{name} ({hint})";
}

public static class NodeParameter
{
    public const string BakedDataType = "bakedData";
    // A baked Field Sequence of up to 48 MiB (base64).
    public const int MaximumBakedDataCharacters = 64 * 1024 * 1024;

    /// <summary>What a card holds that could not be converted (LiberaFx.Conversion.SealedNode), and the text of a line that could not be read
    /// (LiberaFx.Converter.Language.EffectReader.Closed).</summary>
    public const string SealedType = "Json";

    public static bool IsValidValue(string type, JsonElement value)
    {
        if (type == GraphLayers.TagsParameterType) return GraphLayers.IsValidTagsValue(value);
        if (type == "gpuState") return Services.Gpu.GpuParticleEditorService.IsStateValue(value);
        if (type == "proceduralState") return value.ValueKind == JsonValueKind.String &&
            value.GetString()!.Length <= ProceduralResourceSchema.MaximumRecipeCharacters;
        if (type == BakedDataType)
        {
            // #110: a base64 LFBK, #116: the letters of a Text (validated in full at compile); empty means there is none yet.
            if (value.ValueKind != JsonValueKind.String) return false;
            var text = value.GetString()!;
            return text.Length == 0 || (text.Length <= MaximumBakedDataCharacters && text.Length % 4 == 0);
        }
        if (type == "commentImage")
        {
            if (value.ValueKind != JsonValueKind.String) return false;
            var text = value.GetString()!;
            if (text.Length == 0) return true;
            if (text.Length > 699052 || text.Length % 4 != 0) return false;
            var bytes = new byte[text.Length / 4 * 3];
            if (!Convert.TryFromBase64String(text, bytes, out var length) || length > 512 * 1024) return false;
            return CommentImage.IsValid(bytes.AsSpan(0, length));
        }
        if (type == CommentFigure.Type) return value.ValueKind == JsonValueKind.String && value.GetString()!.Length <= CommentFigure.MaximumLength;
        var maximumJsonLength = type is "spriteData" or CurveParameter.Type or ColorKeysParameter.Type or LineStripsParameter.Type ? 1_048_576 : 16384;
        if (type == SealedType) return value.ValueKind is JsonValueKind.Object or JsonValueKind.String; // a whole node with all that is in it (#564), or a line, as long as it was
        if (value.ValueKind is JsonValueKind.Undefined || value.GetRawText().Length > maximumJsonLength) return false;
        if (type.StartsWith("enum:", StringComparison.Ordinal))
            return GraphEnumDefinition.TryGetTypeId(type, out _) &&
                   value.ValueKind == JsonValueKind.Number && value.TryGetInt32(out _);
        switch (type)
        {
            case "float":
                return IsFiniteNumber(value);
            case "int":
                return value.ValueKind == JsonValueKind.Number && value.TryGetInt32(out _);
            case CurveParameter.Type:
                return CurveParameter.IsValid(value);
            case ColorKeysParameter.Type:
                return ColorKeysParameter.IsValid(value);
            case LineStripsParameter.Type:
                return LineStripsParameter.IsValid(value);
            case "bool":
                return value.ValueKind is JsonValueKind.True or JsonValueKind.False;
            case "string":
                return value.ValueKind == JsonValueKind.String && value.GetString()!.Length <= 4096;
            case "vector2":
            case "vector3":
            case "vector4":
                var length = type switch { "vector2" => 2, "vector3" => 3, _ => 4 };
                return value.ValueKind == JsonValueKind.Array && value.GetArrayLength() == length &&
                       value.EnumerateArray().All(IsFiniteNumber);
            case "color":
                return value.ValueKind == JsonValueKind.Array && value.GetArrayLength() == 4 &&
                       value.EnumerateArray().All(IsFiniteNumber) &&
                       value[0].GetDouble() >= 0 && value[1].GetDouble() >= 0 &&
                       value[2].GetDouble() >= 0 && value[3].GetDouble() is >= 0 and <= 1;
            default:
                return value.ValueKind != JsonValueKind.Undefined;
        }
    }

    public static bool ValuesEqual(JsonElement left, JsonElement right) =>
        JsonElement.DeepEquals(left, right);

    private static bool IsFiniteNumber(JsonElement value) =>
        value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out var number) && double.IsFinite(number);
}
