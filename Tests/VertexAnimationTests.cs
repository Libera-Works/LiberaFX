using System.Numerics;
using System.Text.Json.Nodes;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// Models that move from a texture (#351): an animation becomes frames, Core packs them, and the picture of a frame, drawn by the
// text of the engines' shader, stands where the animation says.
internal static partial class VertexAnimationTests
{
    private static string _library = "";

    public static void Run(string repository)
    {
        _library = PreviewNativeLibrary.ResolveLibraryPath();
        Tracks();
        Shapes();
        Pieces();
        Choice();
        Loops();
        Refused();
        Gltf();
        PlainColours();
        GltfRefused();
        Bones();
        Humanoid(repository);
        Fixtures(repository);
        Console.WriteLine("Vertex animation: tracks, shapes, pieces, loops, limits, glTF, bones, the figure of the samples and the shared files passed.");
    }

    // ---- models made here ----

    // A box around a middle; its faces turn outward.
    private static AnimatedMesh Box(Vector3 middle, Vector3 half)
    {
        List<Vector3> positions = [], normals = [];
        List<int> indices = [];
        foreach (var axis in new[] { Vector3.UnitX, Vector3.UnitY, Vector3.UnitZ })
            foreach (var side in new[] { 1f, -1f })
            {
                var normal = axis * side;
                Vector3 u = new(normal.Y, normal.Z, normal.X), v = Vector3.Cross(normal, u);
                var first = positions.Count;
                foreach (var (a, b) in new[] { (-1f, -1f), (1f, -1f), (1f, 1f), (-1f, 1f) })
                {
                    positions.Add(middle + (normal + u * a + v * b) * half);
                    normals.Add(normal);
                }
                indices.AddRange([first, first + 1, first + 2, first, first + 2, first + 3]);
            }
        return new([.. positions], [.. normals], [], [], [.. indices]);
    }

    private static AnimatedNode Node(int mesh, Vector3 place = default, int parent = -1) => new(parent, place, Quaternion.Identity, Vector3.One, mesh);
    private static AnimatedTrack Linear(int node, AnimatedValue target, float[] times, params float[] values) => new(node, target, AnimatedSteps.Linear, times, values);
    private static float[] Turn(Vector3 axis, float degrees)
    {
        var turn = Quaternion.CreateFromAxisAngle(Vector3.Normalize(axis), degrees * MathF.PI / 180);
        return [turn.X, turn.Y, turn.Z, turn.W];
    }

    // The file of a clip is made and read again; every frame is compared with the model itself.
    private static VertexAnimationFile.Details Compare(string name, AnimatedModel model, bool pieces, float rate = 30, bool? loop = null, float slack = 2e-4f)
    {
        var clip = model.Clips[0];
        var frames = VertexAnimationSampler.Sample(model, clip, rate, loop);
        Require(frames.Pieces == pieces, $"{name}: {(pieces ? "pieces" : "vertices")} expected");
        var bytes = VertexAnimationFile.Make(frames, new byte[32], _library);
        using var file = VertexAnimationFile.Read(bytes, _library);
        Require(file.Info.Frames == frames.Frames && file.Info.Pieces == pieces && file.Info.Loop == frames.Loop, name + ": header");
        var steps = Math.Round((clip.End - clip.Start) * frames.FrameRate);
        for (var frame = 0; frame < frames.Frames; frame++)
        {
            var (places, weights) = model.At(clip, clip.Start + (clip.End - clip.Start) * (float)(frame / steps));
            var pose = file.Pose(frame);
            var at = 0;
            for (var node = 0; node < model.Nodes.Count; node++)
            {
                if (model.Nodes[node].Mesh < 0) continue;
                var mesh = model.Meshes[model.Nodes[node].Mesh];
                Matrix4x4.Invert(places[node], out var back);
                for (var vertex = 0; vertex < mesh.Positions.Length; vertex++, at++)
                {
                    var own = mesh.Positions[vertex];
                    var upright = mesh.Normals[vertex];
                    for (var shape = 0; shape < mesh.Shapes.Count; shape++)
                    {
                        own += mesh.Shapes[shape].Positions[vertex] * weights[node][shape];
                        upright += mesh.Shapes[shape].Normals[vertex] * weights[node][shape];
                    }
                    var wanted = Vector3.Transform(own, places[node]);
                    var found = new Vector3(pose.Vertices[at * 18], pose.Vertices[at * 18 + 1], pose.Vertices[at * 18 + 2]);
                    Require(Vector3.Distance(wanted, found) < slack, $"{name}: frame {frame}, vertex {at} stands at {found} and not at {wanted}");
                    if (Math.Abs(places[node].GetDeterminant()) < 1e-6f) continue; // gone: no surface
                    var normal = Vector3.Normalize(Vector3.TransformNormal(upright, Matrix4x4.Transpose(back)));
                    var shown = new Vector3(pose.Vertices[at * 18 + 3], pose.Vertices[at * 18 + 4], pose.Vertices[at * 18 + 5]);
                    Require(Vector3.Dot(normal, shown) > .999f, $"{name}: frame {frame}, vertex {at} has the normal {shown} and not {normal}");
                }
            }
            Outward(name, pose.Vertices, pose.Indices);
        }
        return file.Info;
    }

