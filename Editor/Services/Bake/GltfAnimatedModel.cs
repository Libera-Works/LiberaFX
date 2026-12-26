using System.Numerics;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Files;

namespace LiberaFx.Services.Bake;

/// <summary>
/// The scene of a glTF with its animations as an <see cref="AnimatedModel"/> (#351). glTF has Y up, Z to the front and X to the left
/// of the model, in metres; effect axes have X to the right, so every X changes its sign and the triangles turn over.
/// </summary>
public static class GltfAnimatedModel
{
    private const string LimitId = VertexAnimationSampler.LimitId;
    // Many accessors may show the same bytes, so a small file can ask for much memory.
    private const long MaximumNumbers = 48L << 20;

    public static AnimatedModel Read(GltfFile file)
    {
        var (numbers, corners, flat) = (0L, 0L, 0L);
        var shown = file.SceneNodes.ToHashSet();
        VertexAnimationSampler.CheckVertices(file.SceneNodes.Select(index => file.Nodes[index].Mesh).OfType<int>()
            .Sum(mesh => file.Meshes[mesh].Primitives.Sum(primitive => (long)file.VertexCount(primitive))));

        // Meshes that the scene does not show are not read. A mesh keeps its number.
        var used = file.SceneNodes.Select(index => file.Nodes[index].Mesh).OfType<int>().ToHashSet();
        // For each mesh that has them, what the bones do to its vertices: the weights of the file and the vertex they are meant for.
        var bones = new Dictionary<int, List<(GltfSkinWeights? Weights, int Vertex)>>();
        var skinned = file.SceneNodes.Where(index => file.Nodes[index].Skin is not null).Select(index => file.Nodes[index].Mesh).OfType<int>().ToHashSet();
        var meshes = file.Meshes.Select((mesh, index) => used.Contains(index) ? ReadMesh(mesh, index) : new AnimatedMesh([], [], [], [], [])).ToArray();
        var nodes = file.Nodes.Select(node => new AnimatedNode(node.Parent, Place(node.Pose.Translation), Turn(node.Pose.Rotation), Three(node.Pose.Scale),
            shown.Contains(node.Index) ? node.Mesh ?? -1 : -1)
        {
            Weights = node.Mesh is null ? null : node.Weights,
            Fixed = node.Matrix is { } matrix ? Mirrored(matrix) : null,
            Bones = node.Skin is { } skin && node.Mesh is { } mesh && shown.Contains(node.Index) && bones[mesh].Exists(vertex => vertex.Weights is not null)
                ? moment => Bones(node.Index, skin, bones[mesh], moment) : null
        }).ToArray();
        var clips = GltfJson.Items(file.Root, "animations", "the file").Select((item, index) =>
            new AnimatedClip(Name(GltfJson.Text(item.Value, "name", item.Where) ?? "", "animation", index), Tracks(item.Value, item.Where))).ToArray();
        return new(nodes, meshes, clips);

        float[] Floats(int accessor, int width)
        {
            Count((long)file.Count(accessor) * width);
            return file.Floats(accessor, width);
        }
        void Count(long more)
        {
            if ((numbers += more) > MaximumNumbers) throw new InvalidDataException("The model is too large to be read for a Vertex Animation." + LimitRegistry.Cite(LimitId));
        }
        Vector3[] Vectors(int accessor)
        {
            var values = Floats(accessor, 3);
            return Enumerable.Range(0, values.Length / 3).Select(at => new Vector3(-values[at * 3], values[at * 3 + 1], values[at * 3 + 2])).ToArray();
        }

        // The joints stand where the nodes are at that moment; the file's own reader joins them with the skin (GltfFile.JointMatrices).
        Matrix4x4[] Bones(int node, int skin, List<(GltfSkinWeights? Weights, int Vertex)> vertices, AnimatedMoment moment)
        {
            var poses = file.Nodes.Where(one => one.Matrix is null).ToDictionary(one => one.Index, one => Pose(moment.Own[one.Index]));
            var joints = file.JointMatrices(skin, poses);
            var alone = file.World(node, poses);
            return [.. vertices.Select(vertex => Mirrored(vertex.Weights?.Matrix(vertex.Vertex, joints, alone) ?? alone))];
        }

        AnimatedMesh ReadMesh(GltfMesh mesh, int index)
        {
            var joined = new List<(GltfSkinWeights?, int)>();
            if (skinned.Contains(index)) bones.Add(index, joined);
            List<Vector3> positions = [], normals = [];
            List<Vector2> uvs = [], texels = [];
            List<Vector4> colors = [];
            List<int> indices = [];
            var shapes = mesh.Weights.Select(_ => (Positions: new List<Vector3>(), Normals: new List<Vector3>())).ToArray();
            foreach (var primitive in mesh.Primitives)
            {
                var count = file.VertexCount(primitive);
                Count(primitive.Indices is { } list ? file.Count(list) : count);
                var triangles = file.Triangles(primitive);
                if (triangles.Length == 0) continue;
                // Before the vertices are made: few bytes can name one vertex any number of times.
                VertexAnimationSampler.CheckTriangles((corners += triangles.Length) / 3);
                if (!primitive.Attributes.ContainsKey("NORMAL")) VertexAnimationSampler.CheckVertices(flat += triangles.Length);
                for (var at = 0; at < triangles.Length; at += 3) (triangles[at + 1], triangles[at + 2]) = (triangles[at + 2], triangles[at + 1]);
                int? Attribute(string name) => primitive.Attributes.TryGetValue(name, out var accessor) ? accessor : null;
                var own = Vectors(primitive.Attributes["POSITION"]);
                var upright = Attribute("NORMAL") is { } normal ? Vectors(normal) : null;
                var uv = Attribute("TEXCOORD_0") is { } first ? Floats(first, 2) : null;
                var texel = Attribute("TEXCOORD_1") is { } other ? Floats(other, 2) : null;
                var tint = Attribute("COLOR_0");
                var tintWidth = tint is { } wide ? file.Width(wide) : 0;
                var color = tint is { } painted ? Floats(painted, tintWidth == 3 ? 3 : 4) : null;
                // Without normals every triangle is flat, so it has corners of its own.
                var source = upright is null ? triangles : Enumerable.Range(0, count).ToArray();
                if (upright is null)
                {
                    upright = new Vector3[source.Length];
                    for (var at = 0; at < source.Length; at += 3)
                    {
                        var side = Vector3.Cross(own[source[at + 1]] - own[source[at]], own[source[at + 2]] - own[source[at]]);
                        var length = side.Length();
                        upright[at] = upright[at + 1] = upright[at + 2] = length > 0 ? side / length : Vector3.UnitY;
                    }
                    triangles = Enumerable.Range(0, source.Length).ToArray();
                }
                if (skinned.Contains(index))
                {
                    Count(primitive.Attributes.Keys.Count(name => name.StartsWith("WEIGHTS_", StringComparison.Ordinal)) * 8L * count);
                    var weights = file.SkinWeights(primitive);
                    joined.AddRange(source.Select(vertex => (weights, vertex)));
                }
                var start = positions.Count;
                positions.AddRange(source.Select(vertex => own[vertex]));
                normals.AddRange(upright);
                uvs.AddRange(source.Select(vertex => uv is null ? Vector2.Zero : new(uv[vertex * 2], uv[vertex * 2 + 1])));
                if (texel is not null) texels.AddRange(source.Select(vertex => new Vector2(texel[vertex * 2], texel[vertex * 2 + 1])));
                // The plain colour of a material becomes the colour of its vertices (#454), as the model is drawn with one material.
                colors.AddRange(source.Select(vertex => primitive.Color * (color is null ? Vector4.One : tintWidth == 3
                    ? new(color[vertex * 3], color[vertex * 3 + 1], color[vertex * 3 + 2], 1)
                    : new(color[vertex * 4], color[vertex * 4 + 1], color[vertex * 4 + 2], color[vertex * 4 + 3]))));
                indices.AddRange(triangles.Select(vertex => start + vertex));
                for (var shape = 0; shape < shapes.Length; shape++)
                {
                    var target = primitive.Targets[shape];
                    var moved = target.TryGetValue("POSITION", out var change) ? Vectors(change) : null;
                    var turned = target.TryGetValue("NORMAL", out var tilt) && Attribute("NORMAL") is not null ? Vectors(tilt) : null;
                    shapes[shape].Positions.AddRange(source.Select(vertex => moved?[vertex] ?? Vector3.Zero));
                    shapes[shape].Normals.AddRange(source.Select(vertex => turned?[vertex] ?? Vector3.Zero));
                }
            }
            return new([.. positions], [.. normals], [.. uvs], [.. colors], [.. indices])
            {
                Shapes = shapes.Select(shape => new AnimatedShape([.. shape.Positions], [.. shape.Normals])).ToArray(),
                Weights = mesh.Weights,
                Texels = texels.Count == positions.Count ? [.. texels] : []
            };
        }

        List<AnimatedTrack> Tracks(System.Text.Json.JsonElement animation, string where)
        {
            var samplers = GltfJson.Items(animation, "samplers", where).ToArray();
            var tracks = new List<AnimatedTrack>();
            var moving = new HashSet<(int, AnimatedValue)>();
            foreach (var (channel, place) in GltfJson.Items(animation, "channels", where))
            {
                var target = GltfJson.Object(channel, "target", place) ?? throw GltfJson.Fault(place, "'target' is missing.");
                // A target without a node, or a value of an extension, moves nothing that is read here.
                if (GltfJson.OptionalIndex(target, "node", place + ".target", file.Nodes.Count) is not { } index) continue;
                var node = file.Nodes[index];
                AnimatedValue? moved = GltfJson.Text(target, "path", place + ".target") switch
                {
                    "translation" => AnimatedValue.Place, "rotation" => AnimatedValue.Rotation, "scale" => AnimatedValue.Scale, "weights" => AnimatedValue.Weights, _ => null
                };
                if (moved is not { } value || !shown.Contains(index)) continue;
                if (node.Matrix is not null && value != AnimatedValue.Weights) throw GltfJson.Fault(place, "it moves a node that has a matrix.");
                if (value == AnimatedValue.Weights && node.Weights.Length == 0) throw GltfJson.Fault(place, "it blends the shapes of a node that has none.");
                if (!moving.Add((index, value))) throw GltfJson.Fault(place, "a second channel moves the same value.");
                var (sampler, from) = samplers[GltfJson.Index(channel, "sampler", place, samplers.Length)];
                var steps = GltfJson.Text(sampler, "interpolation", from) switch
                {
                    null or "LINEAR" => AnimatedSteps.Linear, "STEP" => AnimatedSteps.Step, "CUBICSPLINE" => AnimatedSteps.Cubic,
                    var other => throw GltfJson.Fault(from, $"the interpolation '{GltfJson.Short(other)}' is not known.")
                };
                var times = Floats(GltfJson.Index(sampler, "input", from, file.AccessorCount), 1);
                if (times.Length == 0) throw GltfJson.Fault(from, "it has no keys.");
                for (var key = 1; key < times.Length; key++)
                    if (times[key] <= times[key - 1]) throw GltfJson.Fault(from, "its times do not rise.");
                var width = value switch { AnimatedValue.Rotation => 4, AnimatedValue.Weights => node.Weights.Length, _ => 3 };
                var values = Floats(GltfJson.Index(sampler, "output", from, file.AccessorCount), value == AnimatedValue.Weights ? 1 : width);
                var wanted = (long)times.Length * width * (steps == AnimatedSteps.Cubic ? 3 : 1);
                if (values.Length != wanted) throw GltfJson.Fault(from, $"it has {values.Length} numbers for {times.Length} keys and needs {wanted}.");
                for (var at = 0; at < values.Length; at += width)
                {
                    if (value == AnimatedValue.Place) values[at] = -values[at];
                    if (value == AnimatedValue.Rotation) (values[at + 1], values[at + 2]) = (-values[at + 1], -values[at + 2]);
                }
                tracks.Add(new(index, value, steps, times, values));
            }
            return tracks;
        }
    }

