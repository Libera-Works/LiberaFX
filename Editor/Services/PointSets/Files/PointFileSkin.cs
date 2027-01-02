namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// What points take from the faces of a model: normal, colour, UV and values of one place of a face, blended between its corners. Points on the faces
/// (<see cref="PointFileSpread"/>) take those of their own place, points inside (<see cref="PointFileFill"/>) those of the nearest one.
/// </summary>
/// <param name="rotations">The values that are quaternions: they come from the nearest corner, everything else is blended.</param>
internal sealed class PointFileSkin(PointFileData data, int count, IReadOnlySet<string> rotations)
{
    private readonly float[] _smooth = PointFileImport.FaceNormals(data), _normals = new float[count * 3];
    private readonly float[]? _colors = data.Colors is null ? null : new float[count * 4], _uvs = data.Uvs is null ? null : new float[count * 2];
    private readonly PointFileValue[] _values = [.. data.Values.Select(value => value.Numbers is null ? value : value with { Numbers = new float[count * value.Width] })];

    /// <summary>Gives a point what the face has at a place, by the weights of the corners there.</summary>
    public void Set(int point, int face, ReadOnlySpan<double> weights)
    {
        var corners = data.Triangles.AsSpan(face * 3, 3);
        Normal(data, _smooth, corners, weights, _normals.AsSpan(point * 3, 3));
        if (_colors is not null) Blend(data.Colors!, corners, weights, _colors.AsSpan(point * 4, 4));
        if (_uvs is not null) Blend(data.Uvs!, corners, weights, _uvs.AsSpan(point * 2, 2));
        for (var i = 0; i < _values.Length; i++)
        {
            if (data.Values[i] is not { Numbers: { } numbers, Width: var width } value) continue;
            var row = _values[i].Numbers.AsSpan(point * width, width);
            if (rotations.Contains(value.Name)) numbers.AsSpan(corners[Largest(weights)] * width, width).CopyTo(row);
            else Blend(numbers, corners, weights, row);
        }
    }

    public PointFileData With(double[] positions) => new()
    {
        Format = data.Format, Positions = positions, Normals = _normals, Colors = _colors, Uvs = _uvs, Values = _values,
        Unread = data.Unread, UnsureFaces = data.UnsureFaces, Moves = data.Moves
    };

    internal static (double X, double Y, double Z) Cross(double[] p, ReadOnlySpan<int> corners)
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
}
