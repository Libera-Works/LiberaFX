using System.Text.Json;

namespace LiberaFx.Services.Files;

/// <summary>Where a node stands in its parent. An animation gives another one for a time.</summary>
public sealed record GltfPose(double[] Translation, double[] Rotation, double[] Scale)
{
    /// <summary>The matrix, by columns. A rotation is x, y, z, w; it is made one long.</summary>
    public double[] Matrix()
    {
        var length = Math.Sqrt(Rotation.Sum(value => value * value));
        var (x, y, z, w) = length > 0 ? (Rotation[0] / length, Rotation[1] / length, Rotation[2] / length, Rotation[3] / length) : (0, 0, 0, 1);
        var (sx, sy, sz) = (Scale[0], Scale[1], Scale[2]);
        return
        [
            (1 - 2 * (y * y + z * z)) * sx, 2 * (x * y + z * w) * sx, 2 * (x * z - y * w) * sx, 0,
            2 * (x * y - z * w) * sy, (1 - 2 * (x * x + z * z)) * sy, 2 * (y * z + x * w) * sy, 0,
            2 * (x * z + y * w) * sz, 2 * (y * z - x * w) * sz, (1 - 2 * (x * x + y * y)) * sz, 0,
            Translation[0], Translation[1], Translation[2], 1
        ];
    }
}

/// <summary>
/// A node. <see cref="Matrix"/> is there when the file gives one in the place of a pose; such a node cannot be animated.
/// <see cref="Parent"/> is -1 at the top. <see cref="Weights"/> are those of the node's mesh, one for each morph target.
/// </summary>
public sealed record GltfNode(int Index, string Name, int Parent, IReadOnlyList<int> Children, int? Mesh, int? Skin, GltfPose Pose, double[]? Matrix, float[] Weights);

/// <summary>
/// Attributes give accessors by their names in the file: POSITION, NORMAL, COLOR_0, JOINTS_0, own ones begin with "_".
/// <see cref="Color"/> is the plain colour of its material, linear; white without a material.
/// </summary>
public sealed record GltfPrimitive(string Where, int Mode, IReadOnlyDictionary<string, int> Attributes, int? Indices, IReadOnlyList<IReadOnlyDictionary<string, int>> Targets)
{
    public System.Numerics.Vector4 Color { get; init; } = System.Numerics.Vector4.One;
}

public sealed record GltfMesh(string Name, IReadOnlyList<GltfPrimitive> Primitives, float[] Weights);

public sealed partial class GltfFile
{
    private const int MaxDepth = 512;
    private const string Position = "POSITION";

    /// <summary>The matrix from a node to the scene, by columns; <paramref name="poses"/> replaces the poses of single nodes.</summary>
    public double[] World(int node, IReadOnlyDictionary<int, GltfPose>? poses = null)
    {
        var world = Local(node, poses);
        for (var parent = Nodes[node].Parent; parent >= 0; parent = Nodes[parent].Parent) world = Multiply(Local(parent, poses), world);
        return world;
    }

    private double[] Local(int node, IReadOnlyDictionary<int, GltfPose>? poses) =>
        poses is not null && poses.TryGetValue(node, out var pose) ? pose.Matrix() : Nodes[node].Matrix ?? Nodes[node].Pose.Matrix();

    /// <summary>first × second, both by columns: second is applied first.</summary>
    public static double[] Multiply(double[] first, double[] second)
    {
        var result = new double[16];
        for (var column = 0; column < 4; column++)
            for (var row = 0; row < 4; row++)
                for (var lane = 0; lane < 4; lane++)
                    result[column * 4 + row] += first[lane * 4 + row] * second[column * 4 + lane];
        return result;
    }

    /// <summary>The number of vertices of a primitive; every attribute has as many.</summary>
    public int VertexCount(GltfPrimitive primitive) => primitive.Attributes.TryGetValue(Position, out var accessor) ? Count(accessor) : 0;

