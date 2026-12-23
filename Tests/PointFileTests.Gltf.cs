using System.Text;
using System.Text.Json.Nodes;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.PointSets.Files;

namespace LiberaFx.Tests;

// #115 stage 3: the points of a glTF.
internal static partial class PointFileTests
{
    private static JsonObject Primitive(int position, int? indices = null, int mode = 4, params (string Name, int Accessor)[] more)
    {
        var attributes = new JsonObject { ["POSITION"] = position };
        foreach (var (name, accessor) in more) attributes[name] = accessor;
        var primitive = new JsonObject { ["attributes"] = attributes, ["mode"] = mode };
        if (indices is { } at) primitive["indices"] = at;
        return primitive;
    }

    private static int Mesh(GltfFileTests.Maker make, params JsonNode[] primitives)
    {
        make.Meshes.Add(new JsonObject { ["primitives"] = new JsonArray(primitives) });
        return make.Meshes.Count - 1;
    }

    private static int Corners(GltfFileTests.Maker make, params int[] corners) => make.Accessor(make.View(GltfFileTests.Shorts(corners)), 5123, "SCALAR", corners.Length);

    // The points of another reader as a .glb, below two nodes that turn, scale and move them and that the numbers take off again.
    private static byte[] Glb(PointFileData data)
    {
        var make = new GltfFileTests.Maker();
        // The scene is: turned a quarter about Y (x, z become z, -x), twice as large, moved by 1, 2, 3.
        float[] Back(IReadOnlyList<double> p, int at, double[] moved, double scale)
        {
            var (x, y, z) = ((p[at] - moved[0]) / scale, (p[at + 1] - moved[1]) / scale, (p[at + 2] - moved[2]) / scale);
            return [(float)-z, (float)y, (float)x];
        }
        var positions = make.Floats("VEC3", 3, [.. Enumerable.Range(0, data.Count).SelectMany(point => Back(data.Positions, point * 3, [1, 2, 3], 2))]);
        var normals = make.Floats("VEC3", 3, [.. Enumerable.Range(0, data.Count).SelectMany(point => Back(Array.ConvertAll(data.Normals!, value => (double)value), point * 3, [0, 0, 0], 1))]);
        var mesh = Mesh(make, Primitive(positions, Corners(make, data.Triangles), 4, ("NORMAL", normals)));
        make.Nodes.Add(new JsonObject { ["children"] = new JsonArray(1), ["translation"] = new JsonArray(1, 2, 3), ["rotation"] = new JsonArray(0, Math.Sqrt(.5), 0, Math.Sqrt(.5)) });
        make.Nodes.Add(new JsonObject { ["mesh"] = mesh, ["scale"] = new JsonArray(2, 2, 2) });
        return make.Glb();
    }

    private static byte[] Ply(PointFileData data)
    {
        var text = new StringBuilder($"ply\nformat ascii 1.0\nelement vertex {data.Count}\nproperty double x\nproperty double y\nproperty double z\nproperty float nx\nproperty float ny\nproperty float nz\n" +
            $"element face {data.Triangles.Length / 3}\nproperty list uchar int vertex_indices\nend_header\n");
        for (var i = 0; i < data.Count; i++)
            text.Append(FormattableString.Invariant($"{data.Positions[i * 3]:R} {data.Positions[i * 3 + 1]:R} {data.Positions[i * 3 + 2]:R} {data.Normals![i * 3]:R} {data.Normals[i * 3 + 1]:R} {data.Normals[i * 3 + 2]:R}\n"));
        for (var i = 0; i < data.Triangles.Length; i += 3) text.Append($"3 {data.Triangles[i]} {data.Triangles[i + 1]} {data.Triangles[i + 2]}\n");
        return Encoding.ASCII.GetBytes(text.ToString());
    }

