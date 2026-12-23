using LiberaFx.Services.Files;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// The points of an FBX (#115): every mesh of its scene, where the scene puts it, in its rest pose. A vertex of a mesh gives one point for each
/// normal, UV and colour that its corners have, and none when no face uses it. <see cref="FaceCut"/> cuts faces with more than three corners.
/// </summary>
public static class FbxPoints
{
    private static readonly HashSet<string> Space = new(StringComparer.Ordinal) { "UpAxis", "UpAxisSign", "FrontAxis", "FrontAxisSign", "CoordAxis", "CoordAxisSign", "UnitScaleFactor" };

    // A corner as a point has it: its vertex, and all that differs between the faces around it.
    private readonly record struct Corner(int Vertex, float X, float Y, float Z, float U, float V, float R, float G, float B, float A);

    private sealed class Mesh
    {
        public double[] Positions = [];
        public List<Corner> Points = [];
        public List<int> Triangles = [];
        public bool HasNormals, HasColors, HasUvs;
        public int Unsure;
    }

    /// <summary>The axes and the unit that the file says; the usual ones where it says nothing that can be.</summary>
    public static PointFileSettings Settings(FbxFile file)
    {
        var usual = new PointFileSettings(2, 3, .01);
        foreach (var record in file.Top())
        {
            if (record.Name is "Objects") break;
            if (record.Name != "GlobalSettings") continue;
            var values = FbxScene.Values(file, record, [], Space);
            int Axis(string name) => values.TryGetValue(name, out var axis) && axis[0] is 0 or 1 or 2 ? ((int)values[name][0] + 1) * (values.TryGetValue(name + "Sign", out var sign) && sign[0] < 0 ? -1 : 1) : 0;
            // A unit is so many centimetres.
            if (values.TryGetValue("UnitScaleFactor", out var unit) && unit[0] is > 1e-6 and < 1e8) usual = usual with { MetresPerUnit = unit[0] / 100 };
            var (side, up, front) = (Axis("CoordAxis"), Axis("UpAxis"), Axis("FrontAxis"));
            if (up == 0 || front == 0 || Math.Abs(up) == Math.Abs(front)) return usual;
            usual = usual with { Up = up, Front = front };
            // The right of an effect is the left of who looks at the front, and that is where a right-handed file has the other end of its side.
            return Math.Abs(side) == Math.Abs(usual.Axes()[0]) ? usual with { Mirror = usual.Axes()[0] == side } : usual;
        }
        return usual;
    }

