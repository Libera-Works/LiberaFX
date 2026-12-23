using System.Numerics;
using System.Text.Json;

namespace LiberaFx.Converter.Cpu;

// A Procedural Spline's curve (#105, docs/design/spline-point-sets.md): its type, Closed, and 16 floats a knot
// (position, arrive, leave, up, roll, scale) in effect space, as Core's CurveKnot.
public sealed record ProceduralCurve(byte Type, bool Closed, float[] Knots)
{
    public const byte Bezier = 0, CatmullRom = 1;
    public const int KnotFloats = 16, MaxKnots = 65536;
    public int KnotCount => Knots.Length / KnotFloats;

    /// <summary>#116 Several curves in one set, one after the other: the knots of each (0, or 2 and more) and whether it is closed.
    /// Null: one curve.</summary>
    public IReadOnlyList<(int Knots, bool Closed)>? Strips { get; init; }

    /// <summary>#429 The knots between the ends of a curve where it turns by more than 15 degrees at once: a Sweep has one ring more in each.
    /// As PointSet::curveCorner finds them, which decides; here the limit can name the node.</summary>
    public int Corners
    {
        get
        {
            if (Type != Bezier) return 0; // runs smoothly through its knots
            var (corners, first) = (0, 0);
            foreach (var (count, closed) in Strips ?? [(KnotCount, Closed)])
            {
                for (var k = 1; k < (closed ? count : count - 1); k++)
                {
                    var (a, b, c) = (first + k - 1, first + k, first + (k + 1) % count);
                    var (arrive, leave) = (Direction(a, b, true), Direction(b, c, false));
                    if (arrive != default && leave != default && Vector3.Dot(arrive, leave) < .9659258f) corners++;
                }
                first += count;
            }
            return corners;
        }
    }

    // The direction at one end of the part from knot a to knot b: its first handle that has a length, seen from that end.
    private Vector3 Direction(int a, int b, bool atEnd)
    {
        Vector3 At(int knot, int offset) => new(Knots.AsSpan(knot * KnotFloats + offset, 3));
        var (leave, arrive) = (At(a, 6), -At(b, 3));
        var middle = At(b, 0) - arrive - At(a, 0) - leave;
        foreach (var way in atEnd ? new[] { arrive, middle, leave } : [leave, middle, arrive])
            if (way.LengthSquared() > 1e-18f) return Vector3.Normalize(way);
        return default;
    }

    // Source kind 5 of the Point Set table (Core LbCpuParticlePointSets.cpp): u8 type, u8 closed (2: strips follow), u32 knots,
    // [u32 strips, each a u32 knot count and a u8 closed], 16 f32 a knot. One strip is written as a plain curve.
    public void Write(BinaryWriter writer)
    {
        var strips = Strips is { Count: > 1 } ? Strips : null;
        if (Strips is { Count: 0 } || Strips?.Sum(strip => (long)strip.Knots) is { } sum && sum != KnotCount || Strips?.Any(strip => strip.Knots is < 0 or 1) == true)
            throw new InvalidDataException("The strips of a curve do not fit its knots.");
        writer.Write(Type);
        writer.Write((byte)(strips is not null ? 2 : (Strips?[0].Closed ?? Closed) ? 1 : 0));
        writer.Write(KnotCount);
        if (strips is not null)
        {
            writer.Write(strips.Count);
            foreach (var (knots, closed) in strips)
            {
                writer.Write(knots);
                writer.Write((byte)(closed ? 1 : 0));
            }
        }
        foreach (var value in Knots) writer.Write(value);
    }
}

public static class ProceduralSplineKnots
{
    // The curve a Procedural Spline node describes, with the node definition's defaults for missing parameters.
    public static ProceduralCurve Read(LiberaFx.Models.Graph.GraphNodeSnapshot node, string setName)
    {
        string Text(string id) => PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";
        return Parse(Text("curveType"), PointSetTable.EffectiveValue(node, "closed").ValueKind == JsonValueKind.True, Text("knots"), setName);
    }

    // The knots back as the node's JSON: position always; the other fields when they differ from their defaults.
    public static string Write(float[] knots)
    {
        if (knots.Length % ProceduralCurve.KnotFloats != 0) throw new ArgumentException("A knot has 16 floats.", nameof(knots));
        static double Round(float value) => Math.Round((double)value, 6);
        using var stream = new MemoryStream();
        using (var writer = new Utf8JsonWriter(stream))
        {
            writer.WriteStartArray();
            for (var at = 0; at < knots.Length; at += ProceduralCurve.KnotFloats)
            {
                writer.WriteStartObject();
                void Vector(string name, int offset, float fallback, bool always = false)
                {
                    if (!always && knots[at + offset] == fallback && knots[at + offset + 1] == fallback && knots[at + offset + 2] == fallback) return;
                    writer.WriteStartArray(name);
                    for (var lane = 0; lane < 3; lane++) writer.WriteNumberValue(Round(knots[at + offset + lane]));
                    writer.WriteEndArray();
                }
                Vector("position", 0, 0, always: true);
                Vector("arrive", 3, 0);
                Vector("leave", 6, 0);
                Vector("up", 9, 0);
                if (knots[at + 12] != 0) writer.WriteNumber("roll", Round(knots[at + 12]));
                Vector("scale", 13, 1);
                writer.WriteEndObject();
            }
            writer.WriteEndArray();
        }
        return System.Text.Encoding.UTF8.GetString(stream.ToArray());
    }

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
