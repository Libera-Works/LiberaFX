using System.Globalization;
using System.Numerics;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Bake;

/// <summary>A mesh and its frames, ready for Core (<see cref="VertexAnimationFile.Make"/>). Pieces: Poses is filled; Vertices: Positions and Normals.</summary>
public sealed record VertexAnimationFrames(bool Pieces, int Frames, float FrameRate, bool Loop, float[] Vertices, uint[] Indices)
{
    public uint[] PieceOf { get; init; } = [];
    public float[] Pivots { get; init; } = [];
    public float[] Poses { get; init; } = [];
    public float[] Positions { get; init; } = [];
    public float[] Normals { get; init; } = [];
}

/// <summary>
/// Turns a clip of an animated model into frames (#351, docs/design/vertex-animation.md, section 3.2). Parts that only move, turn
/// and change their size as a whole become pieces; when a part bends or stretches, every vertex is stored.
/// </summary>
public static class VertexAnimationSampler
{
    public const string LimitId = "vertex-animation-size";
    public const float DefaultFrameRate = 30;
    public const int MaximumVertices = 1 << 18, MaximumPieces = 1 << 16, MaximumTriangles = 1 << 20;
    private const int TextureWidth = 1024, MaximumRows = 8192;

    /// <param name="loop">Null: the clip loops when it ends as it began.</param>
    public static VertexAnimationFrames Sample(AnimatedModel model, AnimatedClip clip, float frameRate = DefaultFrameRate, bool? loop = null,
        CancellationToken cancellation = default)
    {
        if (!float.IsFinite(frameRate) || frameRate is < 1 or > 240) throw new InvalidDataException("The frame rate of a Vertex Animation is 1 to 240 frames a second.");
        var parts = Enumerable.Range(0, model.Nodes.Count).Where(node => model.Nodes[node].Mesh >= 0 && model.Meshes[model.Nodes[node].Mesh].Indices.Length > 0).ToArray();
        if (parts.Length == 0) throw new InvalidDataException("The model has no triangles.");
        float start = clip.Start, seconds = clip.End - start;
        if (!(seconds > 0)) throw new InvalidDataException($"'{clip.Name}' has no movement: it has a single moment.");
        long vertices = parts.Sum(node => (long)model.Meshes[model.Nodes[node].Mesh].Positions.Length);
        long triangles = parts.Sum(node => (long)model.Meshes[model.Nodes[node].Mesh].Indices.Length / 3);
        CheckVertices(vertices);
        CheckTriangles(triangles);

        // The time between two frames is the length by a whole number, so that the last frame is the end of the clip.
        var steps = (int)Math.Clamp(Math.Round(seconds * (double)frameRate), 1, int.MaxValue / 2);
        if (!float.IsFinite(steps / seconds)) throw new InvalidDataException($"'{clip.Name}' has no movement: it is too short.");
        var scene = new Scene(model, clip, parts);
        var first = scene.Shape(start);
        var size = Extent(first);
        var closes = Distance(first, scene.Shape(clip.End)) <= size * 1e-3f;
        if (loop is null && closes && steps > 1) loop = true;
        // A loop that ends as it began has that frame only once.
        var frames = steps + (loop == true && closes && steps > 1 ? 0 : 1);
        if (frames > BakeFile.MaxFrames) throw TooMany(frames, BakeFile.MaxFrames);

        var pieces = parts.Length <= MaximumPieces && !parts.Any(scene.Bends);
        if (pieces) CheckRows(parts.Length * 2L, frames + 1, $"{Number(parts.Length)} moving parts");
        var moments = new AnimatedMoment[frames];
        for (var frame = 0; frame < frames; frame++) moments[frame] = model.At(clip, start + seconds * frame / steps);
        cancellation.ThrowIfCancellationRequested();
        if (pieces && Pieces(model, parts, moments) is { } rigid)
            return Moves(rigid.Poses, rigid.Pivots.Length / 3 * 8) ? Finite(clip, rigid with { Frames = frames, FrameRate = steps / seconds, Loop = loop == true }) : throw Still(clip);

        CheckRows(vertices, frames, $"{Number(vertices)} vertices");
        var positions = new float[checked(vertices * frames * 3)];
        var normals = new float[positions.Length];
        for (var frame = 0; frame < frames; frame++)
        {
            cancellation.ThrowIfCancellationRequested();
            var at = frame * (int)vertices * 3;
            foreach (var part in parts)
                foreach (var (position, normal) in scene.Vertices(part, moments[frame]))
                {
                    position.CopyTo(positions, at);
                    normal.CopyTo(normals, at);
                    at += 3;
                }
        }
        if (!Moves(positions, (int)vertices * 3)) throw Still(clip);
        var largest = new Matrix4x4[model.Nodes.Count];
        foreach (var part in parts) largest[part] = model.Nodes[part].Bones?.Invoke(moments[0])[model.Meshes[model.Nodes[part].Mesh].Indices[0]] ?? Largest(moments, part);
        var (rest, indices) = Mesh(model, parts, largest, scene.Vertices, moments[0]);
        return Finite(clip, new(false, frames, steps / seconds, loop == true, rest, indices) { Positions = positions, Normals = normals });

        void CheckRows(long columns, long blocks, string what)
        {
            var rows = (columns + TextureWidth - 1) / TextureWidth;
            if (rows * blocks <= MaximumRows) return;
            var possible = (int)((MaximumRows / rows - 2) / seconds);
            throw TooLarge($"{Number(frames)} frames of {what} do not fit into one texture ({Number(rows * blocks)} rows, {Number(MaximumRows)} at most). " +
                (possible >= 1 ? $"Use {Number(possible)} frames a second or fewer, or a simpler model." : "Use a simpler model or a shorter clip."));
        }
        bool Moves(float[] values, int block)
        {
            for (var i = block; i < values.Length; i++)
                if (Math.Abs(values[i] - values[i % block]) > Math.Max(size, 1e-6f) * 1e-6f) return true;
            return false;
        }
        InvalidDataException TooMany(int count, int most) => TooLarge(
            $"'{clip.Name}' has {Number(count)} frames at {Number(frameRate)} frames a second; a Vertex Animation has at most {Number(most)}. Use a lower frame rate or a shorter clip.");
    }

