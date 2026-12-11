using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Bake;

/// <summary>
/// #111 / #110: bakes an SDF Field into a distance grid (LFBK Sdf, one channel, metres, cubic cells, at most 64 a
/// side) — from its SDF Shape chain, or from a triangle mesh file (Wavefront OBJ). The grid covers the shapes'
/// or mesh's bounds plus the Field's Radius, so everything it pushes within is inside the box
/// (docs/design/sdf.md §2).
/// </summary>
public static class SdfBaker
{
    public const int MaxTriangles = 1 << 20;

    public sealed record Mesh(IReadOnlyList<(double X, double Y, double Z)> Vertices, IReadOnlyList<(int A, int B, int C)> Triangles);

    /// <summary>The bake's grid for the SDF Field node: from its Bake from mesh file when set (a path relative to
    /// <paramref name="folder"/> or absolute), else from its shapes.</summary>
    public static byte[] Bake(GraphSnapshot root, GraphNodeSnapshot sdfNode, string? folder)
    {
        if (sdfNode.Kind.Value != WorldFieldTable.SdfKind) throw new InvalidDataException("Bake an SDF Field node.");
        var name = Text(sdfNode, "fieldName")?.Trim() ?? sdfNode.Name;
        var resolution = (int)Math.Round(Number(sdfNode, "bakeResolution") ?? 32);
        if (resolution is < 2 or > WorldFieldTable.MaxSdfAxisCells)
            throw new InvalidDataException($"SDF Field '{name}': Bake resolution must be 2 to {WorldFieldTable.MaxSdfAxisCells}.");
        var radius = Number(sdfNode, "radius") ?? 1;
        if (!(radius > 0) || !double.IsFinite(radius)) throw new InvalidDataException($"SDF Field '{name}' Radius must be positive.");
        var meshPath = Text(sdfNode, "bakeMesh")?.Trim() ?? "";
        var hash = BakeFile.SourceHash(SourceDescription(root, sdfNode, folder));
        if (meshPath.Length > 0)
        {
            var path = Path.IsPathFullyQualified(meshPath) ? meshPath
                : Path.Combine(folder ?? throw new InvalidDataException($"SDF Field '{name}': save the project first, or give the mesh file as an absolute path."), meshPath);
            return BakeMesh(ReadObj(File.ReadAllText(path)), resolution, radius, hash);
        }
        var graph = GraphLayers.Find(root, GraphLayer.Field)?.ChildGraph ?? throw new InvalidDataException("The effect has no World Field graph.");
        var shapes = WorldFieldTable.SdfShapes(graph, sdfNode.Id, name);
        if (shapes.Count == 0) throw new InvalidDataException($"SDF Field '{name}': wire SDF Shapes, or set Bake from mesh file.");
        return BakeShapes(shapes, resolution, radius, hash);
    }