    // The outer side of a triangle is the side of its normals.
    private static void Outward(string name, float[] vertices, int[] indices)
    {
        Vector3 At(int vertex, int lane) => new(vertices[vertex * 18 + lane], vertices[vertex * 18 + lane + 1], vertices[vertex * 18 + lane + 2]);
        for (var corner = 0; corner < indices.Length; corner += 3)
        {
            var side = Vector3.Cross(At(indices[corner + 1], 0) - At(indices[corner], 0), At(indices[corner + 2], 0) - At(indices[corner], 0));
            if (side.Length() > 1e-4f) Require(Vector3.Dot(Vector3.Normalize(side), At(indices[corner], 3)) > 0, $"{name}: triangle {corner / 3} shows its back");
        }
    }

    // ---- the tests ----

    private static void Tracks()
    {
        float[] times = [1, 2, 4];
        var linear = Linear(0, AnimatedValue.Place, times, 0, 0, 0, 1, 2, 3, 3, 2, 1);
        Require(linear.At(0)[1] == 0 && linear.At(1.5f).SequenceEqual([.5f, 1, 1.5f]) && linear.At(3).SequenceEqual([2f, 2, 2]) && linear.At(2)[2] == 3 && linear.At(9)[0] == 3, "linear");
        var step = linear with { Steps = AnimatedSteps.Step };
        Require(step.At(.5f)[0] == 0 && step.At(1.999f)[0] == 0 && step.At(2)[0] == 1 && step.At(3.9f)[0] == 1 && step.At(4)[0] == 3 && step.At(5)[0] == 3, "step");
        // t^2 has the slope 2t, and a cubic goes exactly through it.
        var cubic = new AnimatedTrack(0, AnimatedValue.Weights, AnimatedSteps.Cubic, times, [9, 1, 2, 4, 4, 4, 8, 16, 9]);
        foreach (var time in new[] { 1f, 1.25f, 2, 2.5f, 3.75f, 4 }) Require(Math.Abs(cubic.At(time)[0] - time * time) < 1e-4f, $"cubic at {time}: {cubic.At(time)[0]}");
        // The short way, also when the file writes the second turn with the other sign.
        var end = Turn(Vector3.UnitY, 90).Select(value => -value).ToArray();
        var half = Linear(0, AnimatedValue.Rotation, [0, 1], [.. Turn(Vector3.UnitY, 0), .. end]).At(.5f);
        var wanted = Turn(Vector3.UnitY, 45);
        Require(Math.Abs(Math.Abs(half.Zip(wanted, (a, b) => a * b).Sum()) - 1) < 1e-5f, "rotation");
    }