    /// <summary>Refuses a model with too many vertices; a reader asks before it reads them.</summary>
    internal static void CheckVertices(long vertices)
    {
        if (vertices > MaximumVertices) throw TooLarge($"The model has {Number(vertices)} vertices; a Vertex Animation has at most {Number(MaximumVertices)}.");
    }

    /// <summary>The same for triangles.</summary>
    internal static void CheckTriangles(long triangles)
    {
        if (triangles > MaximumTriangles) throw TooLarge($"The model has {Number(triangles)} triangles; a Vertex Animation has at most {Number(MaximumTriangles)}.");
    }

    /// <summary>Refuses frames that do not fit into one texture. Blocks: the frames, and one more for the pivots of pieces.</summary>
    internal static void CheckRows(long columns, long blocks)
    {
        if (blocks > BakeFile.MaxFrames) throw TooLarge($"The animation has {Number(blocks)} frames; a Vertex Animation has at most {Number(BakeFile.MaxFrames)}.");
        var rows = (columns + TextureWidth - 1) / TextureWidth * blocks;
        if (rows > MaximumRows) throw TooLarge($"The frames do not fit into one texture ({Number(rows)} rows, {Number(MaximumRows)} at most). Use fewer frames or a simpler model.");
    }

    /// <summary>The resting mesh of a model and the second UV of its vertices (empty: it has none), for finished textures (<see cref="FinishedAnimation"/>).</summary>
    internal static FinishedMesh Resting(AnimatedModel model)
    {
        // The textures move the vertices as the file has them: who reads such a texture knows nothing of a skeleton that is in the file, too.
        model = model with { Nodes = [.. model.Nodes.Select(node => node with { Bones = null })] };
        var parts = Enumerable.Range(0, model.Nodes.Count).Where(node => model.Nodes[node].Mesh >= 0 && model.Meshes[model.Nodes[node].Mesh].Indices.Length > 0).ToArray();
        if (parts.Length == 0) throw new InvalidDataException("The model has no triangles.");
        CheckVertices(parts.Sum(node => (long)model.Meshes[model.Nodes[node].Mesh].Positions.Length));
        CheckTriangles(parts.Sum(node => (long)model.Meshes[model.Nodes[node].Mesh].Indices.Length / 3));
        var moment = model.At(new("", []), 0);
        var (vertices, indices) = Mesh(model, parts, moment.Places, new Scene(model, null, parts).Vertices, moment);
        var meshes = parts.Select(part => model.Meshes[model.Nodes[part].Mesh]).ToArray();
        if (meshes.Any(mesh => mesh.Texels.Length != mesh.Positions.Length)) return new(vertices, indices, []); // the order of the vertices may be enough
        return new(vertices, indices, [.. meshes.SelectMany(mesh => mesh.Texels)]);
    }