    public static PointFileData Read(byte[] bytes)
    {
        var file = FbxFile.Open(bytes);
        var scene = FbxScene.Read(file);
        var positions = new List<double>();
        List<float> normals = [], colors = [], uvs = [];
        var triangles = new List<int>();
        var (hasNormals, hasColors, hasUvs, unsure) = (false, false, false, 0);
        foreach (var (record, places) in scene.Meshes())
        {
            if (Build(file, record, scene.Unread) is not { } mesh) continue;
            if (positions.Count / 3 + (long)mesh.Points.Count * places.Count > PointFiles.MaxPoints || triangles.Count / 3 + (long)mesh.Triangles.Count / 3 * places.Count > PointFiles.MaxTriangles)
                throw new InvalidDataException($"The scene of the file has more than {PointFiles.MaxPoints} points or {PointFiles.MaxTriangles} triangles. Make it simpler in the tool that wrote it.");
            hasNormals |= mesh.HasNormals;
            hasColors |= mesh.HasColors;
            hasUvs |= mesh.HasUvs;
            foreach (var place in places)
            {
                var first = positions.Count / 3;
                foreach (var point in mesh.Points)
                {
                    var (x, y, z) = (mesh.Positions[point.Vertex * 3], mesh.Positions[point.Vertex * 3 + 1], mesh.Positions[point.Vertex * 3 + 2]);
                    for (var lane = 0; lane < 3; lane++) positions.Add(place[lane] * x + place[4 + lane] * y + place[8 + lane] * z + place[12 + lane]);
                    normals.AddRange(mesh.HasNormals ? GltfPoints.Turned(place, point.X, point.Y, point.Z) : [0, 0, 0]);
                    colors.AddRange([point.R, point.G, point.B, point.A]);
                    uvs.AddRange([point.U, point.V]);
                }
                // A place that mirrors turns the faces inside out, so the file means them the other way around.
                var mirrored = GltfPoints.Determinant(place) < 0;
                for (var i = 0; i < mesh.Triangles.Count; i += 3)
                    triangles.AddRange([first + mesh.Triangles[i], first + mesh.Triangles[i + (mirrored ? 2 : 1)], first + mesh.Triangles[i + (mirrored ? 1 : 2)]]);
                unsure += mesh.Unsure;
            }
        }
        if (triangles.Count == 0) throw new InvalidDataException("FBX: the scene of the file has no mesh with faces." + (scene.Unread.Count == 0 ? "" : $" It has {string.Join(", ", scene.Unread.Take(8))}, which is not read."));
        return new()
        {
            Format = "FBX", Positions = [.. positions], Normals = hasNormals ? [.. normals] : null, Colors = hasColors ? [.. colors] : null, Uvs = hasUvs ? [.. uvs] : null,
            Triangles = [.. triangles], UnsureFaces = unsure, Unread = [.. scene.Unread], Moves = scene.Moves
        };
    }

    // One mesh in its own space, or null when it has no faces.
    private static Mesh? Build(FbxFile file, FbxRecord record, SortedSet<string> unread)
    {
        if (file.Child(record, "Vertices") is not { } vertices || file.Child(record, "PolygonVertexIndex") is not { } polygons) return null;
        var mesh = new Mesh { Positions = file.Doubles(vertices, PointFiles.MaxPoints * 3) };
        // The last corner of a face is written as its opposite, less one.
        var corners = file.Whole(polygons, PointFiles.MaxTriangles * 3);
        if (corners.Length == 0) return null;
        if (mesh.Positions.Length % 3 != 0) throw FbxFile.Fault(vertices, "a vertex has no three numbers.");
        if (corners[^1] >= 0) throw FbxFile.Fault(polygons, "the last face has no end.");
        var count = mesh.Positions.Length / 3;
        foreach (var corner in corners)
            if ((corner < 0 ? ~corner : corner) >= count) throw FbxFile.Fault(polygons, $"a face names vertex {(corner < 0 ? ~corner : corner)}, and the mesh has {count}.");

        var normals = Layer.Read(file, record, "LayerElementNormal", "Normals", "NormalsIndex", 3, unread);
        var uvs = Layer.Read(file, record, "LayerElementUV", "UV", "UVIndex", 2, unread);
        var colors = Layer.Read(file, record, "LayerElementColor", "Colors", "ColorIndex", 4, unread);
        (mesh.HasNormals, mesh.HasUvs, mesh.HasColors) = (normals is not null, uvs is not null, colors is not null);

        var ids = new Dictionary<Corner, int>();
        var fans = new List<FaceCut.Fan>();
        var (start, face) = (0, 0);
        for (var end = 0; end < corners.Length; end++)
        {
            if (corners[end] >= 0) continue;
            if (end - start >= 2) // one or two corners are a point or an edge
            {
                if (mesh.Triangles.Count / 3 + (end - start - 1) > PointFiles.MaxTriangles) throw FbxFile.Fault(polygons, $"the mesh has more than {PointFiles.MaxTriangles} triangles. Make it simpler in the tool that wrote it.");
                if (end - start > 2) fans.Add(new(mesh.Triangles.Count, end - start + 1));
                var (first, before) = (Point(start), Point(start + 1));
                for (var corner = start + 2; corner <= end; corner++)
                {
                    var next = Point(corner);
                    mesh.Triangles.AddRange([first, before, next]);
                    before = next;
                }
            }
            (start, face) = (end + 1, face + 1);
        }
        var places = new double[mesh.Points.Count * 3];
        for (var i = 0; i < places.Length; i++) places[i] = mesh.Positions[mesh.Points[i / 3].Vertex * 3 + i % 3];
        mesh.Unsure = FaceCut.Repair(mesh.Triangles, fans, places);
        return mesh;

        int Point(int corner)
        {
            var vertex = corners[corner] < 0 ? ~corners[corner] : corners[corner];
            var normal = normals is null ? default : normals.At(corner, vertex, face);
            var uv = uvs is null ? default : uvs.At(corner, vertex, face);
            var color = colors is null ? default : colors.At(corner, vertex, face);
            // V counts from the bottom, and colours are as a screen shows them.
            var point = new Corner(vertex, normal.Length == 0 ? 0 : normal[0], normal.Length == 0 ? 0 : normal[1], normal.Length == 0 ? 0 : normal[2], uv.Length == 0 ? 0 : uv[0], uv.Length == 0 ? 0 : 1 - uv[1],
                color.Length == 0 ? 1 : PointFiles.Linear(color[0]), color.Length == 0 ? 1 : PointFiles.Linear(color[1]), color.Length == 0 ? 1 : PointFiles.Linear(color[2]), color.Length == 0 ? 1 : color[3]);
            if (ids.TryGetValue(point, out var id)) return id;
            ids.Add(point, id = mesh.Points.Count);
            mesh.Points.Add(point);
            return id;
        }
    }