    // A square that a morph target lifts, with colours, UV, own values and bones, and beside it lines and points.
    internal static GltfFileTests.Maker Scene()
    {
        var make = new GltfFileTests.Maker();
        var position = make.Floats("VEC3", 3, 9, 9, 9, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0); // nobody uses the first one
        var color = make.Floats("VEC3", 3, 0, 0, 0, .5f, 0, 0, 0, .5f, 0, 0, 0, .5f, 2, 2, 2);
        var uv = make.Floats("VEC2", 2, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0);
        var heat = make.Floats("SCALAR", 1, 0, 1, 2, 3, 4);
        var wide = make.Floats("MAT4", 16, new float[80]);
        var lift = make.Floats("VEC3", 3, [.. Enumerable.Range(0, 5).SelectMany(_ => (float[])[0, 0, 4])]);
        var square = Primitive(position, Corners(make, 1, 2, 3, 1, 3, 4), 4, ("COLOR_0", color), ("TEXCOORD_0", uv), ("_HEAT", heat), ("_WIDE", wide));
        square["targets"] = new JsonArray(new JsonObject { ["POSITION"] = lift });
        make.Meshes.Add(new JsonObject { ["weights"] = new JsonArray(.25), ["primitives"] = new JsonArray(square) });
        make.Nodes.Add(new JsonObject { ["mesh"] = 0 });
        make.Nodes.Add(new JsonObject { ["mesh"] = Mesh(make, Primitive(position, null, 3), Primitive(position, null, 0)) });
        return make;
    }

    private static void Gltf()
    {
        // One figure in three formats: the same points and the same faces, to the last number but for the rounding of a turned scene.
        var obj = Encoding.ASCII.GetBytes(FigureObj([-1, 2, 3], 1, false));
        var figure = ObjFile.Read(obj);
        var first = BakeFile.Read(PointFileImport.Import("f.obj", obj, PointFileSettings.Usual("f.obj")).Bytes);
        foreach (var (name, bytes) in new[] { ("f.ply", Ply(figure)), ("f.glb", Glb(figure)) })
        {
            var other = BakeFile.Read(PointFileImport.Import(name, bytes, new(2, 3)).Bytes);
            Require(other.Indices.SequenceEqual(first.Indices) && other.Values.Length == first.Values.Length && other.Values.Zip(first.Values).All(pair => Near(pair.First, pair.Second, 1e-5)),
                name + ": the same points and faces as the OBJ.");
        }
        Require(PointFileSettings.Usual("f.GLB") == new PointFileSettings(2, 3) && PointFiles.SaysAxes("f.gltf") && !PointFiles.SaysAxes("f.ply"), "glTF says its axes.");

        var data = GltfPoints.Read(Scene().Read(), new HashSet<string> { "_HEAT" });
        Require(data is { Format: "glTF", Count: 4, Moves: false } && data.Positions.SequenceEqual([0d, 0, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1]) && data.Triangles.SequenceEqual([0, 1, 2, 0, 2, 3]),
            "A model has the points that its faces use, in the shape of its rest pose: " + string.Join(' ', data.Positions));
        Require(data.Colors!.SequenceEqual([.5f, 0, 0, 1, 0, .5f, 0, 1, 0, 0, .5f, 1, 2, 2, 2, 1]) && data.Uvs!.SequenceEqual([0f, 1, 1, 1, 1, 0, 0, 0]), "Colours are linear, and V is 0 at the top.");
        Require(data.Values is [{ Name: "_HEAT", Width: 1 }] && data.Values[0].Numbers!.SequenceEqual([1f, 2, 3, 4]) && data.Unread.SequenceEqual(["_WIDE", "lines", "points"]), "Own values, and what is not read: " + string.Join(", ", data.Unread));

        // Without faces the lines count, without both the points.
        var scene = Scene();
        scene.Nodes.RemoveAt(0);
        Require(GltfPoints.Read(scene.Read()) is { Count: 5, Lines.Length: 8, Triangles.Length: 0 }, "Lines.");
        ((JsonArray)scene.Meshes[1]!["primitives"]!).RemoveAt(0);
        Require(GltfPoints.Read(scene.Read()) is { Count: 5, Lines.Length: 0, Triangles.Length: 0, Colors: null, Normals: null }, "Points.");

        // A node that mirrors, and one that is not evenly scaled: outside stays outside, and normals stay square to their face.
        var twice = new GltfFileTests.Maker();
        var slope = twice.Floats("VEC3", 3, 0, 0, 0, 1, -1, 0, 1, -1, 1);
        var normal = twice.Floats("VEC3", 3, [.. Enumerable.Range(0, 3).SelectMany(_ => (float[])[-MathF.Sqrt(.5f), -MathF.Sqrt(.5f), 0])]);
        Mesh(twice, Primitive(slope, null, 4, ("NORMAL", normal)));
        twice.Nodes.Add(new JsonObject { ["mesh"] = 0, ["scale"] = new JsonArray(1, 3, 1) });
        twice.Nodes.Add(new JsonObject { ["mesh"] = 0, ["scale"] = new JsonArray(-1, 1, 1), ["translation"] = new JsonArray(5, 0, 0) });
        var both = GltfPoints.Read(twice.Read());
        Require(both.Count == 6, "A mesh at two places gives its points twice.");
        for (var i = 0; i < 6; i += 3)
        {
            double[] P(int corner) => both.Positions[(both.Triangles[i + corner] * 3)..(both.Triangles[i + corner] * 3 + 3)];
            var (a, b, c) = (P(0), P(1), P(2));
            double[] u = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], v = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
            double[] n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
            var size = Math.Sqrt(n.Sum(value => value * value));
            var given = both.Normals![(both.Triangles[i] * 3)..(both.Triangles[i] * 3 + 3)];
            Require(n.Zip(given).All(pair => Near(pair.First / size, pair.Second)), $"Face and normal agree at place {i / 3}: {string.Join(' ', n.Select(value => value / size))} and {string.Join(' ', given)}.");
        }