    // Numbers of a file can be so large that a place in the scene is none any more.
    private static VertexAnimationFrames Finite(AnimatedClip clip, VertexAnimationFrames made)
    {
        foreach (var values in new[] { made.Vertices, made.Pivots, made.Poses, made.Positions, made.Normals })
            foreach (var value in values)
                if (!float.IsFinite(value)) throw new InvalidDataException($"'{clip.Name}' has places that are too far away or too large to be numbers.");
        return made;
    }

    private static InvalidDataException Still(AnimatedClip clip) => new($"Nothing moves in '{clip.Name}'.");
    private static InvalidDataException TooLarge(string message) => new(message + LimitRegistry.Cite(LimitId));
    private static string Number(double value) => value.ToString("#,0.##", CultureInfo.InvariantCulture);

    private static float Extent(Vector3[] points)
    {
        var low = points.Aggregate(Vector3.Min);
        var high = points.Aggregate(Vector3.Max);
        return Vector3.Distance(low, high);
    }

    private static float Distance(Vector3[] a, Vector3[] b)
    {
        var most = 0f;
        for (var index = 0; index < a.Length; index++) most = Math.Max(most, Vector3.Distance(a[index], b[index]));
        return most;
    }

    // Every part as a rigid piece, or null when one of them stretches, slants or turns inside out.
    private static VertexAnimationFrames? Pieces(AnimatedModel model, int[] parts, AnimatedMoment[] moments)
    {
        // A piece rests where it is largest: its size goes from 0 to 1, and a part that appears later has a shape to rest in.
        var rest = new Matrix4x4[model.Nodes.Count];
        var shown = new List<int>();
        foreach (var part in parts)
        {
            var largest = Largest(moments, part);
            if (moments.All(moment => Reach(moment.Places[part]) < 1e-6f)) continue; // never seen
            if (Math.Abs(Volume(largest)) < 1e-18f) return null; // pressed flat
            rest[part] = largest;
            shown.Add(part);
        }
        if (shown.Count == 0) return null;
        var pivots = new float[shown.Count * 3];
        var poses = new float[moments.Length * shown.Count * 8];
        for (var piece = 0; piece < shown.Count; piece++)
        {
            var part = shown[piece];
            var mesh = model.Meshes[model.Nodes[part].Mesh];
            var middle = (mesh.Positions.Aggregate(Vector3.Min) + mesh.Positions.Aggregate(Vector3.Max)) / 2;
            Vector3.Transform(middle, rest[part]).CopyTo(pivots, piece * 3);
            var volume = Volume(rest[part]);
            if (!Matrix4x4.Invert(Linear(rest[part]), out var back)) return null;
            var turn = Quaternion.Identity;
            for (var frame = 0; frame < moments.Length; frame++)
            {
                var place = moments[frame].Places[part];
                var ratio = Volume(place) / volume;
                var size = MathF.Cbrt(Math.Max(ratio, 0));
                if (ratio < -1e-9f) return null;
                if (size > 1e-3f)
                {
                    var change = back * Linear(place) * (1 / size);
                    change.M44 = 1;
                    if (!IsRotation(change)) return null;
                    var now = Quaternion.CreateFromRotationMatrix(change);
                    turn = Quaternion.Dot(turn, now) < 0 ? -now : now;
                }
                else if (Reach(place) > 0.01f * Reach(rest[part])) return null; // pressed flat, not small
                else size = 0;
                var at = (frame * shown.Count + piece) * 8;
                Vector3.Transform(middle, place).CopyTo(poses, at);
                poses[at + 3] = Math.Min(size, 1);
                (poses[at + 4], poses[at + 5], poses[at + 6], poses[at + 7]) = (turn.X, turn.Y, turn.Z, turn.W);
            }
        }
        var moment = moments[0] with { Places = rest };
        var (vertices, indices) = Mesh(model, [.. shown], rest, new Scene(model, null, parts).Vertices, moment);
        var pieceOf = shown.SelectMany((part, piece) => Enumerable.Repeat((uint)piece, model.Meshes[model.Nodes[part].Mesh].Positions.Length)).ToArray();
        return new(true, moments.Length, 0, false, vertices, indices) { PieceOf = pieceOf, Pivots = pivots, Poses = poses };
    }

    private static Matrix4x4 Largest(AnimatedMoment[] moments, int part) =>
        moments.Select(moment => moment.Places[part]).MaxBy(place => Math.Abs(Volume(place)));

