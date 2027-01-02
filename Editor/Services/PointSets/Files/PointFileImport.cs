using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.Native;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>Where the zero of the points lies.</summary>
public enum PointFileOrigin { File, Middle, Bottom }

/// <summary>Where the points are: the vertices of the file, or a chosen number of them spread over its faces (<see cref="PointFileSpread"/>) or through its inside (<see cref="PointFileFill"/>).</summary>
public enum PointFilePlaces { Vertices, Surface, Inside }

/// <summary>
/// What an author says about a file (docs/design/point-files.md §4). <paramref name="Up"/> and <paramref name="Front"/> are axes of
/// the file: 1, 2, 3 for X, Y, Z, and negative for the other way. <paramref name="Values"/>: a <see cref="PointFilePick"/> each line. <paramref name="Mirror"/>: a left-handed tool wrote it.
/// <paramref name="Count"/> and <paramref name="Seed"/> are for points that are spread (<paramref name="From"/>).
/// </summary>
public sealed record PointFileSettings(int Up, int Front, double MetresPerUnit = 1, bool Mirror = false,
    PointFileOrigin Origin = PointFileOrigin.File, int MostPoints = PointFileSettings.DefaultMostPoints, string Values = "",
    PointFilePlaces From = PointFilePlaces.Vertices, int Count = PointFileSettings.DefaultCount, int Seed = 0)
{
    public const int DefaultCount = 10_000;
    public const int DefaultMostPoints = 100_000;
    /// <summary>The points are spread by a count, in place of the vertices of the file.</summary>
    public bool Spreads => From != PointFilePlaces.Vertices;
    /// <summary>The axes as the card writes them.</summary>
    public static readonly IReadOnlyList<string> AxisNames = ["+x", "-x", "+y", "-y", "+z", "-z"];

    /// <summary>What tools usually write, and what glTF always means. Neither OBJ nor PLY says its axes, so the author has to check them.</summary>
    public static PointFileSettings Usual(string path) => Path.GetExtension(path).ToLowerInvariant() switch
    {
        ".ply" => new(3, -2), ".fbx" => new(2, 3, .01), _ => new(2, 3)
    };

    /// <summary>What a file starts with: the axes and the unit that an FBX says, else the usual ones. A file that cannot be read says why when its points are read.</summary>
    /// <param name="path">The full path; null when nobody knows where the file is.</param>
    public static PointFileSettings Start(string? path, string name)
    {
        if (path is null || !PointFiles.IsFbx(path)) return Usual(name);
        try
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            // They stand near the beginning, before the meshes.
            var bytes = new byte[Math.Min(stream.Length, 4 << 20)];
            var read = stream.ReadAtLeast(bytes, bytes.Length, throwOnEndOfStream: false);
            return FbxPoints.Settings(FbxFile.Open(bytes[..read], stream.Length));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException) { return Usual(name); }
    }

    public static int Axis(string name) => AxisNames.Contains(name)
        ? (name[1] - 'x' + 1) * (name[0] == '-' ? -1 : 1)
        : throw new InvalidDataException($"'{name}' is no axis. Use {string.Join(", ", AxisNames)}.");

    public static string AxisName(int axis) => (axis < 0 ? "-" : "+") + "xyz"[Math.Abs(axis) - 1];

    /// <summary>
    /// The axis that the other one of up and front takes when one goes from <paramref name="old"/> to <paramref name="now"/>. It stays, unless both
    /// would lie on one axis; then it turns along: up +Y and front +Z becomes up +Z and front -Y.
    /// </summary>
    public static int Along(int now, int other, int old) => Math.Abs(now) != Math.Abs(other) ? other : now == other ? -old : old;
    public PointFileSettings WithUp(int up) => this with { Up = up, Front = Along(up, Front, Up) };
    public PointFileSettings WithFront(int front) => this with { Front = front, Up = Along(front, Up, Front) };

    /// <summary>For the right, up and front of an effect: the axis of the file, negative for the other way.</summary>
    public int[] Axes()
    {
        if (Math.Abs(Up) is < 1 or > 3 || Math.Abs(Front) is < 1 or > 3 || Math.Abs(Up) == Math.Abs(Front))
            throw new InvalidDataException("Up and Front must be two different axes.");
        // Right-handed: right = front x up. Of two axes in the order X, Y, Z, X the product is the third, else its opposite.
        var side = 6 - Math.Abs(Up) - Math.Abs(Front);
        if (Math.Abs(Up) % 3 + 1 != Math.Abs(Front)) side = -side;
        side *= -Math.Sign(Up) * Math.Sign(Front) * (Mirror ? -1 : 1);
        return [side, Up, Front];
    }

    public void Check()
    {
        _ = Axes();
        if (!double.IsFinite(MetresPerUnit) || MetresPerUnit is < 1e-9 or > 1e9)
            throw new InvalidDataException("One unit in metres must be a number above 0.");
        if (MostPoints is < 1 or > PointFiles.MaxPoints) throw new InvalidDataException($"Most points is a number from 1 to {PointFiles.MaxPoints}.");
        if (Count is < 1 or > PointFiles.MaxPoints) throw new InvalidDataException($"Count is a number from 1 to {PointFiles.MaxPoints}.");
        if (From == PointFilePlaces.Inside && Count > PointFileFill.MostPoints) throw new InvalidDataException($"Count is at most {PointFileFill.MostPoints} for points inside a model.");
        _ = Picks;
    }

    /// <summary>The values of the file that become attributes.</summary>
    public IReadOnlyList<PointFilePick> Picks => PointFilePick.Parse(Values);

    public string Describe() => string.Create(CultureInfo.InvariantCulture,
        $"{AxisName(Up)} {AxisName(Front)} {MetresPerUnit:R} {Mirror} {Origin} {MostPoints}{(Spreads ? $" {From.ToString().ToLowerInvariant()} {Count} {Seed}" : "")}") + (Values.Length == 0 ? "" : "\n" + PointFilePick.Text(Picks));
}

