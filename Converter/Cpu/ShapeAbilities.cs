namespace LiberaFx.Converter.Cpu;

/// <summary>
/// What a shape can do (#192, docs/design/shape-attribute.md §2): the mark on its card. Open and Folded are both shown as
/// Surface; they are apart because Inside is grey for another reason.
/// </summary>
public enum ShapeAbility
{
    /// <summary>Closed, and a middle point sees every face: it can be filled.</summary>
    Solid,
    /// <summary>Faces, and nothing known about an inside: an imported model.</summary>
    Surface,
    /// <summary>Faces with a border, such as a leaf or a tube without ends.</summary>
    Open,
    /// <summary>Closed, but no middle point sees every face: a torus, or a horn that is bent far.</summary>
    Folded,
    Lines,
    Points
}

/// <summary>What the faces of a shape say. <paramref name="Middle"/> is the middle of the volume of a solid, from the pivot of the shape.</summary>
public sealed record ShapeFaces(ShapeAbility Ability, float[]? Middle = null);

public static class ShapeAbilities
{
    public static ShapeAbility Of(float[] positions, int[] indices) => Faces(positions, indices, [0, 0, 0]).Ability;

    /// <summary>The ability and the middle of a mesh: <paramref name="positions"/> are x, y, z a vertex, <paramref name="indices"/> three a triangle.</summary>
    public static ShapeFaces Faces(float[] positions, int[] indices, float[] pivot)
    {
        if (indices.Length < 3) return new(ShapeAbility.Points);
        var places = Weld(positions);
        var triangles = new List<(int A, int B, int C)>(indices.Length / 3);
        for (var i = 0; i + 2 < indices.Length; i += 3)
        {
            var (a, b, c) = (places[indices[i]], places[indices[i + 1]], places[indices[i + 2]]);
            if (a != b && b != c && c != a) triangles.Add((a, b, c)); // the poles of a sphere hold triangles without a face
        }
        if (triangles.Count == 0) return new(ShapeAbility.Open);
        // Closed: every side is walked once in each direction.
        var sides = new HashSet<(int From, int To)>();
        foreach (var (a, b, c) in triangles)
            if (!sides.Add((a, b)) || !sides.Add((b, c)) || !sides.Add((c, a))) return new(ShapeAbility.Open);
        if (sides.Any(side => !sides.Contains((side.To, side.From)))) return new(ShapeAbility.Open);

        // The middle of the volume, and then the pyramid of each triangle and the middle: one that is turned the other way
        // lies outside the shape.
        (double X, double Y, double Z) Place(int vertex) => (positions[vertex * 3], positions[vertex * 3 + 1], positions[vertex * 3 + 2]);
        double Volume((double X, double Y, double Z) o, (int A, int B, int C) t)
        {
            var (a, b, c) = (Place(t.A), Place(t.B), Place(t.C));
            var (ax, ay, az) = (a.X - o.X, a.Y - o.Y, a.Z - o.Z);
            var (bx, by, bz) = (b.X - o.X, b.Y - o.Y, b.Z - o.Z);
            var (cx, cy, cz) = (c.X - o.X, c.Y - o.Y, c.Z - o.Z);
            return (ax * (by * cz - bz * cy) + ay * (bz * cx - bx * cz) + az * (bx * cy - by * cx)) / 6;
        }
        var start = Place(triangles[0].A);
        double total = 0, x = 0, y = 0, z = 0;
        foreach (var triangle in triangles)
        {
            var volume = Volume(start, triangle);
            var (a, b, c) = (Place(triangle.A), Place(triangle.B), Place(triangle.C));
            total += volume;
            x += volume * (start.X + a.X + b.X + c.X) / 4;
            y += volume * (start.Y + a.Y + b.Y + c.Y) / 4;
            z += volume * (start.Z + a.Z + b.Z + c.Z) / 4;
        }
        if (Math.Abs(total) < 1e-12) return new(ShapeAbility.Open); // flat: two skins on each other
        var middle = (x / total, y / total, z / total);
        var least = -1e-6 * Math.Abs(total);
        return triangles.All(triangle => Volume(middle, triangle) * Math.Sign(total) >= least)
            ? new(ShapeAbility.Solid, [(float)(middle.Item1 - pivot[0]), (float)(middle.Item2 - pivot[1]), (float)(middle.Item3 - pivot[2])])
            : new(ShapeAbility.Folded);
    }

    // The first vertex in the same place, for each vertex: a seam and a hard edge have several.
    private static int[] Weld(float[] positions)
    {
        var count = positions.Length / 3;
        var size = 0f;
        foreach (var value in positions) size = Math.Max(size, Math.Abs(value));
        var step = Math.Max(size, 1e-6f) * 1e-5;
        var first = new Dictionary<(long, long, long), int>(count);
        var places = new int[count];
        for (var i = 0; i < count; i++)
        {
            var key = ((long)Math.Floor(positions[i * 3] / step), (long)Math.Floor(positions[i * 3 + 1] / step), (long)Math.Floor(positions[i * 3 + 2] / step));
            // A place near the border of its cell can stand in the next one.
            var found = -1;
            for (var dx = -1; dx <= 1 && found < 0; dx++)
                for (var dy = -1; dy <= 1 && found < 0; dy++)
                    for (var dz = -1; dz <= 1 && found < 0; dz++)
                        if (first.TryGetValue((key.Item1 + dx, key.Item2 + dy, key.Item3 + dz), out var other)) found = other;
            if (found < 0) first.Add(key, found = i);
            places[i] = found;
        }
        return places;
    }
}
