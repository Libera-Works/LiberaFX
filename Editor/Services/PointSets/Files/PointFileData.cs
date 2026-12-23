using LiberaFx.Services.Files;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// What a file holds (#115, docs/design/point-files.md), still in the file's own axes and unit. Only the reader of its format has
/// seen the file; <see cref="PointFileImport"/> turns this into the points of an effect.
/// </summary>
public sealed class PointFileData
{
    public required string Format { get; init; }
    /// <summary>x, y, z of each point.</summary>
    public required double[] Positions { get; init; }
    /// <summary>x, y, z of each point; 0, 0, 0 where the file has none. Null when it has none at all.</summary>
    public float[]? Normals { get; init; }
    /// <summary>Linear red, green, blue and alpha of each point.</summary>
    public float[]? Colors { get; init; }
    /// <summary>u and v of each point, with V 0 at the top.</summary>
    public float[]? Uvs { get; init; }
    /// <summary>Three points a triangle. (b - a) x (c - a) points outside, in any space.</summary>
    public int[] Triangles { get; init; } = [];
    /// <summary>Faces that <see cref="FaceCut"/> could not cut into triangles for sure.</summary>
    public int UnsureFaces { get; init; }
    /// <summary>The file has an animation, or bones: its rest pose was taken.</summary>
    public bool Moves { get; init; }
    /// <summary>Two points a line; empty when the file has faces.</summary>
    public int[] Lines { get; init; } = [];
    /// <summary>The vertex of the file each point was made from, where one vertex can give several points. Null: one each.</summary>
    public int[]? Vertices { get; init; }
    /// <summary>The other numbers of each point, by their name in the file. A reader fills only those it was asked for.</summary>
    public IReadOnlyList<PointFileValue> Values { get; init; } = [];
    /// <summary>What the file has and nobody can read, by its name in the file.</summary>
    public IReadOnlyList<string> Unread { get; init; } = [];

    public int Count => Positions.Length / 3;
}

/// <summary>
/// A value that a file gives to each point beside its place, normal, colour and UV: 1 to 4 numbers. <paramref name="Numbers"/> is null
/// when nobody asked for it: a file can have hundreds of them.
/// </summary>
public sealed record PointFileValue(string Name, int Width, float[]? Numbers = null);

/// <summary>A file as it was on the disk. <paramref name="Sides"/>: the files next to a .gltf, by their names in it.</summary>
public sealed record PointFileSource(string Name, byte[] Bytes, IReadOnlyList<(string Name, byte[] Bytes)> Sides);

/// <summary>The limits and the choice of a reader. A file is data that nobody should trust: every fault is an InvalidDataException.</summary>
public static class PointFiles
{
    public const long MaxBytes = 256L << 20;
    /// <summary>The points of a cloud before it is thinned.</summary>
    public const int MaxCloudPoints = 8_000_000;
    /// <summary>What a Point Set of the runtime holds (Core LbPointSet.cpp).</summary>
    public const int MaxPoints = 1_000_000;
    public const int MaxTriangles = 2_000_000;
    public static readonly IReadOnlyList<string> Extensions = [".obj", ".ply", ".glb", ".gltf", ".fbx"];

    public static bool Supports(string path) => Extensions.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase);

    /// <summary>Whether files with this ending say their axes and their unit: glTF fixes them, and each FBX has its own.</summary>
    public static bool SaysAxes(string path) => IsGltf(path) || IsFbx(path);
    public static bool IsFbx(string path) => Path.GetExtension(path).Equals(".fbx", StringComparison.OrdinalIgnoreCase);
    private static bool IsGltf(string path) => Path.GetExtension(path).ToLowerInvariant() is ".glb" or ".gltf";

    /// <summary>The bytes of a file and, for a .gltf, of the files next to it that hold its numbers.</summary>
    public static PointFileSource Open(string path)
    {
        if (!Supports(path)) throw new InvalidDataException($"'{Path.GetExtension(path)}' files are not read. Use {string.Join(", ", Extensions)}.");
        var bytes = Load(path);
        if (!IsGltf(path)) return new(Path.GetFileName(path), bytes, []);
        var sides = new List<(string Name, byte[] Bytes)>();
        var total = bytes.LongLength;
        foreach (var name in GltfFile.Read(bytes).SideNames())
        {
            var side = GltfFile.SidePath(path, name);
            if (!File.Exists(side)) continue; // a file with pictures only is not missed; the reader names one that it needs
            if ((total += new FileInfo(side).Length) > MaxBytes) throw new InvalidDataException($"The file and the files next to it have more than {MaxBytes >> 20} MB.");
            sides.Add((name, Load(side)));
        }
        return new(Path.GetFileName(path), bytes, sides);
    }

    /// <summary>The bytes of a file, never more than <see cref="MaxBytes"/>, also when it grows while it is read.</summary>
    public static byte[] Load(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (stream.Length > MaxBytes)
            throw new InvalidDataException($"The file has {stream.Length / (1 << 20)} MB. At most {MaxBytes >> 20} MB are read.");
        var bytes = new byte[stream.Length];
        var read = stream.ReadAtLeast(bytes, bytes.Length, throwOnEndOfStream: false);
        return read == bytes.Length ? bytes : bytes[..read];
    }

    /// <summary>Reads a file by the ending of its name, with the numbers of the values named in <paramref name="wanted"/>.</summary>
    public static PointFileData Read(PointFileSource source, IReadOnlySet<string>? wanted = null) => IsGltf(source.Name)
        ? GltfPoints.Read(GltfFile.Read(source.Bytes, name => source.Sides.FirstOrDefault(side => side.Name == name).Bytes), wanted)
        : Read(source.Name, source.Bytes, wanted);

    public static PointFileData Read(string name, byte[] bytes, IReadOnlySet<string>? wanted = null) => Path.GetExtension(name).ToLowerInvariant() switch
    {
        ".obj" => ObjFile.Read(bytes),
        ".ply" => PlyFile.Read(bytes, wanted),
        ".glb" or ".gltf" => GltfPoints.Read(GltfFile.Read(bytes), wanted),
        ".fbx" => FbxPoints.Read(bytes),
        var other => throw new InvalidDataException($"'{other}' files are not read. Use {string.Join(", ", Extensions)}.")
    };

    /// <summary>A colour as a screen shows it, made linear.</summary>
    internal static float Linear(double value)
    {
        var c = Math.Clamp(value, 0, 1);
        return (float)(c <= .04045 ? c / 12.92 : Math.Pow((c + .055) / 1.055, 2.4));
    }

    /// <summary>What a damaged file writes into a message: short, and without control characters.</summary>
    internal static string Quote(ReadOnlySpan<byte> text)
    {
        var shown = text[..Math.Min(text.Length, 32)];
        var result = new char[shown.Length];
        for (var i = 0; i < shown.Length; i++) result[i] = shown[i] is >= 32 and < 127 ? (char)shown[i] : '?';
        return "'" + new string(result) + (text.Length > 32 ? "…'" : "'");
    }
}