/// <summary>The points of a file as a card keeps them.</summary>
/// <param name="Bytes">A Point Set LFBK (docs/design/bake.md §2.1).</param>
/// <param name="InFile">The points of the file, before a cloud was thinned; the points themselves when they were spread over the faces.</param>
/// <param name="Dropped">Points of a cloud whose place is no number; scanners write them for a beam that came back from nowhere.</param>
public sealed record PointFileResult(byte[] Bytes, int Points, int InFile, int Dropped, int Triangles, int Lines, ShapeAbility Ability,
    string FileHash, float[] Size, IReadOnlyList<string> Unread, IReadOnlyList<PointFileValue> Values, int UnsureFaces, bool Moves);

/// <summary>
/// The one place where the axes and the unit of a file become those of an effect: X right, Y up, Z front, metres, left-handed.
/// After it nobody knows that the points came from a file.
/// </summary>
public static class PointFileImport
{
    // What a card can hold as text, with a little room for the project around it.
    private const long MaxBakedBytes = 48L << 20;
    private const double MaxDistance = 1e7;

    public static string Hash(byte[] file) => Convert.ToHexString(SHA256.HashData(file));

    /// <summary>The hash of a file together with the files next to it.</summary>
    public static string Hash(PointFileSource source) => source.Sides.Count == 0 ? Hash(source.Bytes)
        : Hash(Encoding.UTF8.GetBytes(Hash(source.Bytes) + string.Concat(source.Sides.Select(side => "\n" + side.Name + " " + Hash(side.Bytes)))));

    /// <summary>What the points were made from: the file and the settings. It stands in the header of the baked points.</summary>
    public static byte[] SourceHash(string fileHash, PointFileSettings settings) =>
        SHA256.HashData(Encoding.UTF8.GetBytes(fileHash + " " + settings.Describe()));

    public static PointFileResult Import(string name, byte[] file, PointFileSettings settings) =>
        Points(PointFiles.Read(name, file, Wanted(settings)), Hash(file), settings);