    /// <summary>What the bake depends on: the Field's shapes and settings, and the mesh file's bytes.</summary>
    public static string SourceDescription(GraphSnapshot root, GraphNodeSnapshot sdfNode, string? folder)
    {
        var graph = GraphLayers.Find(root, GraphLayer.Field)?.ChildGraph;
        var name = Text(sdfNode, "fieldName")?.Trim() ?? sdfNode.Name;
        var meshPath = Text(sdfNode, "bakeMesh")?.Trim() ?? "";
        string? mesh = null;
        if (meshPath.Length > 0)
        {
            var path = Path.IsPathFullyQualified(meshPath) ? meshPath : folder is null ? null : Path.Combine(folder, meshPath);
            mesh = path is not null && File.Exists(path) ? Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(path))) : meshPath;
        }
        IReadOnlyList<WorldFieldSdfShape> shapes = [];
        if (meshPath.Length == 0 && graph is not null)
            try { shapes = WorldFieldTable.SdfShapes(graph, sdfNode.Id, name); }
            catch (InvalidDataException) { } // an invalid graph bakes no shapes; compiling reports the graph error
        return JsonSerializer.Serialize(new
        {
            shapes = shapes.Select(shape => new[] { (double)shape.Operation, (double)shape.Primitive, shape.Smooth, shape.Center.X, shape.Center.Y,
                shape.Center.Z, shape.Rotation.X, shape.Rotation.Y, shape.Rotation.Z, shape.Rotation.W, shape.Size.X, shape.Size.Y, shape.Size.Z }),
            mesh,
            resolution = Number(sdfNode, "bakeResolution") ?? 32,
            radius = Number(sdfNode, "radius") ?? 1
        });
    }

    /// <summary>True when the node's baked grid was made from different shapes, mesh or settings.</summary>
    public static bool IsStale(GraphSnapshot root, GraphNodeSnapshot sdfNode, string? folder)
    {
        if (BakedBytes(sdfNode) is not { } bytes) return false;
        try
        {
            return !BakeFile.Read(bytes).Header.SourceHash.AsSpan().SequenceEqual(BakeFile.SourceHash(SourceDescription(root, sdfNode, folder)));
        }
        catch (InvalidDataException) { return true; }
    }

    public static byte[]? BakedBytes(GraphNodeSnapshot node) =>
        Text(node, "bakedData") is { Length: > 0 } text ? Convert.FromBase64String(text) : null;

    /// <summary>The SDF Field's parameters after a bake (Source = Baked) or after clearing one (bytes null: Source = Shapes).</summary>
    public static IReadOnlyList<NodeParameterSnapshot> BakedParameters(GraphNodeSnapshot node, byte[]? bytes) =>
        (node.Parameters ?? []).Where(item => item.Id is not ("bakedData" or "source"))
        .Append(new NodeParameterSnapshot("bakedData", NodeParameter.BakedDataType, JsonSerializer.SerializeToElement(bytes is null ? "" : Convert.ToBase64String(bytes))))
        .Append(new NodeParameterSnapshot("source", "int", JsonSerializer.SerializeToElement(bytes is null ? 0 : 1))).ToArray();

    public static byte[] BakeShapes(IReadOnlyList<WorldFieldSdfShape> shapes, int resolution, double padding, byte[] hash)
    {
        var low = (X: double.PositiveInfinity, Y: double.PositiveInfinity, Z: double.PositiveInfinity);
        var high = (X: double.NegativeInfinity, Y: double.NegativeInfinity, Z: double.NegativeInfinity);
        foreach (var shape in shapes)
        {
            if (shape.Operation is WorldFieldSdfOperation.Subtract or WorldFieldSdfOperation.SmoothSubtract or
                WorldFieldSdfOperation.Intersect or WorldFieldSdfOperation.SmoothIntersect)
                continue; // cutting never grows the surface
            var reach = shape.Primitive switch
            {
                WorldFieldSdfPrimitive.Sphere => shape.Size.X,
                WorldFieldSdfPrimitive.Box => Math.Sqrt(shape.Size.X * shape.Size.X + shape.Size.Y * shape.Size.Y + shape.Size.Z * shape.Size.Z),
                WorldFieldSdfPrimitive.Capsule => shape.Size.X + shape.Size.Y,
                WorldFieldSdfPrimitive.Torus => shape.Size.X + shape.Size.Y,
                _ => throw new InvalidDataException("A Plane has no edge, so it cannot be baked into a box. Bake finite shapes or a mesh.")
            } + (shape.Operation is WorldFieldSdfOperation.SmoothUnion ? shape.Smooth : 0);
            low = (Math.Min(low.X, shape.Center.X - reach), Math.Min(low.Y, shape.Center.Y - reach), Math.Min(low.Z, shape.Center.Z - reach));
            high = (Math.Max(high.X, shape.Center.X + reach), Math.Max(high.Y, shape.Center.Y + reach), Math.Max(high.Z, shape.Center.Z + reach));
        }
        if (!double.IsFinite(low.X)) throw new InvalidDataException("The shapes have nothing to bake: the first shape must add.");
        return Grid(low, high, resolution, padding, hash, (x, y, z) => ShapesDistance(shapes, x, y, z));
    }

    public static byte[] BakeMesh(Mesh mesh, int resolution, double padding, byte[] hash)
    {
        if (mesh.Triangles.Count == 0) throw new InvalidDataException("The mesh has no triangles.");
        if (mesh.Triangles.Count > MaxTriangles) throw new InvalidDataException($"The mesh has more than {MaxTriangles} triangles.");
        var low = (X: double.PositiveInfinity, Y: double.PositiveInfinity, Z: double.PositiveInfinity);
        var high = (X: double.NegativeInfinity, Y: double.NegativeInfinity, Z: double.NegativeInfinity);
        foreach (var v in mesh.Vertices)
        {
            low = (Math.Min(low.X, v.X), Math.Min(low.Y, v.Y), Math.Min(low.Z, v.Z));
            high = (Math.Max(high.X, v.X), Math.Max(high.Y, v.Y), Math.Max(high.Z, v.Z));
        }
        var distance = new MeshDistance(mesh);
        return Grid(low, high, resolution, padding, hash, distance.Signed);
    }

    // Cubic cells: `resolution` cells along the longest side of the padded bounds, each axis at most 64.
    private static byte[] Grid((double X, double Y, double Z) low, (double X, double Y, double Z) high, int resolution, double padding, byte[] hash,
        Func<double, double, double, double> distance)
    {
        double[] min = [low.X - padding, low.Y - padding, low.Z - padding];
        double[] size = [high.X - low.X + 2 * padding, high.Y - low.Y + 2 * padding, high.Z - low.Z + 2 * padding];
        var cell = size.Max() / resolution;
        if (!(cell > 0) || !double.IsFinite(cell)) throw new InvalidDataException("The bake has no size.");
        var dims = size.Select(side => Math.Clamp((int)Math.Ceiling(side / cell - 1e-9), 1, WorldFieldTable.MaxSdfAxisCells)).ToArray();
        for (var k = 0; k < 3; ++k)
        {
            // Centre the box on the bounds after rounding up to whole cells.
            var grown = dims[k] * cell;
            min[k] -= (grown - size[k]) / 2;
            size[k] = grown;
        }
        var values = new float[dims[0] * dims[1] * dims[2]];
        Parallel.For(0, dims[2], z =>
        {
            for (var y = 0; y < dims[1]; ++y)
                for (var x = 0; x < dims[0]; ++x)
                    values[(z * dims[1] + y) * dims[0] + x] = (float)distance(min[0] + (x + .5) * cell, min[1] + (y + .5) * cell, min[2] + (z + .5) * cell);
        });
        var maxDistance = values.Max(value => Math.Abs(value));
        var header = new BakeFile.Header(BakeFile.BakeKind.Sdf, 1, dims, 1, 0, false, [4, 0, 0, 0], min, size, maxDistance, hash);
        return BakeFile.Write(header, values);
    }

    /// <summary>The distance of analytic shapes at a local point: the C# twin of world_field::detail::sdfShapesDistance.</summary>
    public static double ShapesDistance(IReadOnlyList<WorldFieldSdfShape> shapes, double x, double y, double z)
    {
        var distance = 1e30;
        for (var index = 0; index < shapes.Count; ++index)
        {
            var shape = shapes[index];
            var (px, py, pz) = RotateInverse(shape.Rotation, x - shape.Center.X, y - shape.Center.Y, z - shape.Center.Z);
            var d = Primitive(shape, px, py, pz);
            distance = index == 0 ? d : Fold(shape.Operation, distance, d, shape.Smooth);
        }
        return distance;
    }

    private static (double, double, double) RotateInverse((double X, double Y, double Z, double W) q, double vx, double vy, double vz)
    {
        double x = -q.X, y = -q.Y, z = -q.Z, w = q.W;
        double tx = 2 * (y * vz - z * vy), ty = 2 * (z * vx - x * vz), tz = 2 * (x * vy - y * vx);
        return (vx + w * tx + (y * tz - z * ty), vy + w * ty + (z * tx - x * tz), vz + w * tz + (x * ty - y * tx));
    }

    private static double Primitive(WorldFieldSdfShape shape, double x, double y, double z)
    {
        static double Length(double a, double b, double c) => Math.Sqrt(a * a + b * b + c * c);
        switch (shape.Primitive)
        {
            case WorldFieldSdfPrimitive.Sphere: return Length(x, y, z) - shape.Size.X;
            case WorldFieldSdfPrimitive.Box:
            {
                double qx = Math.Abs(x) - shape.Size.X, qy = Math.Abs(y) - shape.Size.Y, qz = Math.Abs(z) - shape.Size.Z;
                return Length(Math.Max(qx, 0), Math.Max(qy, 0), Math.Max(qz, 0)) + Math.Min(Math.Max(qx, Math.Max(qy, qz)), 0);
            }
            case WorldFieldSdfPrimitive.Capsule: return Length(x, y - Math.Clamp(y, -shape.Size.Y, shape.Size.Y), z) - shape.Size.X;
            case WorldFieldSdfPrimitive.Torus:
            {
                var ring = Math.Sqrt(x * x + z * z) - shape.Size.X;
                return Math.Sqrt(ring * ring + y * y) - shape.Size.Y;
            }
            default: return y;
        }
    }

    private static double Fold(WorldFieldSdfOperation op, double a, double b, double k)
    {
        var smooth = k > 0;
        switch (op)
        {
            case WorldFieldSdfOperation.Union: return Math.Min(a, b);
            case WorldFieldSdfOperation.Subtract: return Math.Max(a, -b);
            case WorldFieldSdfOperation.Intersect: return Math.Max(a, b);
            case WorldFieldSdfOperation.SmoothUnion:
            {
                if (!smooth) return Math.Min(a, b);
                var h = Math.Clamp(.5 + .5 * (b - a) / k, 0, 1);
                return b + (a - b) * h - k * h * (1 - h);
            }
            case WorldFieldSdfOperation.SmoothSubtract:
            {
                if (!smooth) return Math.Max(a, -b);
                var h = Math.Clamp(.5 - .5 * (b + a) / k, 0, 1);
                return a + (-b - a) * h + k * h * (1 - h);
            }
            default:
            {
                if (!smooth) return Math.Max(a, b);
                var h = Math.Clamp(.5 - .5 * (b - a) / k, 0, 1);
                return b + (a - b) * h + k * h * (1 - h);
            }
        }
    }

    /// <summary>Reads the vertices and faces of a Wavefront OBJ (polygons fan into triangles; other lines ignored).</summary>
    public static Mesh ReadObj(string text)
    {
        var vertices = new List<(double, double, double)>();
        var triangles = new List<(int, int, int)>();
        var line = 0;
        foreach (var raw in text.Split('\n'))
        {
            line++;
            var parts = raw.Trim().Split((char[])[' ', '\t'], StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length == 0) continue;
            if (parts[0] == "v")
            {
                if (parts.Length < 4 || !double.TryParse(parts[1], NumberStyles.Float, CultureInfo.InvariantCulture, out var x) ||
                    !double.TryParse(parts[2], NumberStyles.Float, CultureInfo.InvariantCulture, out var y) ||
                    !double.TryParse(parts[3], NumberStyles.Float, CultureInfo.InvariantCulture, out var z) ||
                    !double.IsFinite(x) || !double.IsFinite(y) || !double.IsFinite(z))
                    throw new InvalidDataException($"OBJ line {line}: a vertex needs three numbers.");
                vertices.Add((x, y, z));
            }
            else if (parts[0] == "f")
            {
                var corners = new int[parts.Length - 1];
                for (var i = 1; i < parts.Length; ++i)
                {
                    var head = parts[i].Split('/')[0];
                    if (!int.TryParse(head, NumberStyles.Integer, CultureInfo.InvariantCulture, out var index) || index == 0)
                        throw new InvalidDataException($"OBJ line {line}: a face corner is not a vertex number.");
                    index = index < 0 ? vertices.Count + index : index - 1;
                    if (index < 0 || index >= vertices.Count) throw new InvalidDataException($"OBJ line {line}: a face uses a vertex that is not defined yet.");
                    corners[i - 1] = index;
                }
                for (var i = 2; i < corners.Length; ++i) triangles.Add((corners[0], corners[i - 1], corners[i]));
                if (triangles.Count > MaxTriangles) throw new InvalidDataException($"The mesh has more than {MaxTriangles} triangles.");
            }
        }
        return new Mesh(vertices, triangles);
    }

    private static string? Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;
    private static double? Number(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;
}
