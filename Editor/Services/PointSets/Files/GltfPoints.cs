using LiberaFx.Services.Files;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// The points of a glTF (#115): every mesh of its scene, at the place where its nodes put it, in its rest pose. Like the points of an OBJ
/// they come in the order in which the faces use them, and a vertex that no face uses is none.
/// </summary>
public static class GltfPoints
{
    // One mesh can stand at any number of places, and many meshes can show the same bytes: what all of them together may read.
    private const long MostRead = 64L << 20;

    private enum Kind { Points, Lines, Triangles }
    private readonly record struct Part(GltfNode Node, GltfPrimitive Primitive, Kind Kind);

    public static PointFileData Read(GltfFile file, IReadOnlySet<string>? wanted = null)
    {
        var parts = new List<Part>();
        foreach (var node in file.SceneNodes.Select(index => file.Nodes[index]))
            if (node.Mesh is { } mesh)
                foreach (var primitive in file.Meshes[mesh].Primitives)
                    if (file.VertexCount(primitive) > 0)
                        parts.Add(new(node, primitive, primitive.Mode switch { 0 => Kind.Points, 1 or 2 or 3 => Kind.Lines, _ => Kind.Triangles }));
        if (parts.Count == 0) throw new InvalidDataException("glTF: the scene of the file shows no shape.");
        // As in the other formats: a model has faces only, lines count without faces, and points without both.
        var kind = parts.Max(part => part.Kind);
        var unread = new SortedSet<string>(StringComparer.Ordinal);
        foreach (var part in parts.Where(part => part.Kind != kind)) unread.Add(part.Kind == Kind.Lines ? "lines" : "points");
        parts.RemoveAll(part => part.Kind != kind);
        var values = Values(file, parts, unread);

        // What the parts hold is counted before any of it is read.
        long read = 0;
        foreach (var part in parts)
            if ((read += file.VertexCount(part.Primitive) + (part.Primitive.Indices is { } indices ? file.Count(indices) : 0L)) > MostRead)
                throw new InvalidDataException("glTF: the scene is too large. Export a simpler one.");

        var made = new Made(kind == Kind.Points ? PointFiles.MaxCloudPoints : PointFiles.MaxPoints, values, wanted);
        var skins = new Dictionary<int, double[][]>();
        foreach (var part in parts) Add(file, part, made, skins);
        if (made.Count == 0) throw new InvalidDataException("glTF: the scene of the file shows no shape.");
        var corners = made.Corners.ToArray();
        return new PointFileData
        {
            Format = "glTF", Positions = [.. made.Positions], Normals = made.HasNormals ? [.. made.Normals] : null, Colors = made.HasColors ? [.. made.Colors] : null,
            Uvs = made.HasUvs ? [.. made.Uvs] : null, Triangles = kind == Kind.Triangles ? corners : [], Lines = kind == Kind.Lines ? corners : [],
            Values = [.. values.Select((value, index) => value with { Numbers = made.Values[index]?.ToArray() })], Unread = [.. unread],
            Moves = file.Root.TryGetProperty("animations", out var animations) && animations.ValueKind == System.Text.Json.JsonValueKind.Array && animations.GetArrayLength() > 0
                || parts.Any(part => part.Node.Skin is not null)
        };
    }

    // The points as they are gathered. A part without colours is white, one without a normal or a value has zeros.
    private sealed class Made(int most, List<PointFileValue> values, IReadOnlySet<string>? wanted)
    {
        public readonly List<double> Positions = [];
        public readonly List<float> Normals = [], Colors = [], Uvs = [];
        public readonly List<int> Corners = [];
        public readonly List<float>?[] Values = [.. values.Select(value => wanted?.Contains(value.Name) == true ? new List<float>() : null)];
        public bool HasNormals, HasColors, HasUvs;
        public int Count => Positions.Count / 3;
        public string ValueName(int index) => values[index].Name;
        public int ValueWidth(int index) => values[index].Width;
        public int Next() => Count < most ? Count : throw new InvalidDataException($"The scene of the file has more than {most} points. Make it simpler in the tool that wrote it.");
    }

