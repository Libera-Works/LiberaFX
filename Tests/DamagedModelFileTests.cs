using System.Buffers.Binary;
using System.Diagnostics;
using System.Globalization;
using System.Numerics;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// Model files come from strangers. Every file here is broken in a way that its number fixes, and is read as the editor reads it: it ends soon,
// with little memory, as finite numbers or with the reader's own message. GltfFileTests and PointFileTests change every single byte; here
// whole values change: counts, indices, links between the parts of a file, and numbers that are none or huge.
internal static partial class DamagedModelFileTests
{
    private const int Each = 1500;
    private const long MostMemory = 640L << 20;
    private static readonly TimeSpan MostTime = TimeSpan.FromSeconds(8);
    private static readonly byte[] Hash = new byte[32];
    private static readonly HashSet<string> Faults = [];
    private static string _library = "";
    private static int _read, _refused;
    private static long _most;
    private static double _longest;
    private static volatile string _now = "";
    private static long _since;

    public static void Run()
    {
        _library = PreviewNativeLibrary.ResolveLibraryPath();
        var watch = Stopwatch.StartNew();
        // A read that never ends cannot be stopped from inside, so another thread looks at the clock.
        Exception? failed = null;
        var work = new Thread(() => { try { Everything(); } catch (Exception exception) { failed = exception; } }) { IsBackground = true };
        Volatile.Write(ref _since, Stopwatch.GetTimestamp());
        work.Start();
        while (!work.Join(200))
            if (Stopwatch.GetElapsedTime(Volatile.Read(ref _since)) > 3 * MostTime) throw new InvalidOperationException($"{_now}: the read does not end." + All());
        if (failed is not null) throw new InvalidOperationException("Damaged model files: " + failed.Message, failed);
        if (Faults.Count > 0) throw new InvalidOperationException("Damaged model files." + All());
        if (_read < 1000 || _refused < 1000) throw new InvalidOperationException($"{_read} read and {_refused} refused: the changes are too weak or too strong to say anything.");
        Console.WriteLine($"Damaged model files: {_read} still read, {_refused} refused with a message; at most {_most >> 20} MB and {_longest * 1000:0} ms for one, {watch.Elapsed.TotalSeconds:0.0} s.");
    }

    private static string All() { lock (Faults) return $" {Faults.Count} faults:\n" + string.Join("\n", Faults.Take(40)); }

