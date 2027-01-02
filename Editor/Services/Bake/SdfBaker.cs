using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.PointSets.Files;

namespace LiberaFx.Services.Bake;

/// <summary>
/// #111 / #110: bakes an SDF Field into a distance grid (LFBK Sdf, one channel, metres, cubic cells, at most 64 a
/// side) — from its SDF Shape chain, or from the faces of a file (every format of Point File, #115). The grid covers the shapes'
/// or mesh's bounds plus the Field's Radius, so everything it pushes within is inside the box
/// (docs/design/sdf.md §2).
/// </summary>
public static class SdfBaker
{
    public const int MaxTriangles = 1 << 20;
    /// <summary>The most cells along a side that Bake resolution takes.</summary>
    public const int MaxResolution = 64;
    /// <summary>Cells on each side of a Point Set's grid, and those that it gets in all when the author names no number.</summary>
    public const int MarginCells = 2, ChosenCells = 32768;

    public sealed record Mesh(IReadOnlyList<(double X, double Y, double Z)> Vertices, IReadOnlyList<(int A, int B, int C)> Triangles);

    /// <summary>The bake's grid for the SDF Field node: from its Bake from mesh file when set (a path relative to
    /// <paramref name="folder"/> or absolute), else from its shapes.</summary>
    public static byte[] Bake(GraphSnapshot root, GraphNodeSnapshot sdfNode, string? folder)
    {
        if (sdfNode.Kind.Value != WorldFieldTable.SdfKind) throw new InvalidDataException("Bake an SDF Field node.");
        var name = Text(sdfNode, "fieldName")?.Trim() ?? sdfNode.Name;
        var resolution = (int)Math.Round(Number(sdfNode, "bakeResolution") ?? 32);
        if (resolution is < 2 or > MaxResolution)
            throw new InvalidDataException($"SDF Field '{name}': Bake resolution must be 2 to {MaxResolution}.");
        var radius = Number(sdfNode, "radius") ?? 1;
        if (!(radius > 0) || !double.IsFinite(radius)) throw new InvalidDataException($"SDF Field '{name}' Radius must be positive.");
        var meshPath = Text(sdfNode, "bakeMesh")?.Trim() ?? "";
        var hash = BakeFile.SourceHash(SourceDescription(root, sdfNode, folder));
        if (meshPath.Length > 0)
        {
            var path = Path.IsPathFullyQualified(meshPath) ? meshPath
                : Path.Combine(folder ?? throw new InvalidDataException($"SDF Field '{name}': save the project first, or give the mesh file as an absolute path."), meshPath);
            return BakeMesh(ReadMesh(PointFiles.Read(PointFiles.Open(path)), MeshSettings(sdfNode)), resolution, radius, hash);
        }
        var graph = GraphLayers.Find(root, GraphLayer.Field)?.ChildGraph ?? throw new InvalidDataException("The effect has no World Field graph.");
        var shapes = WorldFieldTable.SdfShapes(graph, sdfNode.Id, name);
        // The bake does not play the effect, so it has the numbers in the boxes only.
        if (WiredNumber(graph, sdfNode) is { } wired)
            throw new InvalidDataException($"SDF Field '{name}': a node gives {wired}, and a bake would freeze it. Leave the Field without a bake, or write the number into the box.");
        if (shapes.Count == 0) throw new InvalidDataException($"SDF Field '{name}': wire SDF Shapes, or set Bake from mesh file.");
        if (shapes.Any(shape => shape.Points is not null))
            throw new InvalidDataException($"SDF Field '{name}': a Point Set among its SDF Shapes gets its distances at each export, so it needs no bake.");
        return BakeShapes(shapes, resolution, radius, hash);
    }

    // The first number of the baked form that a node gives: of a shape in its chain, or how far the grid reaches.
    private static string? WiredNumber(GraphSnapshot graph, GraphNodeSnapshot sdfNode)
    {
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        var seen = new HashSet<Guid> { sdfNode.Id };
        var open = new Stack<Guid>(seen);
        while (open.TryPop(out var id))
            foreach (var wire in graph.Connections.Where(wire => wire.TargetNodeId == id))
            {
                if (!WorldFieldTable.IsNumberPin(nodes[id].Kind.Value, wire.TargetPortId)) { if (seen.Add(wire.SourceNodeId)) open.Push(wire.SourceNodeId); }
                else if (id != sdfNode.Id || wire.TargetPortId == "radius") return $"{wire.TargetPortId} of '{nodes[id].Name}'";
            }
        return null;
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
            mesh = (path is null ? null : PointFileCache.Hash(path)) ?? meshPath;
            // The axes and the unit belong to the model. Bakes from before them are shown as old: baked again they are another model.
            try { mesh += " " + MeshSettings(sdfNode).Describe(); }
            catch (InvalidDataException) { } // baking says what is wrong with them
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
        return Grid(low, high, resolution, padding, hash, positions => ShapesDistance(shapes, positions));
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
        return Grid(low, high, resolution, padding, hash, positions => Each(positions, distance.Signed));
    }

