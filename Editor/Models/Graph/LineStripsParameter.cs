using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>A point of a strip: its place in the picture (0 to 1, v downwards), the full width there, and how much faster the distance grows outside.</summary>
public readonly record struct PictureLinePoint(float X, float Y, float Width, float Fall = 1);

/// <summary>A run of neighbouring points of a Distance to Lines node. Set: which of its four distances it belongs to.</summary>
public sealed record PictureLineStrip(PictureLinePoint[] Points, bool Closed = false, int Set = 0);

/// <summary>#467: the lines of a Distance to Lines node are the curves of a Point Set of the effect, seen from one side and fitted into the picture.</summary>
public sealed record PictureLineSource(string PointSet, int SeenFrom, float Margin, float Width)
{
    public const string Kind = "ImageDistanceToLines", From = "linesFrom", FromPointSet = "pointSet", PointSetId = "pointSet";
    public const int Front = 0, Side = 1, Top = 2;
    public static readonly string[] Sides = ["front", "side", "top"];

    /// <summary>What is wrong with the numbers, as a sentence, or null.</summary>
    public string? Problem => !(Margin is >= 0 and <= .45f) ? $"the margin is {Margin}; it is 0 to 0.45 pictures." :
        !(Width is >= 0 and <= 4) ? $"the width is {Width}; it is 0 to 4 pictures." : null;
}

/// <summary>
/// A node parameter that is a list of strips: [{"points": [[x, y, width, light fall], ...], "closed": false, "set": 0}, ...].
/// The light fall of a point (1), "closed" (false) and "set" (0) may be left out.
/// </summary>
public static class LineStripsParameter
{
    public const string Type = "lineStrips";
    /// <summary>Pieces of one node (kPixelMaximumLinePieces): a strip has one between two of its points.</summary>
    public const int MaximumPieces = 4096;
    public const int Sets = 4;
    private const float LargestFall = 100;

    public static bool IsValid(JsonElement value) => value.ValueKind == JsonValueKind.Array && value.EnumerateArray().All(strip =>
        strip.ValueKind == JsonValueKind.Object && strip.TryGetProperty("points", out _) && strip.EnumerateObject().All(item => item.Name switch
        {
            "points" => item.Value.ValueKind == JsonValueKind.Array && item.Value.EnumerateArray().All(point =>
                point.ValueKind == JsonValueKind.Array && point.GetArrayLength() is 3 or 4 && point.EnumerateArray().All(IsNumber)),
            "closed" => item.Value.ValueKind is JsonValueKind.True or JsonValueKind.False,
            "set" => item.Value.ValueKind == JsonValueKind.Number && item.Value.TryGetInt32(out _),
            _ => false
        })) && Problem(Parse(value)) is null;

    private static bool IsNumber(JsonElement value) => value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out var number) && Math.Abs(number) <= 1000000;

    public static PictureLineStrip[] Parse(JsonElement value) => [.. value.EnumerateArray().Select(strip => new PictureLineStrip(
        [.. strip.GetProperty("points").EnumerateArray().Select(point =>
            new PictureLinePoint(point[0].GetSingle(), point[1].GetSingle(), point[2].GetSingle(), point.GetArrayLength() > 3 ? point[3].GetSingle() : 1))],
        strip.TryGetProperty("closed", out var closed) && closed.GetBoolean(), strip.TryGetProperty("set", out var set) ? set.GetInt32() : 0))];

    public static JsonElement ToJson(IEnumerable<PictureLineStrip> strips) => JsonSerializer.SerializeToElement(strips.Select(strip =>
    {
        var item = new Dictionary<string, object>
        {
            ["points"] = strip.Points.Select(point => point.Fall == 1 ? new[] { point.X, point.Y, point.Width } : [point.X, point.Y, point.Width, point.Fall]).ToArray()
        };
        if (strip.Closed) item["closed"] = true;
        if (strip.Set != 0) item["set"] = strip.Set;
        return item;
    }));

    public static int Pieces(IEnumerable<PictureLineStrip> strips) => strips.Sum(strip => strip.Points.Length - (strip.Closed ? 0 : 1));

    /// <summary>Why these strips cannot be drawn, as a sentence, or null.</summary>
    public static string? Problem(IReadOnlyList<PictureLineStrip> strips)
    {
        for (var index = 0; index < strips.Count; ++index)
        {
            var (points, closed, set) = strips[index];
            var name = $"Strip {index + 1}";
            if (set is < 0 or >= Sets) return $"{name} is in set {set}; the sets are 0 to {Sets - 1}.";
            if (points.Select(point => (point.X, point.Y)).Distinct().Count() < (closed ? 3 : 2))
                return $"{name} needs {(closed ? "three points at different places, because it is closed" : "two points at different places")}.";
            foreach (var point in points)
            {
                if (!(Math.Abs(point.X) <= 16 && Math.Abs(point.Y) <= 16)) return $"{name} has a point far outside the picture, which goes from 0 to 1.";
                if (!(point.Width is >= 0 and <= 4)) return $"{name} has a width of {point.Width}; a width is 0 to 4 pictures.";
                if (!(point.Fall is >= 0 and <= LargestFall)) return $"{name} has a light fall of {point.Fall}; it is 0 to {LargestFall}.";
            }
        }
        return Pieces(strips) is > MaximumPieces and var pieces
            ? $"The strips have {pieces} pieces; one Distance to Lines node can have {MaximumPieces}. Use a second node and take the larger distance (Max)." : null;
    }
}
