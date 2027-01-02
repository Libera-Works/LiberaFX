using System.Numerics;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Native;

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

    /// <summary>#539 Which curves belong together, as the outlines of a letter, and the attributes of each part. Null: no parts.</summary>
    public CurveParts? Parts { get; init; }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Handles([In, Out] float[] knots, uint count, uint closed);

    /// <summary>Gives the knots of one line the handles with which a Bezier curve goes where the smooth curve through them goes. Core knows that rule.</summary>
    internal static void Smooth(float[] knots, bool closed)
    {
        if (CoreLibrary.Function<Handles>("libera_point_set_curve_handles")(knots, (uint)(knots.Length / KnotFloats), closed ? 1u : 0u) is not 0 and var status)
            throw new InvalidDataException($"A line cannot be made smooth (result {status}).");
    }

    /// <summary>The same lines with handles, so that lines of both types can stand in one set.</summary>
    public ProceduralCurve AsBezier()
    {
        if (Type == Bezier) return this;
        var (all, first) = (new List<float>(Knots.Length), 0);
        foreach (var (count, closed) in Strips ?? [(KnotCount, Closed)])
        {
            var knots = Knots.AsSpan(first * KnotFloats, count * KnotFloats).ToArray();
            if (count > 1) Smooth(knots, closed);
            all.AddRange(knots);
            first += count;
        }
        return this with { Type = Bezier, Knots = [.. all] };
    }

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
    // [u32 strips, each a u32 knot count and a u8 closed], 16 f32 a knot. One strip is written as a plain curve. Parts add 4 to closed and follow
    // the knots (CurveParts.Write): without a scope, as in a library, with all their columns by name.
    public void Write(BinaryWriter writer, string set = "", IReadOnlyList<PointAttributeColumns.Column>? scope = null, IReadOnlySet<string>? reads = null)
    {
        var strips = Strips is { Count: > 1 } ? Strips : null;
        if (Strips is { Count: 0 } || Strips?.Sum(strip => (long)strip.Knots) is { } sum && sum != KnotCount || Strips?.Any(strip => strip.Knots is < 0 or 1) == true)
            throw new InvalidDataException("The strips of a curve do not fit its knots.");
        if (Parts is { } parts && parts.Strips.Sum() != (Strips?.Count ?? 1)) throw new InvalidDataException("The parts of a curve do not fit its strips.");
        writer.Write(Type);
        writer.Write((byte)((strips is not null ? 2 : (Strips?[0].Closed ?? Closed) ? 1 : 0) | (Parts is null ? 0 : 4)));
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
        Parts?.Write(writer, set, scope, reads);
    }

    /// <summary>The attributes that the points of a library payload of this source (u8 5, then <see cref="Write"/>) bring.</summary>
    internal static IReadOnlyList<PointAttributeColumns.Column> Columns(byte[] payload)
    {
        using var reader = new BinaryReader(new MemoryStream(payload, 1, payload.Length - 1));
        reader.ReadByte();
        var (flags, knots) = (reader.ReadByte(), reader.ReadInt32());
        if ((flags & 4) == 0) return [];
        if ((flags & 2) != 0)
        {
            var strips = reader.ReadInt32(); // on its own: += takes the position from before the read
            reader.BaseStream.Position += strips * 5L;
        }
        reader.BaseStream.Position += (long)knots * KnotFloats * sizeof(float);
        return CurveParts.Names(reader);
    }
}

/// <summary>#539 Neighbouring curves of a set that belong together (docs/design/letters-as-shapes.md, Core's CurveParts): how many strips each
/// part has, and the attributes that are the same for a whole part.</summary>
public sealed record CurveParts(IReadOnlyList<int> Strips, IReadOnlyList<CurveParts.Column> Columns)
{
    private const int ByName = 0x8000, Place = 128;

    /// <summary>Four values a part. <paramref name="InPart"/>: the place of a point in the part's box; the values are its low corner (x, y) and 1 / its size.</summary>
    public sealed record Column(string Name, int Width, bool InPart, float[] Values)
    {
        /// <summary>As Core's CurveParts::Column::at.</summary>
        public float At(int part, int lane, float x, float y)
        {
            var value = Values[part * 4 + lane];
            return !InPart ? value : lane > 1 ? 0 : (float)Math.Clamp(((lane == 0 ? x : (double)y) - value) * Values[part * 4 + lane + 2], 0, 1);
        }
    }

    public IReadOnlyList<PointAttributeColumns.Column> Attributes => [.. Columns.Select(column => new PointAttributeColumns.Column(column.Name, column.Width))];

    // u32 parts, the u32 strips of each, u16 columns (+ 0x8000: with names); each a u16 user column of the scope (or u8 length and the name),
    // u8 width (+ 128: a place in the part), 4 f32 a part. Columns that nothing reads stay out of an effect.
    internal void Write(BinaryWriter writer, string set, IReadOnlyList<PointAttributeColumns.Column>? scope, IReadOnlySet<string>? reads)
    {
        var kept = scope is null ? Columns : [.. Columns.Where(column => reads!.Contains(column.Name))];
        if (kept.Count > PointAttributeColumns.MaximumColumns)
            throw new InvalidDataException($"A curve has {kept.Count} attributes, from '{kept[0].Name}' to '{kept[^1].Name}'. A Point Set can have {PointAttributeColumns.MaximumColumns}.");
        writer.Write(Strips.Count);
        foreach (var strips in Strips) writer.Write(strips);
        writer.Write((ushort)(kept.Count | (scope is null ? ByName : 0)));
        foreach (var column in kept)
        {
            if (column.Values.Length != Strips.Count * 4) throw new InvalidDataException($"Attribute '{column.Name}' does not fit the parts of its curve.");
            if (scope is not null) writer.Write(BakedPoints.Place(new(column.Name, column.Width), scope, set));
            else
            {
                var name = System.Text.Encoding.ASCII.GetBytes(column.Name);
                writer.Write((byte)name.Length);
                writer.Write(name);
            }
            writer.Write((byte)(column.Width | (column.InPart ? Place : 0)));
            foreach (var value in column.Values) writer.Write(value);
        }
    }

    internal static IReadOnlyList<PointAttributeColumns.Column> Names(BinaryReader reader)
    {
        var parts = reader.ReadInt32();
        reader.BaseStream.Position += parts * 4L;
        var columns = new PointAttributeColumns.Column[reader.ReadUInt16() & ~ByName];
        for (var index = 0; index < columns.Length; index++)
        {
            var name = System.Text.Encoding.ASCII.GetString(reader.ReadBytes(reader.ReadByte()));
            columns[index] = new(name, reader.ReadByte() & ~Place);
            reader.BaseStream.Position += parts * 16L;
        }
        return columns;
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
