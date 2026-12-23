namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// A number of points spread evenly over the faces of a file (docs/design/point-files.md §3). The surface is cut into as many equal
/// shares as there are points, face by face, and each share gives one: of a few places in it, the one that is farthest from the points before
/// it. So a part gets points by its area, exactly, and few points stand close together. The same file, number and seed give the same points.
/// </summary>
internal static class PointFileSpread
{
    private const int Tries = 6;
    // Faces that lie on each other put many points into one place. Looking at more of them would only take time.
    private const int MostNeighbours = 192;

    /// <param name="rotations">The values that are quaternions: they come from the nearest corner, everything else is blended.</param>
    public static PointFileData Over(PointFileData data, int count, int seed, IReadOnlySet<string> rotations)
    {
        var triangles = data.Triangles;
        if (triangles.Length == 0) throw new InvalidDataException("The file has no faces to spread points over. Set Points to the vertices of the file.");
        var areas = Areas(data);
        var share = areas[^1] / count;
        if (!(share > 0) || !double.IsFinite(share)) throw new InvalidDataException("The faces of the file have no area to spread points over.");

        var smooth = PointFileImport.FaceNormals(data);
        var positions = new double[count * 3];
        var normals = new float[count * 3];
        var colors = data.Colors is null ? null : new float[count * 4];
        var uvs = data.Uvs is null ? null : new float[count * 2];
        var values = data.Values.Select(value => value.Numbers is null ? value : value with { Numbers = new float[count * value.Width] }).ToArray();
        var near = new Neighbours(positions, count, Math.Sqrt(share));
        Span<double> place = stackalloc double[3], best = stackalloc double[3], weights = stackalloc double[3], chosen = stackalloc double[3];
        for (var point = 0; point < count; point++)
        {
            var (face, distance) = (0, -1d);
            for (var tried = 0; tried < Tries && distance < near.Radius; tried++)
            {
                var at = (point + Random(seed, point, tried * 3)) * share;
                var found = Array.BinarySearch(areas, at);
                // The first face whose end lies behind the place; a face without area ends where the one before it ends.
                found = found < 0 ? ~found : found + 1;
                while (found < areas.Length && !(areas[found] > at)) found++;
                if (found >= areas.Length) { found = areas.Length - 1; while (found > 0 && !(areas[found] > areas[found - 1])) found--; }
                var side = Math.Sqrt(Random(seed, point, tried * 3 + 1));
                var along = Random(seed, point, tried * 3 + 2);
                (weights[0], weights[1], weights[2]) = (1 - side, side * (1 - along), side * along);
                for (var lane = 0; lane < 3; lane++)
                {
                    place[lane] = 0;
                    for (var corner = 0; corner < 3; corner++) place[lane] += weights[corner] * data.Positions[triangles[found * 3 + corner] * 3 + lane];
                }
                var free = near.Distance(place);
                if (free <= distance) continue;
                (face, distance) = (found, free);
                place.CopyTo(best);
                weights.CopyTo(chosen);
            }
            best.CopyTo(positions.AsSpan(point * 3));
            near.Add(point);

            var corners = triangles.AsSpan(face * 3, 3);
            Normal(data, smooth, corners, chosen, normals.AsSpan(point * 3, 3));
            if (colors is not null) Blend(data.Colors!, corners, chosen, colors.AsSpan(point * 4, 4));
            if (uvs is not null) Blend(data.Uvs!, corners, chosen, uvs.AsSpan(point * 2, 2));
            for (var i = 0; i < values.Length; i++)
            {
                if (data.Values[i] is not { Numbers: { } numbers, Width: var width } value) continue;
                var row = values[i].Numbers.AsSpan(point * width, width);
                if (rotations.Contains(value.Name)) numbers.AsSpan(corners[Largest(chosen)] * width, width).CopyTo(row);
                else Blend(numbers, corners, chosen, row);
            }
        }
        return new() { Format = data.Format, Positions = positions, Normals = normals, Colors = colors, Uvs = uvs, Values = values, Unread = data.Unread, UnsureFaces = data.UnsureFaces, Moves = data.Moves };
    }

    // Where the area of each face ends, when all lie one after the other.
    private static double[] Areas(PointFileData data)
    {
        var ends = new double[data.Triangles.Length / 3];
        var sum = 0d;
        for (var face = 0; face < ends.Length; face++)
        {
            var (x, y, z) = Cross(data.Positions, data.Triangles.AsSpan(face * 3, 3));
            ends[face] = sum += Math.Sqrt(x * x + y * y + z * z) / 2;
        }
        return ends;
    }