    // Own values of a file begin with "_". One name has one width, that of its first part.
    private static List<PointFileValue> Values(GltfFile file, List<Part> parts, SortedSet<string> unread)
    {
        var values = new List<PointFileValue>();
        foreach (var (name, accessor) in parts.SelectMany(part => part.Primitive.Attributes))
        {
            if (name is "POSITION" or "NORMAL" or "TEXCOORD_0" or "COLOR_0" || name.StartsWith("JOINTS_", StringComparison.Ordinal) || name.StartsWith("WEIGHTS_", StringComparison.Ordinal)) continue;
            var known = values.Find(value => value.Name == name);
            var fits = name.StartsWith('_') && name.Length <= PointFilePick.MaxFileName && !name.Any(letter => char.IsControl(letter) || char.IsWhiteSpace(letter)) && file.Width(accessor) <= 4;
            if (!fits || known is not null && known.Width != file.Width(accessor)) unread.Add(name.Length > PointFilePick.MaxFileName ? GltfJson.Short(name) : name);
            else if (known is null) values.Add(new(name, file.Width(accessor)));
        }
        return values;
    }

    private static void Add(GltfFile file, Part part, Made made, Dictionary<int, double[][]> skins)
    {
        var primitive = part.Primitive;
        var count = file.VertexCount(primitive);
        var used = part.Kind switch { Kind.Triangles => file.Triangles(primitive), Kind.Lines => file.Lines(primitive), _ => null };
        if (used is not null && (made.Corners.Count + (long)used.Length) / (part.Kind == Kind.Lines ? 2 : 3) > PointFiles.MaxTriangles)
            throw new InvalidDataException($"The scene of the file has more than {PointFiles.MaxTriangles} {(part.Kind == Kind.Lines ? "lines" : "triangles")}. Make it simpler in the tool that wrote it.");

        float[]? Floats(string name, int? width = null) => primitive.Attributes.TryGetValue(name, out var accessor) ? file.Floats(accessor, width ?? file.Width(accessor)) : null;
        var positions = Array.ConvertAll(Floats("POSITION", 3)!, value => (double)value);
        var normals = Floats("NORMAL", 3);
        Morph(file, part, positions, normals);
        var colors = Floats("COLOR_0");
        var channels = colors is null ? 0 : colors.Length / count;
        if (colors is not null && channels is not (3 or 4)) throw GltfJson.Fault(primitive.Where, "COLOR_0 has neither 3 nor 4 numbers.");
        var uvs = Floats("TEXCOORD_0", 2);
        var values = made.Values.Select((target, index) => target is null || !primitive.Attributes.TryGetValue(made.ValueName(index), out var accessor) ? null
            : file.Width(accessor) == made.ValueWidth(index) ? file.Floats(accessor, made.ValueWidth(index)) : null).ToArray();
        var place = Placer(file, part, count, skins);

        // The number that a vertex gets among all points, from its first use on.
        var ids = new int[count];
        Array.Fill(ids, -1);
        int Point(int vertex)
        {
            if (ids[vertex] >= 0) return ids[vertex];
            ids[vertex] = made.Next();
            var matrix = place(vertex);
            var (x, y, z) = (positions[vertex * 3], positions[vertex * 3 + 1], positions[vertex * 3 + 2]);
            for (var lane = 0; lane < 3; lane++) made.Positions.Add(matrix[lane] * x + matrix[4 + lane] * y + matrix[8 + lane] * z + matrix[12 + lane]);
            made.Normals.AddRange(normals is null ? [0, 0, 0] : Turned(matrix, normals[vertex * 3], normals[vertex * 3 + 1], normals[vertex * 3 + 2]));
            for (var lane = 0; lane < 4; lane++) made.Colors.Add(lane < channels ? colors![vertex * channels + lane] : 1);
            for (var lane = 0; lane < 2; lane++) made.Uvs.Add(uvs is null ? 0 : uvs[vertex * 2 + lane]);
            for (var value = 0; value < values.Length; value++)
                for (var lane = 0; lane < made.ValueWidth(value); lane++) made.Values[value]?.Add(values[value] is { } numbers ? numbers[vertex * made.ValueWidth(value) + lane] : 0);
            return ids[vertex];
        }
        made.HasNormals |= normals is not null;
        made.HasColors |= colors is not null;
        made.HasUvs |= uvs is not null;
        if (used is null)
        {
            for (var vertex = 0; vertex < count; vertex++) Point(vertex);
            return;
        }
        for (var i = 0; i < used.Length; i += part.Kind == Kind.Lines ? 2 : 3)
        {
            var (a, b) = (Point(used[i]), Point(used[i + 1]));
            made.Corners.Add(a);
            if (part.Kind == Kind.Lines) { made.Corners.Add(b); continue; }
            var c = Point(used[i + 2]);
            // A node that mirrors turns its faces inside out, so the file means them the other way around.
            var mirrored = Determinant(place(used[i])) < 0;
            made.Corners.Add(mirrored ? c : b);
            made.Corners.Add(mirrored ? b : c);
        }
    }