    private static Matrix4x4 Linear(Matrix4x4 place)
    {
        place.Translation = Vector3.Zero;
        return place;
    }
    // Normals turn with the inverse the other way round, so they stay upright on a stretched part. A part of size 0 has none.
    private static Matrix4x4 Upright(Matrix4x4 place) => Matrix4x4.Invert(Linear(place), out var back) ? Matrix4x4.Transpose(back) : Matrix4x4.Identity;
    private static float Reach(Matrix4x4 m) => new[] { m.M11, m.M12, m.M13, m.M21, m.M22, m.M23, m.M31, m.M32, m.M33 }.Max(Math.Abs);
    private static float Volume(Matrix4x4 place) => Linear(place).GetDeterminant();
    private static bool IsRotation(Matrix4x4 m)
    {
        Vector3 x = new(m.M11, m.M12, m.M13), y = new(m.M21, m.M22, m.M23), z = new(m.M31, m.M32, m.M33);
        const float slack = 2e-3f;
        return Math.Abs(x.Length() - 1) < slack && Math.Abs(y.Length() - 1) < slack && Math.Abs(z.Length() - 1) < slack &&
            Math.Abs(Vector3.Dot(x, y)) < slack && Math.Abs(Vector3.Dot(y, z)) < slack && Math.Abs(Vector3.Dot(z, x)) < slack;
    }

    // One mesh of all parts, 12 floats a vertex. A part that is mirrored turns its triangles over.
    private static (float[] Vertices, uint[] Indices) Mesh(AnimatedModel model, int[] parts, Matrix4x4[] places,
        Func<int, AnimatedMoment, IEnumerable<(Vector3 Position, Vector3 Normal)>> shape, AnimatedMoment moment)
    {
        var vertices = new List<float>();
        var indices = new List<uint>();
        foreach (var part in parts)
        {
            var mesh = model.Meshes[model.Nodes[part].Mesh];
            var first = (uint)(vertices.Count / 12);
            var index = 0;
            foreach (var (position, normal) in shape(part, moment))
            {
                Vector4 color = mesh.Colors.Length > 0 ? mesh.Colors[index] : Vector4.One;
                Vector2 uv = mesh.Uvs.Length > 0 ? mesh.Uvs[index] : Vector2.Zero;
                vertices.AddRange([position.X, position.Y, position.Z, normal.X, normal.Y, normal.Z, color.X, color.Y, color.Z, color.W, uv.X, uv.Y]);
                index++;
            }
            var mirrored = Volume(places[part]) < 0;
            for (var corner = 0; corner + 2 < mesh.Indices.Length; corner += 3)
                indices.AddRange([first + (uint)mesh.Indices[corner], first + (uint)mesh.Indices[corner + (mirrored ? 2 : 1)], first + (uint)mesh.Indices[corner + (mirrored ? 1 : 2)]]);
        }
        return ([.. vertices], [.. indices]);
    }

    private sealed class Scene(AnimatedModel model, AnimatedClip? clip, int[] parts)
    {
        /// <summary>The shape of the mesh itself changes: it has bones, or a shape's weight has a track.</summary>
        public bool Bends(int part) => model.Nodes[part].Bones is not null || model.Meshes[model.Nodes[part].Mesh].Shapes.Count > 0 &&
            clip!.Tracks.Any(track => track.Node == part && track.Target == AnimatedValue.Weights);

        public Vector3[] Shape(float time)
        {
            var moment = model.At(clip!, time);
            return parts.SelectMany(part => Vertices(part, moment)).Select(vertex => vertex.Position).ToArray();
        }

        public IEnumerable<(Vector3 Position, Vector3 Normal)> Vertices(int part, AnimatedMoment moment)
        {
            var mesh = model.Meshes[model.Nodes[part].Mesh];
            var place = moment.Places[part];
            var bones = model.Nodes[part].Bones?.Invoke(moment);
            var weights = moment.Weights[part];
            var upright = Upright(place);
            for (var index = 0; index < mesh.Positions.Length; index++)
            {
                if (bones is not null && (index == 0 || bones[index] != place)) upright = Upright(place = bones[index]);
                Vector3 position = mesh.Positions[index], normal = mesh.Normals[index];
                for (var shape = 0; shape < Math.Min(mesh.Shapes.Count, weights.Length); shape++)
                {
                    if (weights[shape] == 0) continue;
                    position += mesh.Shapes[shape].Positions[index] * weights[shape];
                    if (mesh.Shapes[shape].Normals.Length > 0) normal += mesh.Shapes[shape].Normals[index] * weights[shape];
                }
                normal = Vector3.TransformNormal(normal, upright);
                var length = normal.Length();
                yield return (Vector3.Transform(position, place), length > 0 && float.IsFinite(length) ? normal / length : Vector3.UnitY);
            }
        }
    }
}
