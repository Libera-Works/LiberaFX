using System.Text.Json;

namespace LiberaFx.Services.Files;

/// <summary>Reads values of a glTF's JSON; what is missing or has another type is a fault with its place.</summary>
public static class GltfJson
{
    public static InvalidDataException Fault(string where, string what) => new($"glTF, {where}: {what}");

    /// <summary>Text of a file as a message can show it.</summary>
    public static string Short(string text) => text.Length > 60 ? text[..60] + "…" : text;

    public static JsonElement? Object(JsonElement parent, string name, string where) => Of(parent, name, where, JsonValueKind.Object, "an object");

    public static string? Text(JsonElement parent, string name, string where)
    {
        try { return Of(parent, name, where, JsonValueKind.String, "text")?.GetString(); }
        catch (InvalidOperationException) { throw Fault(where, $"'{name}' is damaged text."); } // no Unicode; it shows itself only now
    }

    /// <summary>The items of a list with their places, such as "meshes[2]"; none when the list is missing.</summary>
    public static IEnumerable<(JsonElement Value, string Where)> Items(JsonElement parent, string name, string where)
    {
        if (Of(parent, name, where, JsonValueKind.Array, "a list") is not { } list) yield break;
        var prefix = where == "the file" ? name : where + "." + name;
        var index = 0;
        foreach (var item in list.EnumerateArray()) yield return (item, $"{prefix}[{index++}]");
    }

    /// <summary>A whole number that is not negative; without <paramref name="fallback"/> it must be there.</summary>
    public static int Int(JsonElement parent, string name, string where, int? fallback = null)
    {
        if (Of(parent, name, where, JsonValueKind.Number, "a number") is not { } value) return fallback ?? throw Fault(where, $"'{name}' is missing.");
        return Whole(value, $"{where}.{name}");
    }

    /// <summary>The number of an item in a list of <paramref name="count"/>.</summary>
    public static int Index(JsonElement parent, string name, string where, int count) => Index(Int(parent, name, where), $"{where}.{name}", count);

    public static int? OptionalIndex(JsonElement parent, string name, string where, int count) =>
        Of(parent, name, where, JsonValueKind.Number, "a number") is null ? null : Index(parent, name, where, count);

    public static int Index(int value, string where, int count) => value < count ? value : throw Fault(where, $"there is no number {value}, only {count}.");

    /// <summary>A list of exactly <paramref name="count"/> numbers, or of any length when that is null; null when the list is missing.</summary>
    public static double[]? Numbers(JsonElement parent, string name, string where, int? count = null)
    {
        if (Of(parent, name, where, JsonValueKind.Array, "a list") is not { } list) return null;
        if (count is { } wanted && list.GetArrayLength() != wanted) throw Fault($"{where}.{name}", $"it needs {wanted} numbers.");
        var values = new double[list.GetArrayLength()];
        var index = 0;
        foreach (var item in list.EnumerateArray())
            values[index++] = item.ValueKind == JsonValueKind.Number && item.TryGetDouble(out var value) && Math.Abs(value) <= float.MaxValue
                ? value : throw Fault($"{where}.{name}", "a number is missing or too big.");
        return values;
    }

    public static int Whole(JsonElement value, string where)
    {
        if (value.ValueKind == JsonValueKind.Number)
        {
            if (value.TryGetInt32(out var whole) && whole >= 0) return whole;
            if (value.TryGetDouble(out var number) && number is >= 0 and <= int.MaxValue && number == Math.Floor(number)) return (int)number; // 3.0
        }
        throw Fault(where, "it is no whole number from 0 on.");
    }

    private static JsonElement? Of(JsonElement parent, string name, string where, JsonValueKind kind, string what)
    {
        if (parent.ValueKind != JsonValueKind.Object) throw Fault(where, "it is not an object.");
        if (!parent.TryGetProperty(name, out var value)) return null;
        return value.ValueKind == kind ? value : throw Fault(where, $"'{name}' is not {what}.");
    }
}
