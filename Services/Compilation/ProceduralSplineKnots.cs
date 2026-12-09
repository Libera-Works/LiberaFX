using System.Text.Json;

namespace LiberaFx.Services.Compilation;

// A Procedural Spline's curve (#105, docs/design/spline-point-sets.md): its type, Closed, and 16 floats a knot
// (position, arrive, leave, up, roll, scale) in effect space, as Core's CurveKnot.
public sealed record ProceduralCurve(byte Type, bool Closed, float[] Knots)
{
    public const byte Bezier = 0, CatmullRom = 1;
    public const int KnotFloats = 16, MaxKnots = 65536;
    public int KnotCount => Knots.Length / KnotFloats;
}

public static class ProceduralSplineKnots
{
    // Knots: a JSON list of {position, arrive, leave, up, roll, scale}; only position is required.
    public static ProceduralCurve Parse(string curveType, bool closed, string knots, string setName)
    {
        var type = curveType switch
        {
            "bezier" => ProceduralCurve.Bezier,
            "catmullRom" or "" => ProceduralCurve.CatmullRom,
            _ => throw new InvalidDataException($"Point Set '{setName}': unknown curve type '{curveType}'.")
        };
        JsonElement root;
        try { root = JsonDocument.Parse(string.IsNullOrWhiteSpace(knots) ? "[]" : knots).RootElement; }
        catch (JsonException error) { throw new InvalidDataException($"Point Set '{setName}': its knots are not valid JSON ({error.Message})."); }
        if (root.ValueKind != JsonValueKind.Array || root.GetArrayLength() < 2)
            throw new InvalidDataException($"Point Set '{setName}': a Procedural Spline needs at least two knots.");
        if (root.GetArrayLength() > ProceduralCurve.MaxKnots)
            throw new InvalidDataException($"Point Set '{setName}': a Procedural Spline has at most {ProceduralCurve.MaxKnots} knots.");
        var values = new List<float>();
        var index = 0;
        foreach (var knot in root.EnumerateArray())
        {
            if (knot.ValueKind != JsonValueKind.Object || !knot.TryGetProperty("position", out _))
                throw new InvalidDataException($"Point Set '{setName}': knot {index} needs a position.");
            values.AddRange(Vector(knot, "position", [0, 0, 0], setName, index));
            values.AddRange(Vector(knot, "arrive", [0, 0, 0], setName, index));
            values.AddRange(Vector(knot, "leave", [0, 0, 0], setName, index));
            values.AddRange(Vector(knot, "up", [0, 0, 0], setName, index));
            values.Add(knot.TryGetProperty("roll", out var roll) ? Finite(roll, setName, index) : 0);
            values.AddRange(Vector(knot, "scale", [1, 1, 1], setName, index));
            index++;
        }
        return new ProceduralCurve(type, closed, values.ToArray());
    }

    private static float[] Vector(JsonElement knot, string name, float[] fallback, string setName, int index)
    {
        if (!knot.TryGetProperty(name, out var value)) return fallback;
        if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() != 3)
            throw new InvalidDataException($"Point Set '{setName}': knot {index} {name} needs three numbers.");
        return value.EnumerateArray().Select(item => Finite(item, setName, index)).ToArray();
    }

    private static float Finite(JsonElement value, string setName, int index)
    {
        if (value.ValueKind != JsonValueKind.Number || !float.IsFinite(value.GetSingle()))
            throw new InvalidDataException($"Point Set '{setName}': knot {index} has a value that is not a finite number.");
        return value.GetSingle();
    }
}
