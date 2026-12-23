using System.Collections.Concurrent;
using System.Text.Json;

namespace LiberaFx.Services.Files;

public sealed partial class GltfFile
{
    // The joints of a skin and what takes a vertex to each of them. An animation asks for the matrices once a frame.
    private readonly ConcurrentDictionary<int, (int[] Joints, double[][]? Bind)> _skins = new();

    /// <summary>
    /// For each joint of a skin, the matrix that takes a vertex of a mesh to the scene, by columns; <paramref name="poses"/> replaces the poses
    /// of single nodes. A mesh with a skin stands where its joints are: the place of its own node counts for nothing.
    /// </summary>
    public double[][] JointMatrices(int skin, IReadOnlyDictionary<int, GltfPose>? poses = null)
    {
        var (joints, bind) = _skins.GetOrAdd(skin, ReadSkin);
        // Joints stand in chains: the place of each node is worked out once, not once for every joint below it.
        var places = new Dictionary<int, double[]>();
        return [.. joints.Select((joint, index) => bind is null ? Place(joint) : Multiply(Place(joint), bind[index]))];

        double[] Place(int node) // never deeper than MaxDepth
        {
            if (places.TryGetValue(node, out var known)) return known;
            var local = Local(node, poses);
            return places[node] = Nodes[node].Parent is >= 0 and var parent ? Multiply(Place(parent), local) : local;
        }
    }

    private (int[] Joints, double[][]? Bind) ReadSkin(int skin)
    {
        var (value, where) = GltfJson.Items(Root, "skins", "the file").ElementAt(skin);
        var joints = GltfJson.Items(value, "joints", where).Select(item => GltfJson.Index(GltfJson.Whole(item.Value, item.Where), item.Where, Nodes.Count)).ToArray();
        if (joints.Length == 0) throw GltfJson.Fault(where, "it has no joints.");
        if (joints.Distinct().Count() != joints.Length) throw GltfJson.Fault(where, "it names a joint twice.");
        if (GltfJson.OptionalIndex(value, "inverseBindMatrices", where, _accessors.Length) is not { } accessor)
            return (joints, null);
        if (Count(accessor) < joints.Length) throw GltfJson.Fault(where, $"{Count(accessor)} matrices do not serve {joints.Length} joints.");
        var bind = Floats(accessor, 16);
        return (joints, [.. joints.Select((_, index) => Array.ConvertAll(bind[(index * 16)..(index * 16 + 16)], number => (double)number))]);
    }

    // Four joints each. Every set can name the same bytes of the file, so their number has an end.
    private const int MaxJointSets = 8;

    /// <summary>Which joints move each vertex and how much, or null when the primitive names none.</summary>
    public GltfSkinWeights? SkinWeights(GltfPrimitive primitive)
    {
        var sets = new List<(int[] Joints, float[] Weights)>();
        for (var set = 0; primitive.Attributes.TryGetValue("JOINTS_" + set, out var joints) && primitive.Attributes.TryGetValue("WEIGHTS_" + set, out var weights); set++)
        {
            if (set == MaxJointSets) throw GltfJson.Fault(primitive.Where, $"a vertex has more than {MaxJointSets * 4} joints.");
            sets.Add((Indices(joints, 4), Floats(weights, 4)));
        }
        return sets.Count == 0 ? null : new(primitive.Where, sets);
    }
}

public sealed class GltfSkinWeights
{
    private readonly string _where;
    private readonly List<(int[] Joints, float[] Weights)> _sets;
    private readonly int _most;

    internal GltfSkinWeights(string where, List<(int[] Joints, float[] Weights)> sets) => (_where, _sets, _most) = (where, sets, sets.Max(set => set.Joints.DefaultIfEmpty(0).Max()));

    /// <summary>The mean of the joints' matrices by the weights of a vertex; <paramref name="alone"/> for a vertex that no joint moves.</summary>
    public double[] Matrix(int vertex, double[][] joints, double[] alone)
    {
        if (_most >= joints.Length) throw GltfJson.Fault(_where, $"a vertex names joint {_most}, and the skin has {joints.Length}.");
        var (sum, total) = (new double[16], 0d);
        foreach (var (names, weights) in _sets)
            for (var lane = vertex * 4; lane < vertex * 4 + 4; lane++)
            {
                if (!(weights[lane] > 0)) continue;
                total += weights[lane];
                for (var i = 0; i < 16; i++) sum[i] += joints[names[lane]][i] * weights[lane];
            }
        if (!(total > 0)) return alone;
        for (var i = 0; i < 16; i++) sum[i] /= total;
        return sum;
    }
}