    private static AnimatedModel Blending()
    {
        var box = Box(Vector3.Zero, new(1, .5f, .25f));
        var mesh = box with
        {
            Shapes = [new(box.Positions.Select(p => new Vector3(p.Y * .5f, 0, p.X * .3f)).ToArray(), box.Normals.Select(_ => Vector3.Zero).ToArray()),
                new(box.Positions.Select(p => p * .5f).ToArray(), box.Normals.Select(_ => Vector3.Zero).ToArray())],
            Weights = [0, 0]
        };
        // Growing by a shape keeps the normals of a box; the first shape slants it, and the file says nothing about its normals.
        return new([Node(0, new(0, 2, 0))], [mesh], [new("Blend", [Linear(0, AnimatedValue.Weights, [0, .5f, 1], 0, 0, 0, 1, 0, .25f)])]);
    }

    private static void Shapes()
    {
        var info = Compare("shapes", Blending(), false);
        Require(info.Frames == 31 && info.Vertices == 24 && info.Triangles == 12 && !info.Loop && Math.Abs(info.Seconds - 1) < 1e-4f, "shapes: " + info);
        // Weights at rest count, and the node's go before the mesh's.
        var still = Blending();
        still = still with
        {
            Nodes = [Node(0) with { Weights = [0, 1] }],
            Clips = [new("Turn", [Linear(0, AnimatedValue.Rotation, [0, 1], [.. Turn(Vector3.UnitY, 0), .. Turn(Vector3.UnitY, 90)])])]
        };
        Compare("a shape at rest", still, true);
        using var file = VertexAnimationFile.Read(VertexAnimationFile.Make(VertexAnimationSampler.Sample(still, still.Clips[0]), new byte[32], _library), _library);
        Require(Math.Abs(file.Pose(0).Vertices.Where((_, at) => at % 18 == 0).Max() - 1.5f) < 1e-3f, "the node's own weights");
    }

    private static AnimatedModel Moving(params AnimatedTrack[] tracks) => new(
        [new(-1, new(1, 0, 0), new(Turn(Vector3.UnitZ, 30)[0], Turn(Vector3.UnitZ, 30)[1], Turn(Vector3.UnitZ, 30)[2], Turn(Vector3.UnitZ, 30)[3]), new(2, 2, 2)),
            Node(0, new(0, 1, 0), 0), Node(1, new(0, 0, 1), 1), Node(0, new(-3, 0, 0))],
        [Box(new(.5f, 0, 0), new(.5f, .2f, .3f)), Box(Vector3.Zero, new(.1f, .4f, .1f))], [new("Move", tracks)]);

    private static void Pieces()
    {
        // A parent that turns, a child that turns on its own, and one that appears at half the time and grows.
        var model = Moving(
            Linear(0, AnimatedValue.Rotation, [0, .5f, 1], [.. Turn(Vector3.UnitZ, 30), .. Turn(new(1, 1, 0), 170), .. Turn(new(1, 1, 0), 340)]),
            new(1, AnimatedValue.Place, AnimatedSteps.Step, [0, .5f], [0, 1, 0, 0, 1.5f, .5f]),
            Linear(2, AnimatedValue.Rotation, [0, 1], [.. Turn(Vector3.UnitX, 0), .. Turn(Vector3.UnitX, 90)]),
            Linear(3, AnimatedValue.Scale, [0, .5f, 1], 0, 0, 0, 0, 0, 0, 1.5f, 1.5f, 1.5f));
        var info = Compare("pieces", model, true, slack: 6e-4f);
        Require(info.PieceCount == 3 && info.Vertices == 72 && info.Frames == 31 && info.TextureWidth == 6 && info.TextureHeight == 32, "pieces: " + info);
        // A mirrored part stays a piece, and its triangles still show their outer side.
        var mirrored = Moving(Linear(3, AnimatedValue.Place, [0, 1], -3, 0, 0, -3, 2, 0));
        mirrored = mirrored with { Nodes = [.. mirrored.Nodes.Take(3), Node(0, new(-3, 0, 0)) with { Scale = new(-1, 1, 1) }] };
        Compare("a mirrored piece", mirrored, true);
        // A part that is never seen is left out.
        var hidden = model with { Nodes = [.. model.Nodes, Node(1) with { Scale = Vector3.Zero }] };
        var kept = VertexAnimationSampler.Sample(hidden, hidden.Clips[0]);
        Require(kept.Pieces && kept.Pivots.Length == 9, "a part that is never seen");
    }