    // What the faces have beside their vertices: one row for a corner, a vertex, a face or the whole mesh, named directly or by a second list.
    private sealed class Layer
    {
        private enum Of { Corner, Vertex, Face, All }
        private FbxRecord _record;
        private Of _of;
        private float[] _data = [];
        private int[]? _index;
        private int _width;

        public static Layer? Read(FbxFile file, FbxRecord mesh, string name, string data, string index, int width, SortedSet<string> unread)
        {
            Layer? layer = null;
            foreach (var record in file.Children(mesh))
            {
                if (record.Name != name) continue;
                if (layer is not null) { unread.Add(name == "LayerElementUV" ? "more UV sets" : "more colours or normals"); break; }
                if (file.Child(record, data) is not { } list) continue;
                Of? of = (file.Child(record, "MappingInformationType") is { } mapping ? file.Text(mapping, 0) : "") switch
                {
                    "ByPolygonVertex" => Of.Corner, "ByVertex" or "ByVertice" => Of.Vertex, "ByPolygon" => Of.Face, "AllSame" => Of.All, _ => null
                };
                if (of is null) { unread.Add(data + " by edge"); continue; }
                layer = new() { _record = record, _of = of.Value, _width = width, _data = file.Floats(list, PointFiles.MaxTriangles * 3 * width) };
                var direct = file.Child(record, "ReferenceInformationType") is { } reference && file.Text(reference, 0) == "Direct";
                if (!direct && file.Child(record, index) is { } names) layer._index = file.Whole(names, PointFiles.MaxTriangles * 3);
            }
            return layer;
        }

        /// <summary>The numbers of a corner; none when the file gives it none.</summary>
        public ReadOnlySpan<float> At(int corner, int vertex, int face)
        {
            var row = _of switch { Of.Corner => corner, Of.Vertex => vertex, Of.Face => face, _ => 0 };
            if (_index is not null)
            {
                if (row >= _index.Length) throw FbxFile.Fault(_record, "it has fewer rows than the mesh needs.");
                row = _index[row];
                if (row == -1) return default;
            }
            return row >= 0 && row < _data.Length / _width ? _data.AsSpan(row * _width, _width) : throw FbxFile.Fault(_record, "it has fewer rows than the mesh needs.");
        }
    }
}