    private static void Everything()
    {
        var fixtures = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "VertexAnimation");
        foreach (var (name, bytes) in new (string, byte[])[]
        {
            ("WavingStrip.glb", File.ReadAllBytes(Path.Combine(fixtures, "WavingStrip.glb"))), ("BonesStrip.glb", File.ReadAllBytes(Path.Combine(fixtures, "BonesStrip.glb"))),
            ("Leg.glb", VertexAnimationTests.Leg(Vector3.UnitZ, shape: true).Glb()), ("Shape.glb", VertexAnimationTests.Plate(normals: false, shape: true, path: "weights").Glb()),
            ("Scene.glb", PointFileTests.Scene().Glb())
        })
        {
            Read(name, bytes, whole: true);
            for (var number = 0; number < Each; number++)
            {
                var random = new Random(number);
                var (json, data) = Parts(bytes);
                Read($"{name} #{number}", (number % 5) switch
                {
                    0 => Glb(json, data[..random.Next(data.Length)], keep: number % 2 == 0), // the data is cut, and the file says so or not
                    1 => Glb(json, Words(data, random, 1 + random.Next(3)), true),
                    2 => Bytes(bytes, random, 1 + random.Next(4)),
                    _ => Glb(Values(json, random, 1 + random.Next(3)), data, true)
                });
            }
        }
        foreach (var (name, bytes, text) in new[]
        {
            ("face.obj", Encoding.ASCII.GetBytes(PointFileTests.FaceObj(PointFileTests.Ring)), true), ("values.ply", PointFileTests.ValuesPly(), true),
            ("little.ply", PointFileTests.PlyBinary(true), false), ("big.ply", PointFileTests.PlyBinary(false), false),
            ("plain.fbx", PointFileTests.RichFbx(false, false), false), ("packed.fbx", PointFileTests.RichFbx(true, true), false)
        })
        {
            Read(name, bytes, whole: true);
            for (var number = 0; number < Each; number++)
            {
                var random = new Random(number);
                Read($"{name} #{number}", (number % 4) switch
                {
                    0 => bytes[..random.Next(bytes.Length)],
                    1 => Bytes(bytes, random, 1 + random.Next(4)),
                    2 when !text => Words(bytes, random, 1 + random.Next(2), 1),
                    _ when text || name.EndsWith(".ply", StringComparison.Ordinal) => Numbers(bytes, random, 1 + random.Next(2)),
                    _ => Words(bytes, random, 1, 1)
                });
            }
        }
        Made();
    }

    // Small files that ask for a lot, each in a way that chance does not find.
    private static void Made()
    {
        const int many = 20_000_000;
        // A list without data in the file is zeros, as many as its count says.
        void Empty(string what, int accessor, int count)
        {
            var make = VertexAnimationTests.Leg(Vector3.UnitZ);
            make.Accessors[accessor]!.AsObject().Remove("bufferView");
            make.Accessors[accessor]!["count"] = count;
            Read(what, make.Glb());
        }
        var corners = VertexAnimationTests.Leg(Vector3.UnitZ).Meshes[0]!["primitives"]![0]!["indices"]!.GetValue<int>();
        Empty("60,000,000 corners without data", corners, 3 * many);
        Empty("5,999,997 corners without data", corners, 5_999_997);
        var flat = VertexAnimationTests.Plate(normals: false);
        var index = flat.Meshes[0]!["primitives"]![0]!["indices"]!.GetValue<int>();
        flat.Accessors[index]!.AsObject().Remove("bufferView");
        flat.Accessors[index]!["count"] = 45_000_000;
        Read("45,000,000 corners without data or normals", flat.Glb());

        // Every number of a vertex is there without data, and the joints a hundred times.
        foreach (var (vertices, sets) in new[] { (many, 1), (200_000, 100), (1_000_000, 100) })
        {
            var make = VertexAnimationTests.Leg(Vector3.UnitZ);
            var attributes = make.Meshes[0]!["primitives"]![0]!["attributes"]!.AsObject();
            foreach (var (name, _) in attributes.ToArray())
            {
                var accessor = make.Accessors[attributes[name]!.GetValue<int>()]!.AsObject();
                accessor.Remove("bufferView");
                accessor["count"] = vertices;
            }
            for (var set = 1; set < sets; set++)
                foreach (var name in new[] { "JOINTS_", "WEIGHTS_" }) attributes[name + set] = attributes[name + 0]!.GetValue<int>();
            Read($"{vertices} vertices without data, {sets} times 4 joints", make.Glb());
        }

        // Lists that are shorter than the positions, one after the other.
        foreach (var name in new[] { "NORMAL", "TEXCOORD_0", "COLOR_0", "JOINTS_0", "WEIGHTS_0" })
            foreach (var count in new[] { 0, 1, 3 })
            {
                var make = VertexAnimationTests.Leg(Vector3.UnitZ);
                make.Accessors[make.Meshes[0]!["primitives"]![0]!["attributes"]![name]!.GetValue<int>()]!["count"] = count;
                Read($"{name} with {count} items", make.Glb(), refused: true);
            }
        var binds = VertexAnimationTests.Leg(Vector3.UnitZ);
        binds.Accessors[binds.Root["skins"]![0]!["inverseBindMatrices"]!.GetValue<int>()]!["count"] = 1;
        Read("one matrix for two joints", binds.Glb(), refused: true);

        // 400 bones, each below the one before: their places are needed in each of 1,000 frames.
        var chain = VertexAnimationTests.Leg(Vector3.UnitZ);
        for (var bone = 0; bone < 400; bone++)
        {
            chain.Nodes[^1]!["children"] = new JsonArray(chain.Nodes.Count);
            chain.Root["skins"]![0]!["joints"]!.AsArray().Add(chain.Nodes.Count);
            chain.Nodes.Add(new JsonObject { ["translation"] = new JsonArray(0, .01, 0) });
        }
        chain.Root["skins"]![0]!.AsObject().Remove("inverseBindMatrices");
        var times = chain.Root["animations"]![0]!["samplers"]![0]!.AsObject();
        times["input"] = chain.Floats("SCALAR", 1, 0, 1000 / 30f);
        Read("400 bones in a chain for 1,000 frames", chain.Glb(), whole: true);

        // A model as large as numbers go.
        foreach (var size in new[] { 1e20f, 1e30f, float.MaxValue })
        {
            var make = VertexAnimationTests.Plate();
            make.Nodes[0]!["scale"] = new JsonArray(size, size, size);
            Read($"a scale of {size}", make.Glb());
            var end = VertexAnimationTests.Plate();
            end.Root["animations"]![0]!["samplers"]![0]!["input"] = end.Floats("SCALAR", 1, -size, size);
            Read($"a clip of {size} s", end.Glb());
            var key = VertexAnimationTests.Plate(values: [0, 0, 0, size, size, -size]);
            Read($"a move of {size} m", key.Glb());
            var short_ = VertexAnimationTests.Plate();
            short_.Root["animations"]![0]!["samplers"]![0]!["input"] = short_.Floats("SCALAR", 1, 0, 1 / size);
            Read($"a clip of 1 / {size} s", short_.Glb());
        }
    }

    // ---- reading ----

    private static void Read(string name, byte[] bytes, bool whole = false, bool refused = false)
    {
        var file = name.Split(' ')[0] is var first && first.Contains('.') ? first : "made.glb";
        Try("points of " + name, whole, refused, () =>
        {
            var result = PointFileImport.Import(file, bytes, file == "values.ply" ? PointFileTests.ValueSettings : PointFileSettings.Usual(file));
            return BakeFile.Read(result.Bytes).Values.All(float.IsFinite);
        });
        if (!file.EndsWith(".glb", StringComparison.Ordinal) || file == "Scene.glb" && whole) return; // Scene.glb has no clip
        Try("frames of " + name, whole, refused, () =>
        {
            var model = GltfAnimatedModel.Read(GltfFile.Read(bytes));
            foreach (var clip in model.Clips.Take(2))
            {
                var frames = VertexAnimationSampler.Sample(model, clip);
                if (!new[] { frames.Vertices, frames.Pivots, frames.Poses, frames.Positions, frames.Normals }.All(values => values.All(float.IsFinite)) || !float.IsFinite(frames.FrameRate)) return false;
                VertexAnimationFile.Read(VertexAnimationFile.Make(frames, Hash, _library), _library).Dispose();
            }
            return true;
        });
    }

    private static void Try(string name, bool whole, bool refused, Func<bool> read)
    {
        _now = name;
        Volatile.Write(ref _since, Stopwatch.GetTimestamp());
        var (start, before) = (Stopwatch.GetTimestamp(), GC.GetAllocatedBytesForCurrentThread());
        void Fault(string what) { lock (Faults) Faults.Add($"{name}: {what}"); }
        try
        {
            if (!read()) Fault("numbers that are not finite");
            if (refused) Fault("it was read, and it should be refused");
            _read++;
        }
        catch (InvalidDataException exception)
        {
            if (whole) Fault("refused: " + exception.Message);
            if (exception.Message.Length is < 10 or > 1000) Fault("a message that says nothing: " + exception.Message);
            _refused++;
        }
        catch (Exception exception) { Fault($"{exception.GetType().Name} {exception.Message} {exception.StackTrace?.Split('\n').FirstOrDefault(line => line.Contains("LiberaFx", StringComparison.Ordinal))?.Trim()}"); }
        var (seconds, memory) = (Stopwatch.GetElapsedTime(start), GC.GetAllocatedBytesForCurrentThread() - before);
        if (seconds > MostTime) Fault($"{seconds.TotalSeconds:0.0} s");
        if (memory > MostMemory) Fault($"{memory >> 20} MB");
        (_most, _longest) = (Math.Max(_most, memory), Math.Max(_longest, seconds.TotalSeconds));
    }

    // ---- breaking ----

    private static readonly uint[] Hard =
    [
        0, 1, 2, 3, 0x7F, 0xFF, 0x100, 0xFFFF, 0x10000, 0xFFFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFE, 0xFFFFFFFF, // as numbers: also NaN
        0x7F800000, 0xFF800000, 0x7FC00000, 0x7F7FFFFF, 0xFF7FFFFF, 0x00000001, 0x7149F2CA, 0xF149F2CA // endless, no number, the largest, the smallest, 1e30
    ];
    private static readonly string[] HardText = ["0", "-1", "1", "2", "255", "65536", "2147483647", "2147483648", "4294967295", "99999999999999999999", "nan", "inf", "-inf", "1e30", "-1e308", "1e999", "1e-320", ".5", "x"];

    private static byte[] Bytes(byte[] bytes, Random random, int changes)
    {
        bytes = (byte[])bytes.Clone();
        for (; changes > 0; changes--) bytes[random.Next(bytes.Length)] = (byte)random.Next(256);
        return bytes;
    }

    // Two or four bytes become a value that is hard to read right.
    private static byte[] Words(byte[] bytes, Random random, int changes, int step = 4)
    {
        bytes = (byte[])bytes.Clone();
        for (; changes > 0; changes--)
        {
            var at = random.Next((bytes.Length - 4) / step) * step;
            var value = Hard[random.Next(Hard.Length)];
            if (random.Next(4) == 0) BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(at), (ushort)value);
            else if (random.Next(4) == 0) BinaryPrimitives.WriteUInt32BigEndian(bytes.AsSpan(at), value);
            else BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(at), value);
        }
        return bytes;
    }

    [GeneratedRegex(@"(?<![\w.])-?\d+(\.\d+)?")]
    private static partial Regex Number();

    // A number of a text, or of the text at the head of a binary file, becomes another one.
    private static byte[] Numbers(byte[] bytes, Random random, int changes)
    {
        var text = Encoding.Latin1.GetString(bytes);
        var head = text.StartsWith("ply", StringComparison.Ordinal) && !text.Contains("format ascii", StringComparison.Ordinal) ? text.IndexOf("end_header", StringComparison.Ordinal) : text.Length;
        for (; changes > 0; changes--)
        {
            var found = Number().Matches(text[..Math.Min(head, text.Length)]);
            var one = found[random.Next(found.Count)];
            text = text[..one.Index] + HardText[random.Next(HardText.Length)] + text[(one.Index + one.Length)..];
        }
        return Encoding.Latin1.GetBytes(text);
    }

    // The JSON of a glTF: a number changes or takes the place of another one, a value goes or comes twice.
    private static JsonNode Values(JsonNode json, Random random, int changes)
    {
        for (; changes > 0; changes--)
        {
            var all = new List<JsonNode>();
            void Gather(JsonNode? node)
            {
                if (node is null) return;
                if (node.Parent is not null) all.Add(node);
                if (node is JsonObject item) foreach (var (_, value) in item) Gather(value);
                if (node is JsonArray list) foreach (var value in list) Gather(value);
            }
            Gather(json);
            var numbers = all.Where(node => node.GetValueKind() == System.Text.Json.JsonValueKind.Number).ToArray();
            var number = numbers[random.Next(numbers.Length)];
            var any = all[random.Next(all.Count)];
            switch (random.Next(6))
            {
                case 0: number.ReplaceWith(numbers[random.Next(numbers.Length)].DeepClone()); break;
                case 1: Take(any); break;
                case 2 when any.Parent is JsonArray list: list.Add(any.DeepClone()); break;
                case 3: any.ReplaceWith(all[random.Next(all.Count)].DeepClone()); break;
                default:
                    var value = number.GetValue<double>();
                    double[] hard = [0, 1, -1, value + 1, value - 1, value * 2, value * 1000, .5, 255, 65535, 1 << 24, 64 << 20, int.MaxValue, 1L << 31, uint.MaxValue, 1e30, -1e30, 1e300, float.MaxValue];
                    number.ReplaceWith(hard[random.Next(hard.Length)]);
                    break;
            }
        }
        return json;

        static void Take(JsonNode node)
        {
            if (node.Parent is JsonArray list) list.RemoveAt(node.GetElementIndex());
            else node.Parent!.AsObject().Remove(node.GetPropertyName());
        }
    }

    private static (JsonNode Json, byte[] Data) Parts(byte[] glb)
    {
        var length = BinaryPrimitives.ReadInt32LittleEndian(glb.AsSpan(12));
        return (JsonNode.Parse(glb.AsSpan(20, length))!, glb[(28 + length)..]);
    }

    /// <param name="keep">The buffer keeps the length that the file says; else it says what is there.</param>
    private static byte[] Glb(JsonNode json, byte[] data, bool keep)
    {
        if (!keep) json["buffers"]![0]!["byteLength"] = data.Length;
        var text = Encoding.UTF8.GetBytes(json.ToJsonString());
        var bytes = new byte[28 + text.Length + data.Length];
        foreach (var (at, value) in new[] { (0, 0x46546C67), (4, 2), (8, bytes.Length), (12, text.Length), (16, 0x4E4F534A), (20 + text.Length, data.Length), (24 + text.Length, 0x004E4942) })
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(at), value);
        text.CopyTo(bytes, 20);
        data.CopyTo(bytes, 28 + text.Length);
        return bytes;
    }
}