    private static void Choice()
    {
        // Stretching, slanting below a stretched parent, turning inside out and pressing flat are no movement of a whole piece.
        Compare("a stretched part", Moving(Linear(3, AnimatedValue.Scale, [0, 1], 1, 1, 1, 1, 2, 1)), false);
        var slanted = Moving(Linear(1, AnimatedValue.Rotation, [0, 1], [.. Turn(Vector3.UnitZ, 0), .. Turn(Vector3.UnitZ, 60)]));
        slanted = slanted with { Nodes = [slanted.Nodes[0] with { Scale = new(3, 1, 1) }, .. slanted.Nodes.Skip(1)] };
        Compare("a slanted part", slanted, false);
        Compare("a flat part", Moving(Linear(3, AnimatedValue.Scale, [0, 1], 1, 1, 1, 1, 0, 1)), false);
        // Inside out from the middle on: the resting triangles belong to the largest pose.
        var turned = Moving(Linear(3, AnimatedValue.Scale, [0, 1], 1, 1, 1, -.5f, 1, 1));
        Require(!VertexAnimationSampler.Sample(turned, turned.Clips[0]).Pieces, "a part that turns inside out");
    }

    private static void Loops()
    {
        AnimatedModel Wave(float end) => Moving(Linear(3, AnimatedValue.Place, [2, 2.5f, 3], -3, 0, 0, -3, 1, 0, -3, end, 0));
        VertexAnimationFrames Frames(float end, bool? loop) => VertexAnimationSampler.Sample(Wave(end), Wave(end).Clips[0], 30, loop);
        Require(Frames(0, null) is { Loop: true, Frames: 30, FrameRate: 30 }, "it ends as it began: a loop, and the last frame is the first");
        Require(Frames(1, null) is { Loop: false, Frames: 31 }, "it ends elsewhere: once");
        Require(Frames(0, false) is { Loop: false, Frames: 31 }, "a closed clip that plays once keeps its end");
        Require(Frames(1, true) is { Loop: true, Frames: 31 }, "an open clip that repeats keeps its end");
        Compare("a loop", Wave(0), true);
        // The rate is moved a little, so that the last frame is the end of the clip.
        var odd = Moving(Linear(3, AnimatedValue.Place, [0, .99f], -3, 0, 0, -3, 1, 0));
        var frames = VertexAnimationSampler.Sample(odd, odd.Clips[0], 24);
        Require(frames.Frames == 25 && Math.Abs(frames.FrameRate - 24 / .99f) < 1e-3f, "the end of the clip is a frame");
    }

    private static void Refused()
    {
        void Fails(string name, string message, Action work)
        {
            try { work(); }
            catch (InvalidDataException exception)
            {
                Require(exception.Message.Contains(message, StringComparison.Ordinal), $"{name}: '{exception.Message}' does not say '{message}'");
                return;
            }
            throw new InvalidOperationException(name + " was not refused");
        }
        void Sample(AnimatedModel model, float rate = 30) => VertexAnimationSampler.Sample(model, model.Clips[0], rate);
        var move = Linear(3, AnimatedValue.Place, [0, 1], -3, 0, 0, -3, 1, 0);
        Fails("no triangles", "no triangles", () => Sample(Moving(move) with { Nodes = [Node(-1), Node(-1), Node(-1), Node(-1)] }));
        Fails("a single moment", "single moment", () => Sample(Moving(move with { Times = [0], Values = [1, 1, 1] })));
        Fails("no movement", "Nothing moves in 'Move'", () => Sample(Moving(move with { Values = [-3, 0, 0, -3, 0, 0] })));
        Fails("no shape moves", "Nothing moves", () => Sample(Blending() with { Clips = [new("Still", [Linear(0, AnimatedValue.Weights, [0, 1], 1, 0, 1, 0)])] }));
        Fails("a wrong rate", "1 to 240", () => Sample(Moving(move), 0));
        Fails("too long", "18,001 frames at 30", () => Sample(Moving(move with { Times = [0, 600] })));
        Fails("too long", "[limit vertex-animation-size: real constraint]", () => Sample(Moving(move with { Times = [0, 600] })));
        var many = new AnimatedMesh([.. Enumerable.Range(0, 70_000).Select(index => new Vector3(index % 7, index % 5, index % 3))], Enumerable.Repeat(Vector3.UnitY, 70_000).ToArray(), [], [], [0, 1, 2]);
        AnimatedModel Large(int nodes) => new([.. Enumerable.Range(0, nodes).Select(_ => Node(0))], [many], [new("Move", [Linear(0, AnimatedValue.Scale, [0, 4], 1, 1, 1, 1, 2, 1)])]);
        // 69 rows a frame: 118 frames fit, so 29 frames a second for four seconds.
        Fails("too many rows", "121 frames of 70,000 vertices do not fit into one texture (8,349 rows, 8,192 at most). Use 29 frames a second", () => Sample(Large(1)));
        Fails("too many vertices", "280,000 vertices", () => Sample(Large(4)));
        Fails("a damaged file", "damaged", () => VertexAnimationFile.Read(new byte[200], _library).Dispose());
        var circle = Moving(move);
        Fails("a circle", "their own parents", () => Sample(circle with { Nodes = [circle.Nodes[0] with { Parent = 1 }, .. circle.Nodes.Skip(1)] }));
    }