    private static string Name(string name, string kind, int index) => name.Length > 0 ? GltfJson.Short(name) : $"{kind} {index + 1}";
    private static Vector3 Three(double[] value) => new((float)value[0], (float)value[1], (float)value[2]);
    private static Vector3 Place(double[] value) => new(-(float)value[0], (float)value[1], (float)value[2]);
    private static Quaternion Turn(double[] value)
    {
        var turn = new Quaternion((float)value[0], -(float)value[1], -(float)value[2], (float)value[3]);
        return turn.LengthSquared() > 0 ? Quaternion.Normalize(turn) : Quaternion.Identity;
    }

    private static GltfPose Pose((Vector3 Place, Quaternion Rotation, Vector3 Scale) own) => new([-own.Place.X, own.Place.Y, own.Place.Z],
        [own.Rotation.X, -own.Rotation.Y, -own.Rotation.Z, own.Rotation.W], [own.Scale.X, own.Scale.Y, own.Scale.Z]);

    // The columns of the file are the rows here; the X of both sides changes its sign.
    private static Matrix4x4 Mirrored(double[] m)
    {
        float At(int column, int row) => (float)m[column * 4 + row] * ((column == 0) != (row == 0) ? -1 : 1);
        return new(At(0, 0), At(0, 1), At(0, 2), 0, At(1, 0), At(1, 1), At(1, 2), 0, At(2, 0), At(2, 1), At(2, 2), 0, At(3, 0), At(3, 1), At(3, 2), 1);
    }
}