    // The rest pose of a mesh that changes its shape: each target by its weight.
    private static void Morph(GltfFile file, Part part, double[] positions, float[]? normals)
    {
        for (var target = 0; target < part.Primitive.Targets.Count; target++)
        {
            var weight = target < part.Node.Weights.Length ? part.Node.Weights[target] : 0;
            if (weight == 0) continue;
            var changes = part.Primitive.Targets[target];
            if (changes.TryGetValue("POSITION", out var moved))
            {
                var by = file.Floats(moved, 3);
                for (var i = 0; i < by.Length; i++) positions[i] += (double)by[i] * weight;
            }
            if (normals is null || !changes.TryGetValue("NORMAL", out var turned)) continue;
            var turn = file.Floats(turned, 3);
            for (var i = 0; i < turn.Length; i++) normals[i] += turn[i] * weight;
        }
    }

    // The matrix of each vertex: that of the node or, with bones, the mean of its joints by their weights.
    private static Func<int, double[]> Placer(GltfFile file, Part part, int count, Dictionary<int, double[][]> skins)
    {
        var world = file.World(part.Node.Index);
        if (part.Node.Skin is not { } skin) return _ => world;
        if (!skins.TryGetValue(skin, out var joints)) skins.Add(skin, joints = file.JointMatrices(skin));
        var sets = new List<(int[] Joints, float[] Weights)>();
        for (var set = 0; part.Primitive.Attributes.TryGetValue("JOINTS_" + set, out var names) && part.Primitive.Attributes.TryGetValue("WEIGHTS_" + set, out var weights); set++)
            sets.Add((file.Indices(names, 4), file.Floats(weights, 4)));
        if (sets.Count == 0) return _ => world;
        foreach (var joint in sets.SelectMany(set => set.Joints))
            if (joint >= joints.Length) throw GltfJson.Fault(part.Primitive.Where, $"a vertex names joint {joint}, and the skin has {joints.Length}.");
        var (known, matrix) = (-1, world);
        return vertex =>
        {
            if (vertex == known) return matrix;
            var (sum, total) = (new double[16], 0d);
            foreach (var (names, weights) in sets)
                for (var lane = vertex * 4; lane < vertex * 4 + 4; lane++)
                {
                    if (!(weights[lane] > 0)) continue;
                    total += weights[lane];
                    for (var i = 0; i < 16; i++) sum[i] += joints[names[lane]][i] * weights[lane];
                }
            for (var i = 0; i < 16; i++) sum[i] = total > 0 ? sum[i] / total : world[i];
            (known, matrix) = (vertex, sum);
            return matrix;
        };
    }

    internal static double Determinant(double[] m) =>
        m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5]);

    // A normal stays square to its face also under a scale that is not even: it turns with the cofactors of the matrix.
    internal static float[] Turned(double[] m, double x, double y, double z)
    {
        var side = Determinant(m) < 0 ? -1 : 1;
        double[] turned =
        [
            (m[5] * m[10] - m[6] * m[9]) * x + (m[2] * m[9] - m[1] * m[10]) * y + (m[1] * m[6] - m[2] * m[5]) * z,
            (m[6] * m[8] - m[4] * m[10]) * x + (m[0] * m[10] - m[2] * m[8]) * y + (m[2] * m[4] - m[0] * m[6]) * z,
            (m[4] * m[9] - m[5] * m[8]) * x + (m[1] * m[8] - m[0] * m[9]) * y + (m[0] * m[5] - m[1] * m[4]) * z
        ];
        var length = Math.Sqrt(turned.Sum(value => value * value));
        return length > 0 && double.IsFinite(length) ? Array.ConvertAll(turned, value => (float)(value / length * side)) : [0, 0, 0];
    }
}
