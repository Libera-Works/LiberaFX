using System.Numerics;

namespace LiberaFx.Services.Bake;

/// <summary>
/// A model with its movement as a file tells it (#351), before it becomes frames: nodes that move, and shapes a mesh blends to.
/// Everything is in effect axes and metres: X right, Y up, Z forward. Who fills it converts the file's axes.
/// </summary>
public sealed record AnimatedModel(IReadOnlyList<AnimatedNode> Nodes, IReadOnlyList<AnimatedMesh> Meshes, IReadOnlyList<AnimatedClip> Clips)
{
    /// <summary>The place of every node at a time of a clip (row vectors), and the weight of every shape of its mesh.</summary>
    public AnimatedMoment At(AnimatedClip clip, float time)
    {
        var own = Nodes.Select(node => (node.Place, node.Rotation, node.Scale)).ToArray();
        var weights = Nodes.Select(node => node.Mesh < 0 ? [] : (float[])(node.Weights ?? Meshes[node.Mesh].Weights).Clone()).ToArray();
        foreach (var track in clip.Tracks)
        {
            var value = track.At(time);
            ref var node = ref own[track.Node];
            switch (track.Target)
            {
                case AnimatedValue.Place: node.Place = new(value); break;
                case AnimatedValue.Rotation: node.Rotation = Quaternion.Normalize(new(value[0], value[1], value[2], value[3])); break;
                case AnimatedValue.Scale: node.Scale = new(value); break;
                default: weights[track.Node] = value; break;
            }
        }
        var places = new Matrix4x4[Nodes.Count];
        var known = new bool[Nodes.Count];
        Matrix4x4 Place(int index, int depth)
        {
            if (known[index]) return places[index];
            if (depth > Nodes.Count) throw new InvalidDataException("The nodes of the model are their own parents.");
            var (place, rotation, scale) = own[index];
            var local = Nodes[index].Fixed ?? Matrix4x4.CreateScale(scale) * Matrix4x4.CreateFromQuaternion(rotation) * Matrix4x4.CreateTranslation(place);
            places[index] = Nodes[index].Parent < 0 ? local : local * Place(Nodes[index].Parent, depth + 1);
            known[index] = true;
            return places[index];
        }
        for (var index = 0; index < places.Length; index++) Place(index, 0);
        return new(places, weights) { Own = own };
    }
}

/// <summary>The model at one time: the place of every node in the scene, and the weights of the shapes of its mesh.</summary>
public sealed record AnimatedMoment(Matrix4x4[] Places, float[][] Weights)
{
    /// <summary>Place, rotation and scale of every node against its parent.</summary>
    public (Vector3 Place, Quaternion Rotation, Vector3 Scale)[] Own { get; init; } = [];
}

/// <summary>A part of the model: its place against its parent (-1 for none), and its mesh (-1 for none).</summary>
public sealed record AnimatedNode(int Parent, Vector3 Place, Quaternion Rotation, Vector3 Scale, int Mesh = -1)
{
    /// <summary>The weights of the mesh's shapes at rest; null for the mesh's own.</summary>
    public float[]? Weights { get; init; }

    /// <summary>A place that is given as a matrix; it cannot move by itself, and place, rotation and scale do not count.</summary>
    public Matrix4x4? Fixed { get; init; }

    /// <summary>With bones: the matrix of every vertex of the mesh at a moment, instead of the node's own place.</summary>
    public Func<AnimatedMoment, Matrix4x4[]>? Bones { get; init; }
}

/// <summary>Triangles whose cross product (b - a) x (c - a) is the outer side.</summary>
public sealed record AnimatedMesh(Vector3[] Positions, Vector3[] Normals, Vector2[] Uvs, Vector4[] Colors, int[] Indices)
{
    public IReadOnlyList<AnimatedShape> Shapes { get; init; } = [];
    public float[] Weights { get; init; } = [];
    /// <summary>The second UV, which names the texel of a vertex in finished textures; empty when a part of the mesh has none.</summary>
    public Vector2[] Texels { get; init; } = [];
}

/// <summary>What a shape adds to every vertex at the weight 1.</summary>
public sealed record AnimatedShape(Vector3[] Positions, Vector3[] Normals);

public sealed record AnimatedClip(string Name, IReadOnlyList<AnimatedTrack> Tracks)
{
    public float Start => Tracks.Where(track => track.Times.Length > 0).Select(track => track.Times[0]).DefaultIfEmpty(0).Min();
    public float End => Tracks.Where(track => track.Times.Length > 0).Select(track => track.Times[^1]).DefaultIfEmpty(0).Max();
}

public enum AnimatedValue { Place, Rotation, Scale, Weights }
public enum AnimatedSteps { Step, Linear, Cubic }

/// <summary>
/// One value of a node over time. The times rise. Values has one value for each time; with Cubic three: the slope before it, the
/// value, and the slope after it, both by the second.
/// </summary>
public sealed record AnimatedTrack(int Node, AnimatedValue Target, AnimatedSteps Steps, float[] Times, float[] Values)
{
    public float[] At(float time)
    {
        var stride = Steps == AnimatedSteps.Cubic ? 3 : 1;
        var width = Values.Length / (Times.Length * stride);
        var found = Array.BinarySearch(Times, time);
        var next = found >= 0 ? found + 1 : ~found; // the first key after the time
        float Key(int key, int part, int lane) => Values[(key * stride + part) * width + lane];
        var middle = stride / 2;
        if (next == 0 || next == Times.Length || Steps == AnimatedSteps.Step)
        {
            var held = Math.Max(next - 1, 0);
            return Enumerable.Range(0, width).Select(lane => Key(held, middle, lane)).ToArray();
        }
        var last = next - 1;
        var length = Times[next] - Times[last];
        var part = (time - Times[last]) / length;
        if (Steps == AnimatedSteps.Linear && Target == AnimatedValue.Rotation)
        {
            Quaternion Turn(int key) => new(Key(key, 0, 0), Key(key, 0, 1), Key(key, 0, 2), Key(key, 0, 3));
            var turn = Quaternion.Slerp(Turn(last), Turn(next), part);
            return [turn.X, turn.Y, turn.Z, turn.W];
        }
        return Enumerable.Range(0, width).Select(lane =>
        {
            float from = Key(last, middle, lane), to = Key(next, middle, lane);
            if (Steps == AnimatedSteps.Linear) return from + (to - from) * part;
            float square = part * part, cube = square * part;
            return (2 * cube - 3 * square + 1) * from + length * (cube - 2 * square + part) * Key(last, 2, lane) +
                (3 * square - 2 * cube) * to + length * (cube - square) * Key(next, 0, lane);
        }).ToArray();
    }
}