    private static double[] Each(double[] positions, Func<double, double, double, double> distance) =>
        [.. Enumerable.Range(0, positions.Length / 3).Select(index => distance(positions[index * 3], positions[index * 3 + 1], positions[index * 3 + 2]))];

    /// <summary>
    /// #513 (docs/design/shape-fields.md): the grid of a shape that an effect made itself. What has no inside (a sheet, a line, a point) gets
    /// <paramref name="thickness"/>. <paramref name="cells"/> along the longest side; 0: as many as ChosenCells in all allow.
    /// </summary>
    public static byte[] BakeSurface(Mesh mesh, int cells, double thickness, byte[] hash)
    {
        if (mesh.Triangles.Count > MaxTriangles) throw new InvalidDataException($"The shape has more than {MaxTriangles} triangles.");
        var distance = new MeshDistance(mesh);
        var low = new[] { double.PositiveInfinity, double.PositiveInfinity, double.PositiveInfinity };
        var high = new[] { double.NegativeInfinity, double.NegativeInfinity, double.NegativeInfinity };
        foreach (var vertex in mesh.Triangles.SelectMany(corner => new[] { corner.A, corner.B, corner.C }).Distinct().Select(at => mesh.Vertices[at]))
            for (var axis = 0; axis < 3; axis++)
            {
                var value = axis == 0 ? vertex.X : axis == 1 ? vertex.Y : vertex.Z;
                (low[axis], high[axis]) = (Math.Min(low[axis], value), Math.Max(high[axis], value));
            }
        if (!low.Concat(high).All(double.IsFinite)) throw new InvalidDataException("The shape has no faces, lines or points.");
        (double Cell, int[] Dims, double Half) With(int along)
        {
            const double diagonal = .87; // half of it, in cells: a thinner shell lies between the places that are asked
            var longest = Enumerable.Range(0, 3).Max(axis => high[axis] - low[axis]);
            var half = distance.Closed ? 0 : thickness / 2;
            var cell = (longest + 2 * half) / along;
            if (!distance.Closed && half < diagonal * cell) (cell, half) = (longest / (along - 2 * diagonal), diagonal * longest / (along - 2 * diagonal));
            if (!(cell > 0)) (cell, half) = (1e-3, diagonal * 1e-3); // one point without a thickness
            return (cell, [.. Enumerable.Range(0, 3).Select(axis => (int)Math.Ceiling((high[axis] - low[axis] + 2 * half) / cell - 1e-9) + 2 * MarginCells)], half);
        }
        static long Count(int[] dims) => (long)dims[0] * dims[1] * dims[2];
        if (cells == 0)
        {
            cells = 8;
            while (cells < WorldFieldTable.MaxSdfAxisCells - 2 * MarginCells && Count(With(cells + 1).Dims) <= ChosenCells) cells++;
        }
        var (cell, dims, half) = With(cells);
        var size = dims.Select(count => count * cell).ToArray();
        var min = Enumerable.Range(0, 3).Select(axis => (low[axis] + high[axis] - size[axis]) / 2).ToArray();
        return Fill(min, size, cell, dims, hash, positions => Each(positions, distance.Closed ? distance.Signed : (x, y, z) => distance.Unsigned(x, y, z) - half));
    }

    // Cubic cells: `resolution` cells along the longest side of the padded bounds, each axis at most 64.
    private static byte[] Grid((double X, double Y, double Z) low, (double X, double Y, double Z) high, int resolution, double padding, byte[] hash,
        Func<double[], double[]> distances)
    {
        double[] min = [low.X - padding, low.Y - padding, low.Z - padding];
        double[] size = [high.X - low.X + 2 * padding, high.Y - low.Y + 2 * padding, high.Z - low.Z + 2 * padding];
        var cell = size.Max() / resolution;
        if (!(cell > 0) || !double.IsFinite(cell)) throw new InvalidDataException("The bake has no size.");
        var dims = size.Select(side => Math.Clamp((int)Math.Ceiling(side / cell - 1e-9), 1, MaxResolution)).ToArray();
        for (var k = 0; k < 3; ++k)
        {
            // Centre the box on the bounds after rounding up to whole cells.
            var grown = dims[k] * cell;
            min[k] -= (grown - size[k]) / 2;
            size[k] = grown;
        }
        return Fill(min, size, cell, dims, hash, distances);
    }

    private static byte[] Fill(double[] min, double[] size, double cell, int[] dims, byte[] hash, Func<double[], double[]> distances)
    {
        var values = new float[dims[0] * dims[1] * dims[2]];
        Parallel.For(0, dims[2], z =>
        {
            var positions = new double[dims[1] * dims[0] * 3];
            var at = 0;
            for (var y = 0; y < dims[1]; ++y)
                for (var x = 0; x < dims[0]; ++x)
                    (positions[at++], positions[at++], positions[at++]) = (min[0] + (x + .5) * cell, min[1] + (y + .5) * cell, min[2] + (z + .5) * cell);
            var slice = distances(positions);
            for (var index = 0; index < slice.Length; ++index) values[z * slice.Length + index] = (float)slice[index];
        });
        var maxDistance = values.Max(value => Math.Abs(value));
        var header = new BakeFile.Header(BakeFile.BakeKind.Sdf, 1, dims, 1, 0, false, [4, 0, 0, 0], min, size, maxDistance, hash);
        return BakeFile.Write(header, values);
    }

