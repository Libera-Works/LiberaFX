using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>A key of a Color Ramp node.</summary>
public readonly record struct PictureColorKey(float Position, float Red, float Green, float Blue, float Alpha);

/// <summary>A node parameter that is a list of colours at positions: [{"position": 0.5, "color": [1, 0.5, 0, 1]}, ...].</summary>
public static class ColorKeysParameter
{
    public const string Type = "colorKeys";

    public static bool IsValid(JsonElement value) => value.ValueKind == JsonValueKind.Array && value.EnumerateArray().All(key =>
        key.ValueKind == JsonValueKind.Object && key.EnumerateObject().Count() == 2 &&
        key.TryGetProperty("position", out var position) && IsNumber(position) &&
        key.TryGetProperty("color", out var color) && color.ValueKind == JsonValueKind.Array && color.GetArrayLength() == 4 && color.EnumerateArray().All(IsNumber));

    private static bool IsNumber(JsonElement value) => value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out var number) && Math.Abs(number) <= 1000000;

    public static PictureColorKey[] Parse(JsonElement value) => [.. value.EnumerateArray().Select(key =>
    {
        var color = key.GetProperty("color");
        return new PictureColorKey(key.GetProperty("position").GetSingle(), color[0].GetSingle(), color[1].GetSingle(), color[2].GetSingle(), color[3].GetSingle());
    })];

    public static JsonElement ToJson(IEnumerable<PictureColorKey> keys) => JsonSerializer.SerializeToElement(keys.Select(key =>
        new { position = key.Position, color = new[] { key.Red, key.Green, key.Blue, key.Alpha } }));
}

/// <summary>
/// All keys of a Color Ramp node. The first and the last are its Start and End values, which can be pins; the keys between
/// are <see cref="ProceduralPixelOperation.Keys"/>. So a ramp of two keys is what it always was.
/// </summary>
public static class PictureColorRamp
{
    /// <summary>The keys in the order of their positions.</summary>
    public static PictureColorKey[] Read(ProceduralPixelOperation op)
    {
        var v = op.Values;
        PictureColorKey start = new(v[8], v[0], v[1], v[2], v[3]), end = new(v[9], v[4], v[5], v[6], v[7]);
        if (v[8] > v[9]) (start, end) = (end, start);
        return [.. (op.Keys ?? []).Prepend(start).Append(end).OrderBy(key => key.Position)];
    }

    /// <summary>The node with these keys. Start stays on the side it had, so that its pins keep their meaning.</summary>
    public static ProceduralPixelOperation Write(ProceduralPixelOperation op, IEnumerable<PictureColorKey> keys, int mode)
    {
        var sorted = keys.OrderBy(key => key.Position).ToArray();
        if (sorted.Length < 2) throw new ArgumentException("A Color Ramp node needs two keys.", nameof(keys));
        var (start, end) = op.Values[8] > op.Values[9] ? (sorted[^1], sorted[0]) : (sorted[0], sorted[^1]);
        return op with
        {
            Mode = mode,
            Keys = sorted.Length > 2 ? sorted[1..^1] : null,
            Values = [start.Red, start.Green, start.Blue, start.Alpha, end.Red, end.Green, end.Blue, end.Alpha, start.Position, end.Position, .. op.Values[10..]]
        };
    }
}
