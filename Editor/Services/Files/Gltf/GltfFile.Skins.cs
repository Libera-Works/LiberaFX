using System.Text.Json;

namespace LiberaFx.Services.Files;

public sealed partial class GltfFile
{
    /// <summary>
    /// For each joint of a skin, the matrix that takes a vertex of a mesh to the scene, by columns; <paramref name="poses"/> replaces the poses
    /// of single nodes. A mesh with a skin stands where its joints are: the place of its own node counts for nothing.
    /// </summary>
    public double[][] JointMatrices(int skin, IReadOnlyDictionary<int, GltfPose>? poses = null)
    {
        var (value, where) = GltfJson.Items(Root, "skins", "the file").ElementAt(skin);
        var joints = GltfJson.Items(value, "joints", where).Select(item => GltfJson.Index(GltfJson.Whole(item.Value, item.Where), item.Where, Nodes.Count)).ToArray();
        if (joints.Length == 0) throw GltfJson.Fault(where, "it has no joints.");
        if (joints.Distinct().Count() != joints.Length) throw GltfJson.Fault(where, "it names a joint twice.");
        if (GltfJson.OptionalIndex(value, "inverseBindMatrices", where, _accessors.Length) is not { } accessor)
            return [.. joints.Select(joint => World(joint, poses))];
        if (Count(accessor) < joints.Length) throw GltfJson.Fault(where, $"{Count(accessor)} matrices do not serve {joints.Length} joints.");
        var bind = Floats(accessor, 16);
        return [.. joints.Select((joint, index) => Multiply(World(joint, poses), Array.ConvertAll(bind[(index * 16)..(index * 16 + 16)], number => (double)number)))];
    }
}