    /// <summary>The values that a reader has to keep for these settings.</summary>
    public static IReadOnlySet<string> Wanted(PointFileSettings settings) => settings.Picks.Select(pick => pick.Value).ToHashSet(StringComparer.Ordinal);

    /// <summary>The places and the faces of a model in an effect, for who needs nothing else of it (the SDF bake).</summary>
    public static (double[] Positions, int[] Triangles) Model(PointFileData data, PointFileSettings settings)
    {
        settings.Check();
        if (data.Triangles.Length == 0) throw new InvalidDataException("The file has no faces.");
        var axes = settings.Axes();
        var positions = new double[data.Positions.Length];
        for (var i = 0; i < positions.Length; i++) positions[i] = Place(data, axes, settings, i / 3, i % 3);
        return (positions, Outside(data.Triangles, settings));
    }

    private static double Place(PointFileData data, int[] axes, PointFileSettings settings, int point, int lane) =>
        data.Positions[point * 3 + Math.Abs(axes[lane]) - 1] * Math.Sign(axes[lane]) * settings.MetresPerUnit;

    // A mirrored space turns every triangle inside out: its last two corners change places.
    private static int[] Outside(int[] triangles, PointFileSettings settings)
    {
        var turned = (int[])triangles.Clone();
        if (!settings.Mirror)
            for (var i = 0; i < turned.Length; i += 3) (turned[i + 1], turned[i + 2]) = (turned[i + 2], turned[i + 1]);
        return turned;
    }

    public static PointFileResult Points(PointFileData data, string fileHash, PointFileSettings settings)
    {
        settings.Check();
        var axes = settings.Axes();
        var cloud = data.Triangles.Length == 0 && data.Lines.Length == 0;
        var kept = Keep(data, cloud, settings.MostPoints, out var dropped);
        if (kept.Length == 0) throw new InvalidDataException("No point of the file has a place that is a number.");
        if (kept.Length > PointFiles.MaxPoints && !settings.Spreads)
            throw new InvalidDataException($"The model has {kept.Length} points. A Point Set holds {PointFiles.MaxPoints}; make the model simpler in the tool that wrote it.");

        var low = new double[3];
        var high = new double[3];
        for (var lane = 0; lane < 3; lane++)
        {
            (low[lane], high[lane]) = (double.PositiveInfinity, double.NegativeInfinity);
            foreach (var point in kept)
            {
                var value = Place(data, axes, settings, point, lane);
                (low[lane], high[lane]) = (Math.Min(low[lane], value), Math.Max(high[lane], value));
            }
        }
        // Taken off before anything is rounded: a scan can lie hundreds of kilometres from its zero.
        var zero = settings.Origin == PointFileOrigin.File ? [0d, 0, 0]
            : new[] { (low[0] + high[0]) / 2, settings.Origin == PointFileOrigin.Bottom ? low[1] : (low[1] + high[1]) / 2, (low[2] + high[2]) / 2 };
        for (var lane = 0; lane < 3; lane++)
        {
            (low[lane], high[lane]) = (low[lane] - zero[lane], high[lane] - zero[lane]);
            if (!(Math.Abs(low[lane]) <= MaxDistance && Math.Abs(high[lane]) <= MaxDistance && high[lane] - low[lane] <= MaxDistance))
                throw new InvalidDataException("The points lie more than 10,000 km from the zero of the file. Set Origin to the middle, or check the unit.");
        }

        // The zero and the size are those of the model, so that another count or seed does not move it.
        if (settings.Spreads)
        {
            var rotations = settings.Picks.Where(pick => pick.Name == "Rotation").Select(pick => pick.Value).ToHashSet(StringComparer.Ordinal);
            data = settings.From == PointFilePlaces.Inside ? PointFileFill.Inside(data, settings.Count, settings.Seed, rotations) : PointFileSpread.Over(data, settings.Count, settings.Seed, rotations);
            (kept, cloud) = ([.. Enumerable.Range(0, data.Count)], true);
        }

        var normals = data.Triangles.Length > 0 ? FaceNormals(data) : null;
        var values = new float[kept.Length * BakeFile.PointChannels];
        for (var i = 0; i < kept.Length; i++)
        {
            var point = kept[i];
            var row = values.AsSpan(i * BakeFile.PointChannels, BakeFile.PointChannels);
            for (var lane = 0; lane < 3; lane++) row[lane] = (float)(Place(data, axes, settings, point, lane) - zero[lane]);
            var normal = Unit(data.Normals, point) ?? Unit(normals, point);
            for (var lane = 0; lane < 3; lane++)
                row[3 + lane] = normal is null ? lane == 1 ? 1 : 0 : normal[Math.Abs(axes[lane]) - 1] * Math.Sign(axes[lane]);
            for (var lane = 0; lane < 4; lane++) row[6 + lane] = Finite(data.Colors, point * 4 + lane, 1);
            for (var lane = 0; lane < 2; lane++) row[10 + lane] = Finite(data.Uvs, point * 2 + lane, 0);
        }

        var columns = Columns(data, kept, axes, settings);

        var indices = Array.ConvertAll(cloud ? [] : data.Triangles.Length > 0 ? Outside(data.Triangles, settings) : data.Lines, index => (uint)index);

        var size = low.Zip(high, (a, b) => b - a).ToArray();
        if (BakeFile.HeaderBytes + values.Length * 4L + indices.Length * 4L + columns.Sum(column => column.Values.Length * 4L) + 12 > MaxBakedBytes)
            throw new InvalidDataException($"The points take more than {MaxBakedBytes >> 20} MB in the effect. Make the model simpler in the tool that wrote it.");
        var bytes = BakeFile.WritePoints(low, size, SourceHash(fileHash, settings), values,
            cloud ? BakeFile.Primitive.Points : data.Triangles.Length > 0 ? BakeFile.Primitive.Triangles : BakeFile.Primitive.Lines, indices, columns);
        return new(bytes, kept.Length, data.Count, dropped, data.Triangles.Length / 3, data.Lines.Length / 2,
            cloud ? ShapeAbility.Points : data.Lines.Length > 0 ? ShapeAbility.Lines : ShapeAbility.Surface,
            fileHash, Array.ConvertAll(size, value => (float)value), data.Unread, data.Values, data.UnsureFaces, data.Moves);
    }