    // ---- glTF ----

    // A plate of two triangles below a node that moves; glTF axes: X to the left, Z to the front.
    internal static GltfFileTests.Maker Plate(bool normals = true, bool shape = false, string path = "translation", string? steps = null, float[]? values = null)
    {
        var make = new GltfFileTests.Maker();
        var attributes = new JsonObject { ["POSITION"] = make.Floats("VEC3", 3, 0, 0, 0, 1, 0, 0, 1, 2, 0, 0, 2, 0) };
        if (normals) attributes["NORMAL"] = make.Floats("VEC3", 3, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1);
        attributes["TEXCOORD_0"] = make.Floats("VEC2", 2, 0, 1, 1, 1, 1, 0, 0, 0);
        attributes["COLOR_0"] = make.Floats("VEC3", 3, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1);
        var primitive = new JsonObject { ["attributes"] = attributes, ["indices"] = make.Accessor(make.View(GltfFileTests.Shorts(0, 1, 2, 0, 2, 3)), 5123, "SCALAR", 6) };
        if (shape) primitive["targets"] = new JsonArray(new JsonObject { ["POSITION"] = make.Floats("VEC3", 3, 3, 0, 0, 3, 0, 0, 3, 0, 0, 3, 0, 0) });
        make.Meshes.Add(new JsonObject { ["primitives"] = new JsonArray(primitive) });
        make.Nodes.Add(new JsonObject { ["name"] = "Top", ["children"] = new JsonArray(1) });
        make.Nodes.Add(new JsonObject { ["name"] = "Plate", ["mesh"] = 0, ["translation"] = new JsonArray(5, 0, 0) });
        values ??= path switch { "translation" => [0, 0, 0, 4, 1, 2], "rotation" => [0, 0, 0, 1, 0, MathF.Sqrt(.5f), 0, MathF.Sqrt(.5f)], "weights" => [0, 1], _ => [1, 1, 1, 2, 2, 2] };
        var sampler = new JsonObject
        {
            ["input"] = make.Floats("SCALAR", 1, 0, 1),
            ["output"] = make.Floats(path switch { "rotation" => "VEC4", "weights" => "SCALAR", _ => "VEC3" }, path switch { "rotation" => 4, "weights" => 1, _ => 3 }, values)
        };
        if (steps is not null) sampler["interpolation"] = steps;
        make.Root["animations"] = new JsonArray(new JsonObject
        {
            ["name"] = "Go", ["samplers"] = new JsonArray(sampler),
            ["channels"] = new JsonArray(new JsonObject { ["sampler"] = 0, ["target"] = new JsonObject { ["node"] = path == "weights" ? 1 : 0, ["path"] = path } })
        });
        return make;
    }