        // Bones: a vertex stands where its joints take it, and the place of the mesh's own node counts for nothing.
        var bones = new GltfFileTests.Maker();
        var arm = bones.Floats("VEC3", 3, 0, 0, 0, 1, 0, 0, 2, 0, 0);
        var joints = bones.Accessor(bones.View([0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0]), 5121, "VEC4", 3);
        var weights = bones.Floats("VEC4", 4, 1, 0, 0, 0, .5f, .5f, 0, 0, 1, 0, 0, 0);
        var bind = bones.Floats("MAT4", 16, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -1, 0, 0, 1);
        Mesh(bones, Primitive(arm, null, 4, ("JOINTS_0", joints), ("WEIGHTS_0", weights)));
        bones.Nodes.Add(new JsonObject { ["mesh"] = 0, ["skin"] = 0, ["translation"] = new JsonArray(100, 0, 0) });
        bones.Nodes.Add(new JsonObject { ["children"] = new JsonArray(2), ["translation"] = new JsonArray(0, 5, 0) });
        bones.Nodes.Add(new JsonObject { ["translation"] = new JsonArray(1, 0, 0), ["scale"] = new JsonArray(3, 1, 1) });
        bones.Root["skins"] = new JsonArray(new JsonObject { ["joints"] = new JsonArray(1, 2), ["inverseBindMatrices"] = bind });
        var posed = GltfPoints.Read(bones.Read());
        Require(posed.Moves && posed.Positions.Zip([0d, 5, 0, 1, 5, 0, 4, 5, 0]).All(pair => Near(pair.First, pair.Second)) && posed.Unread.Count == 0, "Bones: " + string.Join(' ', posed.Positions));
        var wrong = new[] { (bones.Root["skins"]![0]!, "joints", (JsonNode)new JsonArray(1), "names joint 1, and the skin has 1"), (bones.Root["skins"]![0]!, "joints", new JsonArray(1, 1), "names a joint twice"), (bones.Root["skins"]![0]!, "joints", new JsonArray(), "has no joints") };
        foreach (var (at, name, value, message) in wrong)
        {
            var kept = at[name]!.DeepClone();
            at[name] = value;
            Expect(() => GltfPoints.Read(bones.Read()), message);
            at[name] = kept;
        }
        bones.Root["animations"] = new JsonArray(new JsonObject());
        Require(GltfPoints.Read(bones.Read()).Moves, "An animation is told.");