    // The chosen values. They are plain numbers, except under the names that mean a direction or a length here (#367): those turn with
    // the axes and scale with the unit, like the same names of points from the game.
    private static BakeFile.PointColumn[] Columns(PointFileData data, int[] kept, int[] axes, PointFileSettings settings) => [.. settings.Picks.Select(pick =>
    {
        var value = data.Values.FirstOrDefault(value => value.Name == pick.Value) ?? throw new InvalidDataException(
            $"The file has no value '{pick.Value}' for the attribute '{pick.Name}'." + (data.Values.Count == 0 ? "" : $" It has {string.Join(", ", data.Values.Take(12).Select(item => item.Name))}."));
        var numbers = value.Numbers ?? throw new InvalidOperationException($"'{value.Name}' was not read.");
        if (PointFilePick.ReservedWidth(pick.Name) is { } width && width != value.Width)
            throw new InvalidDataException($"An attribute named '{pick.Name}' has {width} numbers here, and '{pick.Value}' of the file has {value.Width}. Give it another name.");
        var column = new float[kept.Length * value.Width];
        for (var i = 0; i < kept.Length; i++)
        {
            var row = column.AsSpan(i * value.Width, value.Width);
            for (var lane = 0; lane < row.Length; lane++) row[lane] = Finite(numbers, kept[i] * value.Width + lane, 0);
            switch (pick.Name)
            {
                case "Velocity":
                    Turn(row, settings.MetresPerUnit);
                    break;
                case "Rotation": // a quaternion x, y, z, w: a mirrored space turns the other way around
                    Turn(row, settings.Mirror ? 1 : -1);
                    break;
                case "Radius":
                    row[0] = Fit(row[0] * settings.MetresPerUnit);
                    break;
            }
        }
        return new BakeFile.PointColumn(pick.Name, value.Width, column);

        void Turn(Span<float> row, double scale)
        {
            var (x, y, z) = (row[0], row[1], row[2]);
            for (var lane = 0; lane < 3; lane++) row[lane] = Fit((Math.Abs(axes[lane]) switch { 1 => x, 2 => y, _ => z }) * Math.Sign(axes[lane]) * scale);
        }
        static float Fit(double number) => (float)Math.Clamp(number, float.MinValue, float.MaxValue);
    })];

