using System.Buffers.Binary;
using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Services.Files;

namespace LiberaFx.Tests;

// The one reader of glTF (#115, #351): files written here, by hand, and the same files cut and damaged.
internal static class GltfFileTests
{
    public static void Run()
    {
        Containers();
        Accessors();
        Shapes();
        Nodes();
        Refused();
        Damaged();
        Console.WriteLine("glTF: containers, accessors, meshes, nodes, refused and damaged files passed.");
    }

    // One buffer with everything in it, and the JSON that shows it.
    internal sealed class Maker
    {
        private readonly MemoryStream _data = new();
        public readonly JsonArray Views = [], Accessors = [], Meshes = [], Nodes = [];
        public readonly JsonObject Root = [];

        public int View(byte[] bytes, int stride = 0)
        {
            while (_data.Length % 4 != 0) _data.WriteByte(0xCD);
            var view = new JsonObject { ["buffer"] = 0, ["byteOffset"] = _data.Length, ["byteLength"] = bytes.Length };
            if (stride > 0) view["byteStride"] = stride;
            _data.Write(bytes);
            Views.Add(view);
            return Views.Count - 1;
        }

        public int Accessor(int? view, int component, string type, int count, bool normalized = false, int offset = 0, JsonObject? sparse = null)
        {
            var accessor = new JsonObject { ["componentType"] = component, ["type"] = type, ["count"] = count };
            if (view is { } at) accessor["bufferView"] = at;
            if (normalized) accessor["normalized"] = true;
            if (offset > 0) accessor["byteOffset"] = offset;
            if (sparse is not null) accessor["sparse"] = sparse;
            Accessors.Add(accessor);
            return Accessors.Count - 1;
        }

        public int Floats(string type, int width, params float[] values) => Accessor(View(Bytes(values)), 5126, type, values.Length / width);

        private JsonObject Json()
        {
            var root = (JsonObject)Root.DeepClone();
            root["asset"] ??= new JsonObject { ["version"] = "2.0" };
            foreach (var (name, list) in new[] { ("bufferViews", Views), ("accessors", Accessors), ("meshes", Meshes), ("nodes", Nodes) })
                if (list.Count > 0) root[name] ??= list.DeepClone();
            return root;
        }

        public byte[] Glb()
        {
            var json = Json();
            json["buffers"] ??= new JsonArray(new JsonObject { ["byteLength"] = _data.Length });
            var text = Encoding.UTF8.GetBytes(json.ToJsonString());
            Array.Resize(ref text, text.Length + 3 & ~3);
            for (var i = text.Length - 1; i >= 0 && text[i] == 0; i--) text[i] = (byte)' ';
            var data = _data.ToArray();
            using var file = new MemoryStream();
            void Number(uint value) { var bytes = new byte[4]; BinaryPrimitives.WriteUInt32LittleEndian(bytes, value); file.Write(bytes); }
            Number(0x46546C67); Number(2); Number((uint)(12 + 8 + text.Length + 8 + data.Length));
            Number((uint)text.Length); Number(0x4E4F534A); file.Write(text);
            Number((uint)data.Length); Number(0x004E4942); file.Write(data);
            return file.ToArray();
        }

        public (byte[] Json, byte[] Data) Gltf(string uri)
        {
            var (json, data) = (Json(), _data.ToArray());
            json["buffers"] ??= new JsonArray(new JsonObject { ["byteLength"] = data.Length, ["uri"] = uri == "data" ? "data:application/octet-stream;base64," + Convert.ToBase64String(data) : uri });
            return (Encoding.UTF8.GetBytes(json.ToJsonString()), data);
        }

        public GltfFile Read() => GltfFile.Read(Glb());
    }

    internal static byte[] Bytes(params float[] values)
    {
        var bytes = new byte[values.Length * 4];
        for (var i = 0; i < values.Length; i++) BinaryPrimitives.WriteSingleLittleEndian(bytes.AsSpan(i * 4), values[i]);
        return bytes;
    }