    // The corner of the plate that the file puts at (1, 2, 0), at the end of the clip, against its place by the file's own matrices.
    private static void Gltf()
    {
        foreach (var path in new[] { "translation", "rotation", "scale", "weights" })
        {
            var file = Plate(shape: path == "weights", path: path).Read();
            var model = GltfAnimatedModel.Read(file);
            Require(model.Clips is [{ Name: "Go", Start: 0, End: 1 }], path + ": the clip");
            Compare("glTF " + path, model, path != "weights");
            var pose = path switch
            {
                "translation" => new GltfPose([4, 1, 2], [0, 0, 0, 1], [1, 1, 1]), "rotation" => new GltfPose([0, 0, 0], [0, Math.Sqrt(.5), 0, Math.Sqrt(.5)], [1, 1, 1]),
                "scale" => new GltfPose([0, 0, 0], [0, 0, 0, 1], [2, 2, 2]), _ => file.Nodes[0].Pose
            };
            var world = file.World(1, new Dictionary<int, GltfPose> { [0] = pose });
            var x = path == "weights" ? 4 : 1;
            var wanted = new Vector3(-(float)(world[0] * x + world[4] * 2 + world[12]), (float)(world[1] * x + world[5] * 2 + world[13]), (float)(world[2] * x + world[6] * 2 + world[14]));
            using var animation = VertexAnimationFile.Read(VertexAnimationFile.Make(VertexAnimationSampler.Sample(model, model.Clips[0]), new byte[32], _library), _library);
            var found = animation.Pose(animation.Info.Frames - 1).Vertices;
            Require(Vector3.Distance(wanted, new(found[36], found[37], found[38])) < 1e-3f, $"glTF {path}: {found[36]}, {found[37]}, {found[38]} and not {wanted}");
            Require(found[36 + 14] == 0 && found[36 + 16] == 1 && found[36 + 10] == 1 && found[36 + 11] == 0, $"glTF {path}: colour and UV");
        }
        // Without normals every triangle has its own corners, and the front of the plate looks along +Z in both axes.
        var flat = GltfAnimatedModel.Read(Plate(normals: false).Read());
        Require(flat.Meshes[0].Positions.Length == 6 && flat.Meshes[0].Normals.All(normal => normal == Vector3.UnitZ), "flat normals");
        Compare("glTF without normals", flat, true);
        // A node may have a matrix, as long as nothing moves it.
        var matrix = Plate();
        matrix.Nodes[1] = new JsonObject { ["mesh"] = 0, ["matrix"] = new JsonArray(0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 5, 6, 7, 1) };
        var placed = GltfAnimatedModel.Read(matrix.Read());
        var (places, _) = placed.At(placed.Clips[0], 0);
        Require(Vector3.Distance(Vector3.Transform(placed.Meshes[0].Positions[2], places[1]), new(-3, 7, 7)) < 1e-5f, "a matrix");
        Compare("glTF with a matrix", placed, true);
    }

    // #454: the plain colour of a material colours the vertices of its primitive; only a material that is not opaque has an alpha.
    private static void PlainColours()
    {
        static GltfFileTests.Maker Painted(string? alphaMode, int material = 0, JsonArray? factor = null)
        {
            var make = Plate();
            ((JsonObject)((JsonArray)((JsonObject)make.Meshes[0]!)["primitives"]!)[0]!)["material"] = material;
            var paint = new JsonObject { ["pbrMetallicRoughness"] = new JsonObject { ["baseColorFactor"] = factor ?? new JsonArray(.5, 1, .25, .5) } };
            if (alphaMode is not null) paint["alphaMode"] = alphaMode;
            make.Root["materials"] = new JsonArray(paint, new JsonObject { ["name"] = "Bare" });
            return make;
        }
        Vector4[] Colors(GltfFileTests.Maker make) => [.. GltfAnimatedModel.Read(make.Read()).Meshes[0].Colors.Distinct()];
        Vector4[] file = [new(1, 0, 0, 1), new(0, 1, 0, 1), new(0, 0, 1, 1), new(1, 1, 1, 1)];
        Require(Colors(Plate()).SequenceEqual(file), "no material changes nothing");
        Require(Colors(Painted(null, material: 1)).SequenceEqual(file), "a material without a colour is white");
        Require(Colors(Painted(null)).SequenceEqual(file.Select(color => color * new Vector4(.5f, 1, .25f, 1))), "an opaque material colours the vertices");
        Require(Colors(Painted("BLEND")).SequenceEqual(file.Select(color => color * new Vector4(.5f, 1, .25f, .5f))), "a see-through one gives its alpha too");
        foreach (var broken in new[] { Painted(null, material: 2), Painted(null, factor: new JsonArray(1, 1, 1)) })
        {
            try { GltfAnimatedModel.Read(broken.Read()); }
            catch (InvalidDataException) { continue; }
            throw new InvalidOperationException("a wrong material is not refused");
        }
    }