    /// <summary>The triangles of a primitive as vertex numbers of its accessors, three each. Strips and fans are cut; points and lines have none.</summary>
    public int[] Triangles(GltfPrimitive primitive)
    {
        if (primitive.Mode is not (4 or 5 or 6)) return [];
        var corners = Corners(primitive);
        if (primitive.Mode == 4)
            return corners.Length % 3 == 0 ? corners : throw GltfJson.Fault(primitive.Where, $"{corners.Length} corners do not make whole triangles.");
        var triangles = new List<int>();
        for (var i = 0; i + 2 < corners.Length; i++)
        {
            var (a, b, c) = primitive.Mode == 5 ? (corners[i], corners[i + 1 + i % 2], corners[i + 2 - i % 2]) : (corners[i + 1], corners[i + 2], corners[0]);
            if (a != b && b != c && a != c) triangles.AddRange([a, b, c]); // a strip jumps with triangles that have no area
        }
        return [.. triangles];
    }

    /// <summary>The lines of a primitive as vertex numbers, two each; strips and loops are cut.</summary>
    public int[] Lines(GltfPrimitive primitive)
    {
        if (primitive.Mode is not (1 or 2 or 3)) return [];
        var corners = Corners(primitive);
        if (primitive.Mode == 1) return corners.Length % 2 == 0 ? corners : throw GltfJson.Fault(primitive.Where, $"{corners.Length} ends do not make whole lines.");
        var lines = new List<int>();
        for (var i = 1; i < corners.Length; i++) lines.AddRange([corners[i - 1], corners[i]]);
        if (primitive.Mode == 2 && corners.Length > 2) lines.AddRange([corners[^1], corners[0]]);
        return [.. lines];
    }

    private int[] Corners(GltfPrimitive primitive)
    {
        var count = VertexCount(primitive);
        if (primitive.Indices is not { } accessor)
        {
            var all = new int[count];
            for (var i = 0; i < count; i++) all[i] = i;
            return all;
        }
        var corners = Indices(accessor);
        foreach (var corner in corners)
            if (corner >= count) throw GltfJson.Fault(primitive.Where, $"a corner names vertex {corner}, and there are {count}.");
        return corners;
    }

    private GltfMesh ReadMesh((JsonElement Value, string Where) item)
    {
        var (value, where) = item;
        var primitives = GltfJson.Items(value, "primitives", where).Select(ReadPrimitive).ToArray();
        var targets = primitives.Length == 0 ? 0 : primitives[0].Targets.Count;
        if (primitives.Any(primitive => primitive.Targets.Count != targets)) throw GltfJson.Fault(where, "its primitives have different numbers of morph targets.");
        return new(GltfJson.Text(value, "name", where) ?? "", primitives, Weights(value, where, targets) ?? new float[targets]);
    }

    private static float[]? Weights(JsonElement value, string where, int targets) => GltfJson.Numbers(value, "weights", where, targets)?.Select(weight => (float)weight).ToArray();

    private GltfPrimitive ReadPrimitive((JsonElement Value, string Where) item)
    {
        var (value, where) = item;
        var mode = GltfJson.Int(value, "mode", where, 4);
        if (mode > 6) throw GltfJson.Fault(where, $"mode {mode} is not known.");
        var attributes = Attributes(GltfJson.Object(value, "attributes", where) ?? throw GltfJson.Fault(where, "'attributes' is missing."), where + ".attributes");
        // Compressed shapes may leave their accessors empty, which would read as zeros.
        if (GltfJson.Object(value, "extensions", where) is { } extensions && extensions.TryGetProperty("KHR_draco_mesh_compression", out _) &&
            attributes.TryGetValue(Position, out var position) && At(position).View is null) throw Packed("KHR_draco_mesh_compression");
        var primitive = new GltfPrimitive(where, mode, attributes, GltfJson.OptionalIndex(value, "indices", where, _accessors.Length),
            [.. GltfJson.Items(value, "targets", where).Select(target => Attributes(target.Value, target.Where))])
            { Color = GltfJson.OptionalIndex(value, "material", where, _colors.Length) is { } material ? _colors[material] : System.Numerics.Vector4.One };
        var count = VertexCount(primitive);
        foreach (var (name, accessor) in primitive.Attributes.Concat(primitive.Targets.SelectMany(target => target)))
            if (Count(accessor) != count) throw GltfJson.Fault(where, $"{GltfJson.Short(name)} has {Count(accessor)} items for {count} vertices.");
        return primitive;
    }