    /// <summary>The signed distance of analytic shapes at local points (xyz each): Core's own, which particles read (libera_sdf_shapes_distance).</summary>
    public static double[] ShapesDistance(IReadOnlyList<WorldFieldSdfShape> shapes, double[] positions)
    {
        var own = shapes.Select(shape => new NativeShape
        {
            Operation = (uint)shape.Operation, Primitive = (uint)shape.Primitive, Smooth = shape.Smooth,
            CenterX = shape.Center.X, CenterY = shape.Center.Y, CenterZ = shape.Center.Z,
            RotationX = shape.Rotation.X, RotationY = shape.Rotation.Y, RotationZ = shape.Rotation.Z, RotationW = shape.Rotation.W,
            SizeX = shape.Size.X, SizeY = shape.Size.Y, SizeZ = shape.Size.Z
        }).ToArray();
        var distances = new double[positions.Length / 3];
        var status = Native.Value(own, (uint)own.Length, positions, (ulong)distances.Length, distances);
        return status == 0 ? distances : throw new InvalidDataException($"Core refused the SDF shapes ({status}).");
    }

    private static readonly Lazy<ShapesDistanceCall> Native = new(() => Marshal.GetDelegateForFunctionPointer<ShapesDistanceCall>(
        NativeLibrary.GetExport(NativeLibrary.Load(Preview.PreviewNativeLibrary.ResolveLibraryPath()), "libera_sdf_shapes_distance")));

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ShapesDistanceCall(NativeShape[] shapes, uint shapeCount, double[] positions, ulong count, [Out] double[] distances);

    // LiberaSdfShape (Fields.h)
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeShape
    {
        public uint Operation, Primitive;
        public double Smooth, CenterX, CenterY, CenterZ, RotationX, RotationY, RotationZ, RotationW, SizeX, SizeY, SizeZ;
    }

    /// <summary>The model of a file in the effect: the same places as the points of a Point File card with the same settings.</summary>
    public static Mesh ReadMesh(PointFileData data, PointFileSettings settings)
    {
        var (positions, corners) = PointFileImport.Model(data, settings);
        var vertices = new (double, double, double)[positions.Length / 3];
        for (var i = 0; i < vertices.Length; i++) vertices[i] = (positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]);
        var triangles = new (int, int, int)[corners.Length / 3];
        for (var i = 0; i < triangles.Length; i++) triangles[i] = (corners[i * 3], corners[i * 3 + 1], corners[i * 3 + 2]);
        return new Mesh(vertices, triangles);
    }

    /// <summary>
    /// The parameters of the node after another mesh file was named: an FBX says its axes and its unit, and the node starts with them. After an
    /// FBX, another format starts with its usual ones. Else they stay.
    /// </summary>
    public static List<NodeParameterSnapshot> WithMeshStart(IReadOnlyList<NodeParameterSnapshot>? before, List<NodeParameterSnapshot> parameters, string? folder)
    {
        static string Mesh(IEnumerable<NodeParameterSnapshot>? list) => list?.FirstOrDefault(item => item.Id == "bakeMesh")?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()!.Trim() : "";
        var (old, path) = (Mesh(before), Mesh(parameters));
        if (path.Length == 0 || path == old || !PointFiles.IsFbx(path) && !PointFiles.IsFbx(old)) return parameters;
        string? full = null;
        try { full = PointFileCard.FullPath(path, folder); }
        catch (InvalidDataException) { } // the bake says what is wrong with the path
        var start = PointFileSettings.Start(full, path);
        void Set(string id, string type, object value)
        {
            parameters.RemoveAll(item => item.Id == id);
            parameters.Add(new(id, type, JsonSerializer.SerializeToElement(value)));
        }
        Set("bakeMeshUp", "string", PointFileSettings.AxisName(start.Up));
        Set("bakeMeshFront", "string", PointFileSettings.AxisName(start.Front));
        Set("bakeMeshUnit", "float", start.MetresPerUnit);
        Set("bakeMeshMirror", "bool", start.Mirror);
        return parameters;
    }

    /// <summary>The axes and the unit of the node's mesh file.</summary>
    public static PointFileSettings MeshSettings(GraphNodeSnapshot node)
    {
        var settings = new PointFileSettings(PointFileSettings.Axis(Text(node, "bakeMeshUp") ?? "+y"), PointFileSettings.Axis(Text(node, "bakeMeshFront") ?? "+z"),
            Number(node, "bakeMeshUnit") ?? 1, node.Parameters?.FirstOrDefault(item => item.Id == "bakeMeshMirror")?.Value.ValueKind == JsonValueKind.True);
        settings.Check();
        return settings;
    }

    private static string? Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;
    private static double? Number(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;
}