    internal static byte[] Shorts(params int[] values)
    {
        var bytes = new byte[values.Length * 2];
        for (var i = 0; i < values.Length; i++) BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(i * 2), (ushort)values[i]);
        return bytes;
    }

    // A square with a morph target, on a node below another one.
    private static Maker Square()
    {
        var make = new Maker();
        var position = make.Floats("VEC3", 3, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0);
        var up = make.Floats("VEC3", 3, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1);
        var own = make.Floats("SCALAR", 1, 5, 6, 7, 8);
        var corners = make.Accessor(make.View(Shorts(0, 1, 2, 0, 2, 3)), 5123, "SCALAR", 6);
        make.Meshes.Add(new JsonObject
        {
            ["name"] = "Square", ["weights"] = new JsonArray(.25),
            ["primitives"] = new JsonArray(new JsonObject { ["attributes"] = new JsonObject { ["POSITION"] = position, ["_LETTER"] = own }, ["indices"] = corners, ["targets"] = new JsonArray(new JsonObject { ["POSITION"] = up }) })
        });
        make.Nodes.Add(new JsonObject { ["name"] = "Top", ["children"] = new JsonArray(1), ["translation"] = new JsonArray(10, 0, 0), ["rotation"] = new JsonArray(0, 0, Math.Sqrt(.5), Math.Sqrt(.5)) });
        make.Nodes.Add(new JsonObject { ["name"] = "Under", ["mesh"] = 0, ["scale"] = new JsonArray(2, 3, 4) });
        return make;
    }

    private static void Containers()
    {
        void Same(GltfFile file, string what) => Require(file.Floats(0, 3).SequenceEqual([0f, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0]) && file.Triangles(file.Meshes[0].Primitives[0]).SequenceEqual([0, 1, 2, 0, 2, 3]), what);
        var square = Square();
        Same(square.Read(), "A .glb.");
        Same(GltfFile.Read(square.Gltf("data").Json), "Data inside the .gltf.");
        var (json, data) = square.Gltf("parts/my%20file.bin");
        string? asked = null;
        Same(GltfFile.Read([0xEF, 0xBB, 0xBF, .. json], name => { asked = name; return data; }), "A side file.");
        Require(asked == "parts/my file.bin", "The name is decoded.");

        var folder = Path.Combine(Path.GetTempPath(), "liberafx-gltf-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(folder, "parts"));
        try
        {
            File.WriteAllBytes(Path.Combine(folder, "square.gltf"), json);
            Expect(() => GltfFile.Load(Path.Combine(folder, "square.gltf")).Floats(0, 3), "'parts/my file.bin' is not there");
            File.WriteAllBytes(Path.Combine(folder, "parts", "my file.bin"), data);
            Same(GltfFile.Load(Path.Combine(folder, "square.gltf")), "Files on the disk.");
        }
        finally { Directory.Delete(folder, true); }

        // Names that lead anywhere else never reach whoever opens files.
        foreach (var name in (string[])["http://localhost/a.bin", "file:///c:/a.bin", "c:/a.bin", "c:a.bin", "/a.bin", "//server/a.bin", "\\\\\\\\server\\\\a.bin", "../a.bin", "x/../../a.bin", "%2e%2e/a.bin", "x/%2E%2E/a.bin", ".. /a.bin", "a//b.bin", "a%00.bin", "a.bin?x", ""])
        {
            var called = false;
            Expect(() => GltfFile.Read(square.Gltf(name).Json, _ => { called = true; return data; }).Floats(0, 3), "is not a file next to the .gltf");
            Require(!called, $"'{name}' is not asked for.");
        }
        Expect(() => GltfFile.Read(json, _ => data[..^1]).Floats(0, 3), "should have");
        Expect(() => GltfFile.Read(square.Gltf("data:text/plain,abc").Json).Floats(0, 3), "is not base64");
        Expect(() => GltfFile.Read(square.Gltf("data:;base64,$$$").Json).Floats(0, 3), "is damaged");
    }

    private static void Accessors()
    {
        var make = new Maker();
        // Every type of number, normalized or not, in items further apart than they are long.
        var signed = make.Accessor(make.View([0x80, 0x7F, 0, 9, 0x81, 1, 0xFF, 9], 4), 5120, "VEC3", 2, true);
        var bytes = make.Accessor(make.View([0, 255, 51, 0]), 5121, "SCALAR", 3, true);
        var shorts = make.Accessor(make.View(Shorts(9, 0x8000, 0x7FFF)), 5122, "VEC2", 1, true, 2);
        var words = make.Accessor(make.View(Shorts(65535, 0)), 5123, "SCALAR", 2, true);
        var plain = make.Accessor(make.View([0xFE, 3]), 5120, "SCALAR", 2);
        var longs = make.Accessor(make.View([1, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF]), 5125, "SCALAR", 2);
        // Columns of small matrices begin at four bytes.
        var matrix = make.Accessor(make.View([1, 2, 3, 0, 4, 5, 6, 0, 7, 8, 9, 0]), 5121, "MAT3", 1);
        JsonObject Sparse(int count, int[] at, params float[] values) => new()
        {
            ["count"] = count, ["indices"] = new JsonObject { ["bufferView"] = make.View(Shorts(at)), ["componentType"] = 5123 }, ["values"] = new JsonObject { ["bufferView"] = make.View(Bytes(values)) }
        };
        var zeros = make.Accessor(null, 5126, "VEC3", 2);
        var single = make.Accessor(null, 5126, "VEC2", 4, sparse: Sparse(2, [1, 3], 1, 2, 3, 4));
        var changed = make.Accessor(make.View(Bytes(1, 2, 3)), 5126, "SCALAR", 3, sparse: Sparse(1, [2], 30));
        var falling = make.Accessor(null, 5126, "SCALAR", 4, sparse: Sparse(2, [3, 1], 1, 2));
        var beyond = make.Accessor(null, 5126, "SCALAR", 2, sparse: Sparse(1, [2], 1));
        var nothing = make.Floats("SCALAR", 1, 1, float.NaN);
        var file = make.Read();
        bool Is(int accessor, int width, params float[] expected) => file.Floats(accessor, width).Zip(expected).All(pair => Math.Abs(pair.First - pair.Second) < 1e-6f) && file.Floats(accessor, width).Length == expected.Length;
        Require(Is(signed, 3, -1, 1, 0, -1, 1 / 127f, -1 / 127f) && Is(bytes, 1, 0, 1, .2f) && Is(shorts, 2, -1, 1) && Is(words, 1, 1, 0) && Is(plain, 1, -2, 3), "Whole numbers.");
        Require(Is(matrix, 9, 1, 2, 3, 4, 5, 6, 7, 8, 9) && Is(zeros, 3, new float[6]) && Is(single, 2, 0, 0, 1, 2, 0, 0, 3, 4) && Is(changed, 1, 1, 2, 30), "Matrices, zeros and sparse items.");
        Expect(() => file.Indices(longs), "index 4294967295 is too big");
        Expect(() => file.Indices(zeros, 3), "whole numbers from 0 on");
        Expect(() => file.Floats(zeros, 2), "needs 2 numbers and has 3");
        Expect(() => file.Floats(99, 1), "there is no number 99");
        Expect(() => file.Floats(falling, 1), "do not rise");
        Expect(() => file.Floats(beyond, 1), "do not rise");
        Expect(() => file.Floats(nothing, 1), "no number");
    }

    private static void Shapes()
    {
        int[] Cut(int mode, bool lines, params int[] corners)
        {
            var make = new Maker();
            var position = make.Accessor(null, 5126, "VEC3", 6);
            var indices = make.Accessor(make.View(Shorts(corners)), 5123, "SCALAR", corners.Length);
            make.Meshes.Add(new JsonObject { ["primitives"] = new JsonArray(new JsonObject { ["mode"] = mode, ["attributes"] = new JsonObject { ["POSITION"] = position }, ["indices"] = indices }) });
            var file = make.Read();
            return lines ? file.Lines(file.Meshes[0].Primitives[0]) : file.Triangles(file.Meshes[0].Primitives[0]);
        }
        Require(Cut(5, false, 0, 1, 2, 3, 4).SequenceEqual([0, 1, 2, 1, 3, 2, 2, 3, 4]), "Every second triangle of a strip turns around.");
        Require(Cut(5, false, 0, 1, 2, 2, 3, 3, 4, 5).SequenceEqual([0, 1, 2, 3, 5, 4]), "The jumps of a strip are no triangles: " + string.Join(' ', Cut(5, false, 0, 1, 2, 2, 3, 3, 4, 5)));
        Require(Cut(6, false, 0, 1, 2, 3).SequenceEqual([1, 2, 0, 2, 3, 0]) && Cut(0, false, 0, 1, 2).Length == 0, "A fan, and points.");
        Require(Cut(1, true, 0, 1, 2, 3).SequenceEqual([0, 1, 2, 3]) && Cut(2, true, 0, 1, 2).SequenceEqual([0, 1, 1, 2, 2, 0]) && Cut(3, true, 0, 1, 2).SequenceEqual([0, 1, 1, 2]) && Cut(4, true, 0, 1, 2).Length == 0, "Lines, loops and strips of lines.");
        Expect(() => Cut(4, false, 0, 1), "whole triangles");
        Expect(() => Cut(4, false, 0, 1, 6), "a corner names vertex 6, and there are 6");
    }

    private static void Nodes()
    {
        var square = Square();
        var file = square.Read();
        var primitive = file.Meshes[0].Primitives[0];
        Require(file.Nodes[1] is { Name: "Under", Parent: 0, Mesh: 0, Skin: null } && file.Nodes[1].Weights.SequenceEqual([.25f]) && file.Nodes[0].Weights.Length == 0 && file.SceneNodes.SequenceEqual([0, 1]), "Names, parents and the weights of the mesh.");
        Require(primitive.Targets.Single()["POSITION"] == 1 && file.Floats(primitive.Attributes["_LETTER"], 1).SequenceEqual([5f, 6, 7, 8]) && file.VertexCount(primitive) == 4, "Morph targets and own attributes.");
        double[] Move(double[] m, double x, double y, double z) => [m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13], m[2] * x + m[6] * y + m[10] * z + m[14]];
        bool Near(double[] value, params double[] expected) => value.Zip(expected).All(pair => Math.Abs(pair.First - pair.Second) < 1e-9);
        // First larger, then a quarter turn around Z, then ten metres along X.
        Require(Near(Move(file.World(1), 1, 1, 1), 7, 2, 4), "Scale, rotation and place, from the node to the top.");
        Require(Near(Move(file.World(1, new Dictionary<int, GltfPose> { [0] = new([0, 5, 0], [0, 0, 0, 1], [1, 1, 1]) }), 1, 1, 1), 2, 8, 4), "Another pose for one node.");

        ((JsonObject)square.Nodes[1]!)["weights"] = new JsonArray(.75);
        square.Nodes.Add(new JsonObject { ["matrix"] = new JsonArray(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1), ["skin"] = 0 });
        square.Root["skins"] = new JsonArray(new JsonObject { ["joints"] = new JsonArray(0) });
        square.Root["scenes"] = new JsonArray(new JsonObject { ["nodes"] = new JsonArray(0) }, new JsonObject { ["nodes"] = new JsonArray(2, 0) });
        square.Root["scene"] = 1;
        file = square.Read();
        Require(file.Nodes[1].Weights.SequenceEqual([.75f]) && file.Nodes[2] is { Skin: 0, Matrix.Length: 16 } && Near(Move(file.World(2), 0, 0, 0), 1, 2, 3) && file.SceneNodes.SequenceEqual([2, 0, 1]), "Weights of the node, a matrix, a skin and the file's scene.");
    }

    private static void Refused()
    {
        void Change(Action<Maker> change, string message) { var make = Square(); change(make); Expect(() => Everything(make.Glb()), message); }
        JsonObject Primitive(Maker make) => (JsonObject)make.Meshes[0]!["primitives"]![0]!;
        foreach (var name in (string[])["KHR_draco_mesh_compression", "EXT_meshopt_compression", "KHR_meshopt_compression"])
            Change(make => make.Root["extensionsRequired"] = new JsonArray(name), $"compressed ({name})");
        Change(make => make.Root["extensionsRequired"] = new JsonArray("ACME_shapes"), "needs 'ACME_shapes'");
        Change(make => { Primitive(make)["extensions"] = new JsonObject { ["KHR_draco_mesh_compression"] = new JsonObject() }; ((JsonObject)make.Accessors[0]!).Remove("bufferView"); }, "compressed (KHR_draco");
        var known = Square();
        known.Root["extensionsRequired"] = new JsonArray("KHR_mesh_quantization", "KHR_materials_unlit", "KHR_texture_transform");
        Everything(known.Glb());

        Change(make => make.Root["asset"] = new JsonObject { ["version"] = "1.0" }, "version '1.0' is not read");
        Change(make => make.Root["asset"] = new JsonObject { ["version"] = "2.1", ["minVersion"] = "2.1" }, "is not read");
        Change(make => make.Nodes[1]!["children"] = new JsonArray(0), "their own children");
        Change(make => make.Nodes[1]!["children"] = new JsonArray(1), "or is its own");
        Change(make => make.Nodes.Add(new JsonObject { ["children"] = new JsonArray(1) }), "two parents");
        Change(make => { for (var i = 2; i < 600; i++) make.Nodes.Add(new JsonObject()); for (var i = 1; i < 599; i++) make.Nodes[i]!["children"] = new JsonArray(i + 1); }, "nested deeper");
        Change(make => { make.Root["scenes"] = new JsonArray(new JsonObject { ["nodes"] = new JsonArray(1) }); }, "one that has a parent");
        Change(make => make.Nodes[1]!["mesh"] = 1, "nodes[1].mesh: there is no number 1, only 1");
        Change(make => make.Nodes[1]!["skin"] = 0, "there is no number 0");
        Change(make => make.Nodes[1]!["weights"] = new JsonArray(1, 2), "it needs 1 numbers");
        Change(make => make.Nodes[0]!["rotation"] = new JsonArray(1, 2, 3), "it needs 4 numbers");
        Change(make => make.Accessors[0]!["count"] = 5, "ends behind the end of buffer view");
        Change(make => make.Accessors[0]!["count"] = int.MaxValue, "are too many");
        Change(make => make.Accessors[0]!["count"] = -1, "no whole number from 0 on");
        Change(make => make.Accessors[0]!["count"] = 1.5, "no whole number from 0 on");
        Change(make => make.Accessors[0]!["componentType"] = 5124, "component type 5124");
        Change(make => make.Accessors[0]!["type"] = "VEC9", "type 'VEC9'");
        Change(make => make.Accessors[2]!["count"] = 3, "_LETTER has 3 items for 4 vertices");
        Change(make => make.Views[0]!["byteLength"] = int.MaxValue, "ends behind the end of buffer 0");
        Change(make => make.Views[0]!["byteStride"] = 4, "on top of each other");
        Change(make => Primitive(make)["mode"] = 7, "mode 7");
        Change(make => make.Root["buffers"] = new JsonArray(new JsonObject { ["byteLength"] = 1_000_000 }), "should have 1000000 bytes");
        Change(make => make.Root["meshes"] = "none", "'meshes' is not a list");
        Expect(() => GltfFile.Read(Encoding.UTF8.GetBytes("{\"asset\":{\"version\":\"\\ud800\"}}")), "damaged text");
        Expect(() => GltfFile.Read("[]"u8.ToArray()), "not a glTF");
        Expect(() => GltfFile.Read(Encoding.UTF8.GetBytes(string.Concat(Enumerable.Repeat("[", 100_000)))), "damaged");
    }

    private static void Everything(byte[] bytes)
    {
        var file = GltfFile.Read(bytes, _ => null);
        foreach (var primitive in file.Meshes.SelectMany(mesh => mesh.Primitives))
        {
            foreach (var accessor in primitive.Attributes.Values.Concat(primitive.Targets.SelectMany(target => target.Values)))
                if (file.Count(accessor) < 1000) file.Floats(accessor, file.Width(accessor));
            file.Triangles(primitive);
            file.Lines(primitive);
        }
        foreach (var node in file.SceneNodes) file.World(node);
    }

    private static void Damaged()
    {
        var watch = Stopwatch.StartNew();
        var (read, refused) = (0, 0);
        var before = GC.GetTotalAllocatedBytes();
        void Try(byte[] bytes)
        {
            try { Everything(bytes); read++; }
            catch (InvalidDataException exception) when (exception.Message.Length > 10) { refused++; }
        }
        foreach (var bytes in new[] { Square().Glb(), Square().Gltf("data").Json })
        {
            for (var length = 0; length < bytes.Length; length++) Try(bytes[..length]);
            foreach (var value in (byte[])[0, 1, 34, 44, 45, 48, 57, 91, 92, 93, 123, 127, 128, 255])
                for (var at = 0; at < bytes.Length; at++)
                {
                    if (bytes[at] == value) continue;
                    var damaged = (byte[])bytes.Clone();
                    damaged[at] = value;
                    Try(damaged);
                }
        }
        var average = (GC.GetTotalAllocatedBytes() - before) / (read + refused);
        Require(read > 1000 && refused > 1000 && average < 1 << 20 && watch.Elapsed < TimeSpan.FromMinutes(2), $"{read} read, {refused} refused, {average} bytes each, {watch.Elapsed}.");
        Console.WriteLine($"glTF: {read + refused} cut or damaged files ({read} still read, {refused} refused with a message), {average} bytes each, {watch.Elapsed.TotalSeconds:0.0} s.");
    }

    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }

    private static void Expect(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException exception)
        {
            Require(exception.Message.Contains(message, StringComparison.Ordinal), $"Expected '{message}', got '{exception.Message}'.");
            return;
        }
        throw new InvalidOperationException($"Expected an error with '{message}'.");
    }
}