    private static (double X, double Y, double Z) Cross(double[] p, ReadOnlySpan<int> corners)
    {
        var (a, b, c) = (corners[0] * 3, corners[1] * 3, corners[2] * 3);
        var (ux, uy, uz) = (p[b] - p[a], p[b + 1] - p[a + 1], p[b + 2] - p[a + 2]);
        var (vx, vy, vz) = (p[c] - p[a], p[c + 1] - p[a + 1], p[c + 2] - p[a + 2]);
        return (uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx);
    }

    private static void Normal(PointFileData data, float[] smooth, ReadOnlySpan<int> corners, ReadOnlySpan<double> weights, Span<float> normal)
    {
        double x = 0, y = 0, z = 0;
        for (var corner = 0; corner < 3; corner++)
        {
            if ((PointFileImport.Unit(data.Normals, corners[corner]) ?? PointFileImport.Unit(smooth, corners[corner])) is not { } unit) continue;
            (x, y, z) = (x + unit[0] * weights[corner], y + unit[1] * weights[corner], z + unit[2] * weights[corner]);
        }
        var length = Math.Sqrt(x * x + y * y + z * z);
        if (!(length > 1e-6)) // the corners look in opposite directions
        {
            (x, y, z) = Cross(data.Positions, corners);
            length = Math.Sqrt(x * x + y * y + z * z);
        }
        (normal[0], normal[1], normal[2]) = ((float)(x / length), (float)(y / length), (float)(z / length));
    }

    private static void Blend(float[] from, ReadOnlySpan<int> corners, ReadOnlySpan<double> weights, Span<float> to)
    {
        for (var lane = 0; lane < to.Length; lane++)
            to[lane] = (float)(from[corners[0] * to.Length + lane] * weights[0] + from[corners[1] * to.Length + lane] * weights[1] + from[corners[2] * to.Length + lane] * weights[2]);
    }

    private static int Largest(ReadOnlySpan<double> weights) => weights[0] >= weights[1] && weights[0] >= weights[2] ? 0 : weights[1] >= weights[2] ? 1 : 2;

    /// <summary>A fixed number from 0 up to 1 for the n-th question of a point.</summary>
    private static double Random(int seed, int point, int question) =>
        PointFileImport.Mix(PointFileImport.Mix(PointFileImport.Mix((uint)seed + 0x9e3779b9) + (uint)point) + (uint)question + 0x85ebca6b) / 4294967296d;

    /// <summary>The points so far, found by the box that they lie in; a box is as wide as the distance that is asked for.</summary>
    private sealed class Neighbours(double[] positions, int count, double radius)
    {
        private readonly int[] _first = NewTable(count), _next = new int[count];
        public double Radius => radius;

        private static int[] NewTable(int count)
        {
            var table = new int[System.Numerics.BitOperations.RoundUpToPowerOf2((uint)Math.Max(count, 16))];
            Array.Fill(table, -1);
            return table;
        }

        private long Box(double value) => (long)Math.Floor(Math.Clamp(value / radius, -1e15, 1e15));

        private int Slot(long x, long y, long z)
        {
            var hash = (ulong)x * 0x9e3779b97f4a7c15 ^ (ulong)y * 0xc2b2ae3d27d4eb4f ^ (ulong)z * 0x165667b19e3779f9;
            return (int)((hash ^ (hash >> 32)) & (ulong)(_first.Length - 1));
        }

        public void Add(int point)
        {
            var slot = Slot(Box(positions[point * 3]), Box(positions[point * 3 + 1]), Box(positions[point * 3 + 2]));
            (_next[point], _first[slot]) = (_first[slot], point);
        }

        /// <summary>The distance to the nearest point, or the radius when none is nearer.</summary>
        public double Distance(ReadOnlySpan<double> place)
        {
            var nearest = radius * radius;
            var (x, y, z) = (Box(place[0]), Box(place[1]), Box(place[2]));
            var looked = 0;
            for (var box = 0; box < 27; box++)
                for (var point = _first[Slot(x + box % 3 - 1, y + box / 3 % 3 - 1, z + box / 9 - 1)]; point >= 0 && looked < MostNeighbours; point = _next[point], looked++)
                {
                    var (dx, dy, dz) = (positions[point * 3] - place[0], positions[point * 3 + 1] - place[1], positions[point * 3 + 2] - place[2]);
                    nearest = Math.Min(nearest, dx * dx + dy * dy + dz * dz);
                }
            return Math.Sqrt(nearest);
        }
    }
}