    // The points that stay. A model keeps all of them. A cloud loses those without a place, and is thinned evenly: one point out of
    // each run of its neighbours in the file, always the same one.
    private static int[] Keep(PointFileData data, bool cloud, int most, out int dropped)
    {
        dropped = 0;
        var good = new List<int>(data.Count);
        for (var point = 0; point < data.Count; point++)
        {
            var at = point * 3;
            if (double.IsFinite(data.Positions[at]) && double.IsFinite(data.Positions[at + 1]) && double.IsFinite(data.Positions[at + 2])) good.Add(point);
            else if (cloud) dropped++;
            else throw new InvalidDataException($"Point {point} of the model has a place that is not a number.");
        }
        if (!cloud || good.Count <= most) return [.. good];
        var kept = new int[most];
        for (var i = 0; i < most; i++)
        {
            var start = (int)((long)i * good.Count / most);
            var end = (int)((long)(i + 1) * good.Count / most);
            // By chance, so that a scan written in rows does not show a pattern.
            kept[i] = good[start + (int)(CoreRandom.Word(0, (uint)i) % (uint)(end - start))];
        }
        return kept;
    }

    private static float Finite(float[]? values, int at, float missing) => values is not null && float.IsFinite(values[at]) ? values[at] : missing;

    internal static float[]? Unit(float[]? normals, int point)
    {
        if (normals is null) return null;
        double x = normals[point * 3], y = normals[point * 3 + 1], z = normals[point * 3 + 2];
        var length = Math.Sqrt(x * x + y * y + z * z);
        return length > 1e-30 && double.IsFinite(length) ? [(float)(x / length), (float)(y / length), (float)(z / length)] : null;
    }

    // Smooth normals from the faces, each face by its area. Points made from one vertex of the file share theirs, so that the edge
    // of a UV island does not show.
    internal static float[] FaceNormals(PointFileData data)
    {
        int Vertex(int point) => data.Vertices is { } vertices ? vertices[point] : point;
        var sums = new Dictionary<int, (double X, double Y, double Z)>();
        for (var i = 0; i < data.Triangles.Length; i += 3)
        {
            var (a, b, c) = (data.Triangles[i] * 3, data.Triangles[i + 1] * 3, data.Triangles[i + 2] * 3);
            var p = data.Positions;
            var (ux, uy, uz) = (p[b] - p[a], p[b + 1] - p[a + 1], p[b + 2] - p[a + 2]);
            var (vx, vy, vz) = (p[c] - p[a], p[c + 1] - p[a + 1], p[c + 2] - p[a + 2]);
            var (x, y, z) = (uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx);
            foreach (var corner in (ReadOnlySpan<int>)[data.Triangles[i], data.Triangles[i + 1], data.Triangles[i + 2]])
            {
                var sum = sums.GetValueOrDefault(Vertex(corner));
                sums[Vertex(corner)] = (sum.X + x, sum.Y + y, sum.Z + z);
            }
        }
        var normals = new float[data.Count * 3];
        for (var point = 0; point < data.Count; point++)
        {
            var (x, y, z) = sums.GetValueOrDefault(Vertex(point));
            var length = Math.Sqrt(x * x + y * y + z * z);
            if (!(length > 0) || !double.IsFinite(length)) continue;
            (normals[point * 3], normals[point * 3 + 1], normals[point * 3 + 2]) = ((float)(x / length), (float)(y / length), (float)(z / length));
        }
        return normals;
    }
}