        // Little bytes that stand for a lot: one mesh at many places.
        var many = new GltfFileTests.Maker();
        Mesh(many, Primitive(many.Accessor(null, 5126, "VEC3", 3_000_000), null, 0));
        for (var i = 0; i < 40; i++) many.Nodes.Add(new JsonObject { ["mesh"] = 0 });
        Expect(() => GltfPoints.Read(many.Read()), "the scene is too large");
        while (many.Nodes.Count > 4) many.Nodes.RemoveAt(4);
        Expect(() => GltfPoints.Read(many.Read()), "more than 8000000 points");
        Expect(() => GltfPoints.Read(new GltfFileTests.Maker().Read()), "shows no shape");
    }

    // A .gltf with its numbers in a file beside it: both are the file.
    private static async Task SideFiles()
    {
        var folder = Folder();
        try
        {
            var outside = Path.Combine(folder, "outside");
            var project = Path.Combine(folder, "project");
            Directory.CreateDirectory(Path.Combine(outside, "parts"));
            Directory.CreateDirectory(project);
            var (json, data) = Scene().Gltf("parts/scene.bin");
            var path = Path.Combine(outside, "scene.gltf");
            File.WriteAllBytes(path, json);
            Expect(() => PointFileCache.Get(path, new HashSet<string>()), "'parts/scene.bin' is not there");
            File.WriteAllBytes(Path.Combine(outside, "parts", "scene.bin"), data);
            var hash = PointFileCache.Get(path, new HashSet<string>()).Hash;
            Require(PointFileCache.Hash(path) == hash, "One hash, whoever asks.");

            // A copy in the project: the same file is not copied twice, and another one of that name writes nothing over.
            Require(PointFileCopy.IsOutside(path, project) && !PointFileCopy.IsOutside(path, null) && !PointFileCopy.IsOutside(Path.Combine(project, "a.obj"), project), "What lies outside.");
            var copy = PointFileCopy.IntoProject(path, project);
            Require(copy == Path.Combine(project, "Point Files", "scene.gltf") && PointFileCache.Hash(copy) == hash && PointFileCopy.IntoProject(path, project) == copy, "The copy has its side file.");
            data[^1] ^= 1;
            await Task.Delay(20);
            File.WriteAllBytes(Path.Combine(outside, "parts", "scene.bin"), data);
            Require(PointFileCache.Hash(path) is { } changed && changed != hash, "Another side file is another file.");
            var second = PointFileCopy.IntoProject(path, project);
            Require(second == Path.Combine(project, "Point Files", "scene 2", "scene.gltf") && PointFileCache.Hash(copy) == hash && PointFileCache.Hash(second) == PointFileCache.Hash(path), "Nothing is written over.");
            Expect(() => GltfFile.SidePath(path, "../x.bin"), "outside the folder");

            // A big file is counted in the background, and one that cannot be read is told once, not over and over.
            var big = Path.Combine(outside, "big.obj");
            File.WriteAllText(big, new string('#', 5 << 20));
            using (File.Open(big, FileMode.Open, FileAccess.Read, FileShare.None))
            {
                using var ready = new SemaphoreSlim(0);
                Require(!PointFileCache.TryHash(big, () => ready.Release(), out _) && await ready.WaitAsync(20_000), "A big file does not keep anybody waiting.");
                Require(PointFileCache.TryHash(big, () => ready.Release(), out var none) && none is null, "It cannot be read, and that is known now.");
            }
        }
        finally { Directory.Delete(folder, true); }
    }
}