    private static void GltfRefused()
    {
        void Fails(string message, GltfFileTests.Maker make)
        {
            try { GltfAnimatedModel.Read(make.Read()); }
            catch (InvalidDataException exception)
            {
                Require(exception.Message.Contains(message, StringComparison.Ordinal), $"'{exception.Message}' does not say '{message}'");
                return;
            }
            throw new InvalidOperationException($"not refused: {message}");
        }
        Fails("'WAVY' is not known", Plate(steps: "WAVY"));
        Fails("needs 18", Plate(steps: "CUBICSPLINE"));
        Fails("needs 6", Plate(values: [0, 0, 0]));
        var still = Plate(path: "weights");
        Fails("shapes of a node that has none", still);
        var fixedNode = Plate();
        fixedNode.Nodes[0] = new JsonObject { ["children"] = new JsonArray(1), ["matrix"] = new JsonArray(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1) };
        Fails("a node that has a matrix", fixedNode);
        var twice = Plate();
        var channels = twice.Root["animations"]![0]!["channels"]!.AsArray();
        channels.Add(channels[0]!.DeepClone());
        Fails("a second channel", twice);
        var back = Plate();
        back.Root["animations"]![0]!["samplers"]![0]!["input"] = back.Floats("SCALAR", 1, 1, 1);
        Fails("times do not rise", back);
        // A target of an extension moves nothing here; it is no error.
        var other = Plate();
        other.Root["animations"]![0]!["channels"]!.AsArray().Add(new JsonObject { ["sampler"] = 0, ["target"] = new JsonObject { ["path"] = "pointer" } });
        Require(GltfAnimatedModel.Read(other.Read()).Clips[0].Tracks.Count == 1, "an unknown target is passed over");
        // A small file that asks for much: a list without data is as long as its count says. It is refused before it is read.
        var many = Plate();
        var list = many.Accessor(null, 5126, "VEC3", 20_000_000);
        many.Meshes[0]!["primitives"] = new JsonArray(Enumerable.Range(0, 3).Select(_ => (JsonNode)new JsonObject { ["attributes"] = new JsonObject { ["POSITION"] = list, ["NORMAL"] = list } }).ToArray());
        Fails("The model has 60,000,000 vertices", many);
        var corners = Plate();
        corners.Meshes[0]!["primitives"]![0]!["indices"] = corners.Accessor(null, 5125, "SCALAR", 60_000_000);
        Fails("too large to be read", corners);
    }

    // The two files that the Core test and the engines use.
    private static void Fixtures(string repository)
    {
        foreach (var (name, pieces) in new[] { ("Flag", false), ("BreakingBox", true) })
        {
            using var file = VertexAnimationFile.Read(File.ReadAllBytes(Path.Combine(repository, "Tests", "Fixtures", "VertexAnimation", name + ".lfbk")), _library);
            Require(file.Info.Pieces == pieces && file.Info.Frames > 1, name);
            var pose = file.Pose(file.Info.Frames / 2f);
            Require(pose.Vertices.Length == file.Info.Vertices * 18 && pose.Indices.Length == file.Info.Triangles * 3, name + ": its picture");
            for (var axis = 0; axis < 3; axis++)
                for (var at = axis; at < pose.Vertices.Length; at += 18)
                    Require(pose.Vertices[at] >= file.Info.BoundsMin[axis] - 1e-3f && pose.Vertices[at] <= file.Info.BoundsMax[axis] + 1e-3f, name + ": outside its box");
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Vertex animation: " + message);
    }
}