    // The factor of a material's base colour; its textures are not read. An opaque material has no use for its alpha.
    private static System.Numerics.Vector4 ReadColor((JsonElement Value, string Where) item)
    {
        var (value, where) = item;
        if (GltfJson.Object(value, "pbrMetallicRoughness", where) is not { } surface ||
            GltfJson.Numbers(surface, "baseColorFactor", where + ".pbrMetallicRoughness", 4) is not { } factor) return System.Numerics.Vector4.One;
        var opaque = GltfJson.Text(value, "alphaMode", where) is null or "OPAQUE";
        return new((float)factor[0], (float)factor[1], (float)factor[2], opaque ? 1 : (float)factor[3]);
    }

    private Dictionary<string, int> Attributes(JsonElement value, string where)
    {
        if (value.ValueKind != JsonValueKind.Object) throw GltfJson.Fault(where, "it is not an object.");
        var attributes = new Dictionary<string, int>(StringComparer.Ordinal);
        foreach (var property in value.EnumerateObject())
            attributes[property.Name] = GltfJson.Index(GltfJson.Whole(property.Value, where), where, _accessors.Length);
        return attributes;
    }

    private GltfNode[] ReadNodes()
    {
        var items = GltfJson.Items(Root, "nodes", "the file").ToArray();
        var skins = GltfJson.Items(Root, "skins", "the file").Count();
        var parents = new int[items.Length];
        Array.Fill(parents, -1);
        var children = new int[items.Length][];
        foreach (var ((value, where), node) in items.Select((item, index) => (item, index)))
        {
            children[node] = [.. GltfJson.Items(value, "children", where).Select(child => GltfJson.Index(GltfJson.Whole(child.Value, child.Where), child.Where, items.Length))];
            foreach (var child in children[node])
                parents[child] = parents[child] < 0 && child != node ? node : throw GltfJson.Fault(where, $"node {child} has two parents, or is its own.");
        }
        // Every node has one parent at most, so whatever cannot be reached from the top turns in a circle.
        var level = Enumerable.Range(0, items.Length).Where(node => parents[node] < 0).ToList();
        var reached = 0;
        for (var depth = 0; level.Count > 0; depth++)
        {
            if (depth > MaxDepth) throw GltfJson.Fault("nodes", $"they are nested deeper than {MaxDepth}.");
            reached += level.Count;
            level = [.. level.SelectMany(node => children[node])];
        }
        if (reached != items.Length) throw GltfJson.Fault("nodes", "some are their own children.");
        return [.. items.Select((item, index) => ReadNode(item.Value, item.Where, index, parents[index], children[index], skins))];
    }

    private GltfNode ReadNode(JsonElement value, string where, int index, int parent, int[] children, int skins)
    {
        var mesh = GltfJson.OptionalIndex(value, "mesh", where, Meshes.Count);
        var weights = mesh is { } at ? Weights(value, where, Meshes[at].Weights.Length) ?? Meshes[at].Weights : [];
        return new(index, GltfJson.Text(value, "name", where) ?? "", parent, children, mesh, GltfJson.OptionalIndex(value, "skin", where, skins),
            new(GltfJson.Numbers(value, "translation", where, 3) ?? [0, 0, 0], GltfJson.Numbers(value, "rotation", where, 4) ?? [0, 0, 0, 1],
                GltfJson.Numbers(value, "scale", where, 3) ?? [1, 1, 1]), GltfJson.Numbers(value, "matrix", where, 16), weights);
    }

    // A file without a scene shows everything.
    private List<int> ReadScene()
    {
        var scenes = GltfJson.Items(Root, "scenes", "the file").ToArray();
        int[] roots;
        if (scenes.Length == 0) roots = [.. Nodes.Where(node => node.Parent < 0).Select(node => node.Index)];
        else
        {
            var (value, where) = scenes[GltfJson.OptionalIndex(Root, "scene", "the file", scenes.Length) ?? 0];
            roots = [.. GltfJson.Items(value, "nodes", where).Select(item => GltfJson.Index(GltfJson.Whole(item.Value, item.Where), item.Where, Nodes.Count))];
            if (roots.Any(node => Nodes[node].Parent >= 0) || roots.Distinct().Count() != roots.Length) throw GltfJson.Fault(where, "it names a node twice, or one that has a parent.");
        }
        var order = new List<int>();
        var open = new Stack<int>(roots.Reverse());
        while (open.TryPop(out var node))
        {
            order.Add(node);
            foreach (var child in Nodes[node].Children.Reverse()) open.Push(child);
        }
        return order;
    }
}
