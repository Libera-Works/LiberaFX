using System.Text.Json;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// A node parameter that is a curve from 0 to 1: a list of keys, [{"time": 0, "value": 1, "interpolation": "linear"}, ...].
/// Interpolation is that of the segment after the key: cubic (the default, with "in" and "out" slopes), linear or constant.
/// </summary>
public static class CurveParameter
{
    public const string Type = "curve";
    private static readonly string[] Interpolations = ["cubic", "linear", "constant"];
    private static readonly string[] Numbers = ["time", "value", "in", "out"];

    public static bool IsValid(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() < 1) return false;
        var last = double.NegativeInfinity;
        foreach (var key in value.EnumerateArray())
        {
            if (key.ValueKind != JsonValueKind.Object || !key.TryGetProperty("time", out _) || !key.TryGetProperty("value", out _)) return false;
            foreach (var item in key.EnumerateObject())
                if (item.Name == "interpolation" ? item.Value.ValueKind != JsonValueKind.String || !Interpolations.Contains(item.Value.GetString())
                    : !Numbers.Contains(item.Name) || item.Value.ValueKind != JsonValueKind.Number || !item.Value.TryGetDouble(out var number) || !(Math.Abs(number) <= 10000))
                    return false;
            var time = key.GetProperty("time").GetDouble();
            if (time is < 0 or > 1 || time <= last) return false;
            last = time;
        }
        return true;
    }

    /// <summary>The place of a key that is not from 0 to 1, for the error that says so (#531).</summary>
    public static double? KeyOutside(JsonElement value) => value.ValueKind != JsonValueKind.Array ? null : value.EnumerateArray()
        .Select(key => key.ValueKind == JsonValueKind.Object && key.TryGetProperty("time", out var time) && time.ValueKind == JsonValueKind.Number ? time.GetDouble() : 0)
        .Where(time => time is < 0 or > 1).Select(time => (double?)time).FirstOrDefault();

    /// <summary>A sentence to put behind "does not take this value", or nothing for what is no curve with such a key.</summary>
    public static string Why(string type, JsonElement value) => type == Type && KeyOutside(value) is { } time
        ? FormattableString.Invariant($" The keys of a curve lie from 0 to 1, and one is at {time}.") : "";

    public static GpuCurveData Parse(JsonElement value)
    {
        static double Number(JsonElement key, string name) => key.TryGetProperty(name, out var item) ? item.GetDouble() : 0;
        return new GpuCurveData
        {
            Keys = [.. value.EnumerateArray().Select(key => new GpuCurveKey(Number(key, "time"), Number(key, "value"), Number(key, "in"), Number(key, "out"),
                key.TryGetProperty("interpolation", out var name) ? Array.IndexOf(Interpolations, name.GetString()) : 0))]
        };
    }

    /// <summary>The curve as a saved value. A key at the place of another one goes: the later one is what the curve shows.</summary>
    public static JsonElement ToJson(this GpuCurveData curve) => JsonSerializer.SerializeToElement(curve.Keys.OrderBy(key => key.Time)
        .GroupBy(key => key.Time).Select(keys => keys.Last()).Select(key =>
        {
            var item = new Dictionary<string, object> { ["time"] = key.Time, ["value"] = key.Value };
            if (key.InTangent != 0 || key.OutTangent != 0) (item["in"], item["out"]) = (key.InTangent, key.OutTangent);
            if (key.Interpolation != 0) item["interpolation"] = Interpolations[key.Interpolation];
            return item;
        }));
}
