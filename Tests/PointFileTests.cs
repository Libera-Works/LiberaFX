using System.Buffers.Binary;
using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Tests;

// #115 Points from files (docs/design/point-files.md): the readers of OBJ and PLY against files written here, the same files cut and
// damaged, the axes of a figure whose sides all differ, the card in the editor, and particles of the native library on the points.
internal static partial class PointFileTests
{
    public static void Run(string? pictures = null)
    {
        // Every part runs, so that one run shows all that is wrong.
        var faults = new List<Exception>();
        foreach (var part in (Action[])[Obj, Ply, Faces, Values, Gltf, FbxFiles, Limits, Damaged, Axes, Clouds, Spread, Fill, () => Wait(Card()), () => Wait(Tool()), () => Wait(ChooseValues()), () => Wait(SideFiles()), () => Wait(Background()), () => Wait(Import()), () => Wait(FbxStart()), Picture, Viewer, Library, Native])
            try { part(); }
            catch (Exception exception) { faults.Add(exception); }
        if (faults.Count > 0) throw new AggregateException(faults);
        if (pictures is not null) Capture(pictures);
        Console.WriteLine("Point files: OBJ, PLY, glTF and FBX, damaged files, axes, clouds, spread points, filled models, the card, MCP, the import dialog, the viewer, libraries and native particles passed.");
    }

    // ---- readers ----

    private static void Obj()
    {
        // Two triangles and a quad: a shared vertex with two normals gives two points, a face counts from the end, a line goes on.
        var data = ObjFile.Read("""
            # a comment
            mtllib ignored.mtl
            v 0 0 0
            v 1 0 0 0.5
            v 1 1 0
            v 0 1 0
            vt 0 0
            vt 1 0.25 0
            vn 0 0 1
            vn 0 0 -1
            f 1/1/1 2/2/1 3//1 4
            f 1//2 -1//2 \
              3//2 # the back
            """u8);
        Require(data is { Format: "OBJ", Count: 7, Colors: null, Lines.Length: 0 } && data.Triangles.SequenceEqual([0, 1, 2, 0, 2, 3, 4, 5, 6]), "The quad is two triangles, and each vertex with another normal is another point.");
        Require(data.Vertices!.SequenceEqual([0, 1, 2, 3, 0, 3, 2]) && data.Normals![2] == 1 && data.Normals[4 * 3 + 2] == -1 && data.Normals.Skip(9).Take(3).All(value => value == 0), "Normals follow their corner; one without a normal has zero.");
        Require(data.Uvs![0] == 0 && data.Uvs[1] == 1 && data.Uvs[2] == 1 && data.Uvs[3] == .75f, "V counts from the top.");

        var cloud = ObjFile.Read("\uFEFFv 1 2 3 1 0 0.5\r\nv 4 5 6\r\nvn 0 1 0\r\nvn 1 0 0\r\n"u8);
        Require(cloud.Positions.SequenceEqual([1d, 2, 3, 4, 5, 6]) && cloud.Triangles.Length == 0 && cloud.Normals!.SequenceEqual([0f, 1, 0, 1, 0, 0]) &&
            cloud.Colors![0] == 1 && Near(cloud.Colors[2], .21404) && cloud.Colors.Skip(4).SequenceEqual([1f, 1, 1, 1]), "A cloud with a colour on one point; colours become linear.");
        var line = ObjFile.Read("v 0 0 0\nv 1 0 0\nv 2 0 0\nl 1 2 3\n"u8);
        Require(line.Lines.SequenceEqual([0, 1, 1, 2]) && line.Count == 3, "A line of three points is two lines.");
        Require(ObjFile.Read("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\nl 1 2\nsurf 0 1\n"u8).Unread.SequenceEqual(["l", "surf"]), "What a model with faces has besides is named.");

        foreach (var (text, message) in new[]
        {
            ("", "no vertices"), ("v 1 2\n", "line 1: a vertex needs three numbers"), ("v 1 2 x\n", "'x' is not a number"), ("v 1 2 nan\n", "'nan' is not a number"),
            ("v 0 0 0\n\nf 1 1\n", "line 3: a face needs three corners"), ("v 0 0 0\nf 1 2 3\n", "vertex that is not defined yet"), ("v 0 0 0\nf 0 1 1\n", "'0' is none"),
            ("v 0 0 0\nf 1 1 -2\n", "not defined yet"), ("v 0 0 0\nf 1/1 1 1\n", "texture vertex that is not defined yet"), ("v 0 0 0\nf 1//1 1 1\n", "normal that is not defined yet"),
            ("v 0 0 0\nf 99999999999 1 1\n", "is none"), ("v 0 0 0\nl 1\n", "a line needs two points"), ("vn 1 2\n", "a normal needs three numbers")
        }) Expect(() => ObjFile.Read(Encoding.UTF8.GetBytes(text)), message);
    }

    private const string PlyHeader = "comment by hand\nelement vertex 4\nproperty float x\nproperty double y\nproperty float z\nproperty float nx\nproperty float ny\nproperty float nz\n" +
        "property uchar red\nproperty uchar green\nproperty uchar blue\nproperty uchar alpha\nproperty float s\nproperty float t\nproperty short intensity\n" +
        "element material 1\nproperty list uchar int names\nelement face 2\nproperty uchar flag\nproperty list uchar int vertex_indices\nend_header\n";

    private static byte[] PlyText() => Encoding.ASCII.GetBytes("ply\nformat ascii 1.0\n" + PlyHeader +
        "0 0 0 0 0 1 255 0 128 255 0 0 -7\n1 0 0 0 0 1 255 0 128 0 1 0 300\n1 1 0 0 0 1 0 0 0 255 1 1 1\n0 1 0 0 0 1 255 255 255 255 0 1 2\n2 5 6\n1 4 0 1 2 3\n0 3 0 1 2\n");

    internal static byte[] PlyBinary(bool little)
    {
        using var stream = new MemoryStream();
        stream.Write(Encoding.ASCII.GetBytes($"ply\r\nformat binary_{(little ? "little" : "big")}_endian 1.0\r\n" + PlyHeader.Replace("\n", "\r\n")));
        void Put(byte[] value) { if (!little) Array.Reverse(value); stream.Write(value); }
        void F(float value) { var bytes = new byte[4]; BinaryPrimitives.WriteSingleLittleEndian(bytes, value); Put(bytes); }
        void I(int value) { var bytes = new byte[4]; BinaryPrimitives.WriteInt32LittleEndian(bytes, value); Put(bytes); }
        void Vertex(float x, double y, byte[] color, float s, float t, short intensity)
        {
            F(x);
            var place = new byte[8]; BinaryPrimitives.WriteDoubleLittleEndian(place, y); Put(place);
            F(0); F(0); F(0); F(1);
            stream.Write(color);
            F(s); F(t);
            var number = new byte[2]; BinaryPrimitives.WriteInt16LittleEndian(number, intensity); Put(number);
        }
        Vertex(0, 0, [255, 0, 128, 255], 0, 0, -7);
        Vertex(1, 0, [255, 0, 128, 0], 1, 0, 300);
        Vertex(1, 1, [0, 0, 0, 255], 1, 1, 1);
        Vertex(0, 1, [255, 255, 255, 255], 0, 1, 2);
        stream.WriteByte(2); I(5); I(6);
        stream.WriteByte(1); stream.WriteByte(4); I(0); I(1); I(2); I(3);
        stream.WriteByte(0); stream.WriteByte(3); I(0); I(1); I(2);
        return stream.ToArray();
    }

    private static void Ply()
    {
        foreach (var (name, bytes) in new[] { ("text", PlyText()), ("little endian", PlyBinary(true)), ("big endian", PlyBinary(false)) })
        {
            var data = PlyFile.Read(bytes);
            Require(data.Positions.SequenceEqual([0d, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0]) && data.Triangles.SequenceEqual([0, 1, 2, 0, 2, 3, 0, 1, 2]) && data.Normals![2] == 1, name + ": places and faces.");
            Require(data.Colors![0] == 1 && data.Colors[1] == 0 && Near(data.Colors[2], .21586) && data.Colors[3] == 1 && data.Colors[7] == 0, name + ": colours are linear, alpha as it is.");
            Require(data.Uvs!.SequenceEqual([0f, 1, 1, 1, 1, 0, 0, 0]) && data.Unread.SequenceEqual(["material", "face flag"]) && data.Values is [{ Name: "intensity", Width: 1, Numbers: null }], name + ": UV, and the values nobody reads: " + string.Join(", ", data.Unread));
        }
        var linear = PlyFile.Read("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\nproperty float z\nproperty float red\nproperty float green\nproperty float blue\nend_header\n1 2 3 .5 2 0"u8);
        Require(linear.Colors!.SequenceEqual([.5f, 2, 0, 1]), "Colours with a decimal point are linear already, also above one.");
        var edges = PlyFile.Read("ply\nformat ascii 1.0\nelement vertex 2\nproperty int x\nproperty int y\nproperty int z\nelement edge 1\nproperty int vertex1\nproperty int vertex2\nend_header\n0 0 0 1 0 0 1 0\n"u8);
        Require(edges.Lines.SequenceEqual([1, 0]), "Edges are lines when there are no faces.");
    }

    private static void Limits()
    {
        // A small file that announces a lot: refused before anybody makes room for it.
        const string vertex = "ply\nformat binary_little_endian 1.0\nelement vertex {0}\nproperty float x\nproperty float y\nproperty float z\n";
        byte[] Make(string header, params byte[] body) => [.. Encoding.ASCII.GetBytes(header), .. body];
        var cases = new (byte[] Bytes, string Message)[]
        {
            (Make(string.Format(vertex, 2_000_000_000) + "end_header\n", new byte[24]), "the file ends before that"),
            (Make(string.Format(vertex, long.MaxValue) + "end_header\n", new byte[24]), "the file ends before that"),
            (Make(string.Format(vertex, "99999999999999999999") + "end_header\n"), "an element needs a name and a count"),
            (Make(string.Format(vertex, -1) + "end_header\n"), "an element needs a name and a count"),
            (Make(string.Format(vertex, 1) + "element face 1\nproperty list uint int vertex_indices\nend_header\n", [.. new byte[12], 255, 255, 255, 255]), "4294967295 values"),
            (Make(string.Format(vertex, 1) + "element face 1\nproperty list char int vertex_indices\nend_header\n", [.. new byte[12], 255, 0, 0, 0, 0]), "-1 values"),
            (Make(string.Format(vertex, 1) + "element face 1\nproperty list uchar int vertex_indices\nend_header\n", [.. new byte[12], 3, 0, 0, 0, 0, 0, 0, 0, 0, 9, 0, 0, 0]), "names point 9, and the file has 1"),
            (Make(string.Format(vertex, 1) + "element face 1\nproperty list float int vertex_indices\nend_header\n"), "the length of a list is a whole number"),
            (Make(string.Format(vertex, 1) + "element tristrips 1\nproperty list int int vertex_indices\nend_header\n", new byte[16]), "triangle strips"),
            (Make("ply\nformat ascii 1.0\nelement vertex 5000000000\nend_header\n"), "no x, y and z"),
            (Make("ply\nformat ascii 1.0\nelement other 5000000000\nend_header\n"), "no points"),
            (Make(string.Format(vertex, 1)), "has no end"), (Make("ply\n" + new string('x', 100_000)), "has no end"), (Make("plyx"), "does not begin with 'ply'"),
            (Make("ply\nformat ascii 1.0\nelement vertex 1\nproperty text x\nend_header\n"), "'text' is not a type"), (Make("ply\nend_header\n"), "the format is missing"),
            (Make("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\nproperty float z\nend_header\n1 2 pi"), "'pi' is not a number"),
            (Make("ply\nformat ascii 1.0\n" + string.Concat(Enumerable.Repeat("element a 1\n", 65)) + "end_header\n"), "more than 64 elements")
        };
        foreach (var (bytes, message) in cases)
        {
            var before = GC.GetAllocatedBytesForCurrentThread();
            Expect(() => PlyFile.Read(bytes), message);
            Require(GC.GetAllocatedBytesForCurrentThread() - before < 4 << 20, $"'{message}' takes no memory for what the header announces.");
        }
        Expect(() => PointFiles.Read("model.abc", []), "'.abc' files are not read");
        // A file beyond the limit is refused by its length alone. It holds no data on the disk.
        var folder = Folder();
        try
        {
            var path = Path.Combine(folder, "huge.ply");
            using (var file = File.Create(path)) file.SetLength(PointFiles.MaxBytes + 1);
            Expect(() => PointFiles.Load(path), "At most 256 MB");
        }
        finally { Directory.Delete(folder, true); }
    }

    private static void Damaged()
    {
        var files = new (string Name, byte[] Bytes)[]
        {
            ("a.obj", "v 0 0 0 1 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 .5\nvn 0 0 1\nf 1/1/1 2/2/1 3//1 \\\n 4\nf -1 -2 -3\nl 1 2 3\n"u8.ToArray()), ("hollow.obj", Encoding.ASCII.GetBytes(FaceObj(Ring))), ("values.ply", ValuesPly()), ("a.glb", Scene().Glb()), ("a.fbx", RichFbx(false, false)), ("b.fbx", RichFbx(true, true)),
            ("a.ply", PlyText()), ("b.ply", PlyBinary(true)), ("c.ply", PlyBinary(false))
        };
        var watch = Stopwatch.StartNew();
        var (read, refused) = (0, 0);
        var before = GC.GetTotalAllocatedBytes();
        void Try(string name, byte[] bytes)
        {
            try
            {
                var result = PointFileImport.Import(name, bytes, name == "values.ply" ? ValueSettings : PointFileSettings.Usual(name));
                Require(BakeFile.Read(result.Bytes).Values.All(float.IsFinite), "A file that is read gives finite points.");
                read++;
            }
            catch (InvalidDataException exception) when (exception.Message.Length > 10) { refused++; }
        }
        foreach (var (name, bytes) in files)
        {
            for (var length = 0; length <= bytes.Length; length++) Try(name, bytes[..length]);
            foreach (var value in (byte[])[0, 1, 10, 32, 45, 46, 47, 48, 57, 92, 101, 127, 128, 254, 255])
                for (var at = 0; at < bytes.Length; at++)
                {
                    if (bytes[at] == value) continue;
                    var damaged = (byte[])bytes.Clone();
                    damaged[at] = value;
                    Try(name, damaged);
                }
        }
        var average = (GC.GetTotalAllocatedBytes() - before) / (read + refused);
        Require(read > 1000 && refused > 1000 && average < 1 << 20 && watch.Elapsed < TimeSpan.FromMinutes(2), $"{read} read, {refused} refused, {average} bytes each, {watch.Elapsed}.");
        Console.WriteLine($"Point files: {read + refused} cut or damaged files ({read} still read, {refused} refused with a message), {average} bytes each, {watch.Elapsed.TotalSeconds:0.0} s.");
    }

    // ---- axes ----

    // A letter F of three boxes with a nose to the front: no side looks like another one, so a mirrored or turned figure cannot pass.
    // Right, up and front in metres, as an effect sees it.
    private static readonly (double[] Low, double[] High)[] Figure =
        [([0, 0, 0], [.2, 2, .2]), ([.2, 1.7, 0], [1, 2, .2]), ([.2, .9, 0], [.7, 1.2, .2]), ([0, 1.8, .2], [.1, 1.9, .6])];

    // The figure in the axes of a tool: which axis of the file is right, up and front, and how long a metre is.
    private static string FigureObj(int[] axes, double unitsPerMetre, bool leftHanded)
    {
        var text = new StringBuilder();
        string Row(string key, double[] value, double scale)
        {
            var file = new double[3];
            for (var lane = 0; lane < 3; lane++) file[Math.Abs(axes[lane]) - 1] = value[lane] * Math.Sign(axes[lane]) * scale;
            return string.Create(CultureInfo.InvariantCulture, $"{key} {file[0]:R} {file[1]:R} {file[2]:R}\n");
        }
        var points = 0;
        var normals = 0;
        foreach (var (low, high) in Figure)
            for (var axis = 0; axis < 3; axis++)
                foreach (var side in (int[])[-1, 1])
                {
                    var normal = new double[3];
                    normal[axis] = side;
                    text.Append(Row("vn", normal, 1));
                    normals++;
                    foreach (var (u, v) in ((int, int)[])[(0, 0), (1, 0), (1, 1), (0, 1)])
                    {
                        var corner = new double[3];
                        corner[axis] = side < 0 ? low[axis] : high[axis];
                        corner[(axis + 1) % 3] = u == 0 ? low[(axis + 1) % 3] : high[(axis + 1) % 3];
                        corner[(axis + 2) % 3] = v == 0 ? low[(axis + 2) % 3] : high[(axis + 2) % 3];
                        text.Append(Row("v", corner, unitsPerMetre));
                    }
                    // In effect space (b - a) x (c - a) of this order looks along +axis. A right-handed file is a mirrored space.
                    var outside = side > 0 == leftHanded;
                    text.Append(outside ? $"f {points + 1}//{normals} {points + 2}//{normals} {points + 3}//{normals} {points + 4}//{normals}\n"
                        : $"f {points + 4}//{normals} {points + 3}//{normals} {points + 2}//{normals} {points + 1}//{normals}\n");
                    points += 4;
                }
        return text.ToString();
    }

    private static void Axes()
    {
        Require(PointFileSettings.Usual("a.obj").Axes().SequenceEqual([-1, 2, 3]) && PointFileSettings.Usual("a.PLY").Axes().SequenceEqual([-1, 3, -2]), "The usual axes mirror a right-handed file once.");
        Expect(() => new PointFileSettings(2, -2).Axes(), "two different axes");
        Expect(() => PointFileSettings.Axis("up"), "is no axis");
        var tried = 0;
        foreach (var up in (int[])[1, -1, 2, -2, 3, -3])
            foreach (var front in (int[])[1, -1, 2, -2, 3, -3])
                foreach (var mirror in (bool[])[false, true])
                {
                    if (Math.Abs(up) == Math.Abs(front)) continue;
                    Require(PointFileSettings.Axis(PointFileSettings.AxisName(up)) == up, "An axis keeps its name.");
                    // The right side by the rule of the hand, not by the code under test: front x up in a right-handed space.
                    double[] f = Direction(front), u = Direction(up);
                    double[] side = [f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0]];
                    var right = Array.FindIndex(side, value => value != 0);
                    right = (right + 1) * Math.Sign(side[right]) * (mirror ? -1 : 1);
                    var result = PointFileImport.Import("f.obj", Encoding.ASCII.GetBytes(FigureObj([right, up, front], 100, mirror)), new(up, front, .01, mirror));
                    var data = BakeFile.Read(result.Bytes);
                    Check(data, $"up {up}, front {front}, mirror {mirror}");
                    Require(Near(result.Size[0], 1) && Near(result.Size[1], 2) && Near(result.Size[2], .6), "The size is right, up and front in metres.");
                    tried++;
                }
        Require(tried == 48, "Every way a file can stand was tried.");

        // Without normals in the file they come from the faces and look outside too.
        var bare = string.Join('\n', FigureObj([-1, 2, 3], 1, false).Split('\n').Where(line => !line.StartsWith("vn")).Select(line => line.StartsWith('f')
            ? string.Join(' ', line.Split(' ').Select(corner => corner.Split('/')[0])) : line));
        Check(BakeFile.Read(PointFileImport.Import("f.obj", Encoding.ASCII.GetBytes(bare), PointFileSettings.Usual("f.obj")).Bytes), "normals from the faces");

        static double[] Direction(int axis) { var value = new double[3]; value[Math.Abs(axis) - 1] = Math.Sign(axis); return value; }
        static void Check(BakeFile.Data data, string what)
        {
            float[] Row(uint point) => data.Values.AsSpan((int)point * 12, 12).ToArray();
            var corners = Enumerable.Range(0, data.Values.Length / 12).Select(point => Row((uint)point)).ToArray();
            Require(corners.Length == 96 && data.Indices.Length == 144, what + ": the figure has all its corners.");
            var index = 0;
            foreach (var (low, high) in Figure)
            {
                var box = corners.Skip(index * 24).Take(24).ToArray();
                for (var lane = 0; lane < 3; lane++)
                    Require(Near(box.Min(row => row[lane]), low[lane]) && Near(box.Max(row => row[lane]), high[lane]), $"{what}: box {index} stands at its place.");
                var middle = Enumerable.Range(0, 3).Select(lane => (low[lane] + high[lane]) / 2).ToArray();
                for (var i = index * 36; i < (index + 1) * 36; i += 3)
                {
                    var (a, b, c) = (Row(data.Indices[i]), Row(data.Indices[i + 1]), Row(data.Indices[i + 2]));
                    double[] e = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], g = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
                    double[] n = [e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0]];
                    double Dot(Func<int, double> other) => n[0] * other(0) + n[1] * other(1) + n[2] * other(2);
                    Require(Dot(lane => (a[lane] + b[lane] + c[lane]) / 3 - middle[lane]) > 0 && Dot(lane => a[3 + lane]) > 0, $"{what}: faces and normals look outside.");
                }
                index++;
            }
        }
    }

    // ---- clouds ----

    private static byte[] Cloud(int count, Func<int, (double X, double Y, double Z)> place)
    {
        using var stream = new MemoryStream();
        stream.Write(Encoding.ASCII.GetBytes($"ply\nformat binary_little_endian 1.0\nelement vertex {count}\nproperty double x\nproperty double y\nproperty double z\nend_header\n"));
        var row = new byte[24];
        for (var i = 0; i < count; i++)
        {
            var (x, y, z) = place(i);
            BinaryPrimitives.WriteDoubleLittleEndian(row, x);
            BinaryPrimitives.WriteDoubleLittleEndian(row.AsSpan(8), y);
            BinaryPrimitives.WriteDoubleLittleEndian(row.AsSpan(16), z);
            stream.Write(row);
        }
        return stream.ToArray();
    }

    private static void Clouds()
    {
        // 250,000 points on a line of the file, thinned: one out of each run, always the same ones, evenly spread.
        var bytes = Cloud(250_000, i => (0, 0, i * .001));
        var settings = PointFileSettings.Usual("c.ply") with { MostPoints = 1000 };
        var thin = PointFileImport.Import("c.ply", bytes, settings);
        Require(thin is { Points: 1000, InFile: 250_000, Dropped: 0, Ability: ShapeAbility.Points } && thin.Bytes.AsSpan().SequenceEqual(PointFileImport.Import("c.ply", bytes, settings).Bytes), "The same points each time.");
        var heights = BakeFile.Read(thin.Bytes).Values.Chunk(12).Select(row => row[1]).ToArray();
        Require(heights.Select((height, i) => height >= i * .25 - 1e-3 && height < (i + 1) * .25 + 1e-3).All(ok => ok) && heights.Zip(heights.Skip(1)).All(pair => pair.First < pair.Second), "Each run of the file gives one point.");
        Require(BakeFile.Read(thin.Bytes).Values.Chunk(12).All(row => row[3] == 0 && row[4] == 1 && row[5] == 0 && row[6] == 1 && row[9] == 1), "Points without a normal look up and are white.");
        Require(PointFileImport.Import("c.ply", bytes, settings with { MostPoints = PointFiles.MaxPoints }).Points == 250_000, "A cloud below the limit keeps every point.");

        // A scan 600 km from its zero, a millimetre between two points, and one beam that came back from nowhere.
        var scan = Cloud(5, i => i == 2 ? (double.NaN, 0, 0) : (600_000 + i * .001, 5_300_000, 400 + i));
        var far = PointFileImport.Import("s.ply", scan, PointFileSettings.Usual("s.ply") with { Origin = PointFileOrigin.Bottom });
        var rows = BakeFile.Read(far.Bytes).Values.Chunk(12).ToArray();
        Require(far is { Points: 4, Dropped: 1 } && Near(rows[0][0], .002, 1e-6) && Near(rows[1][0], .001, 1e-6) && rows[0][1] == 0 && Near(rows[3][1], 4), "The origin is taken off before anything is rounded.");
        Expect(() => PointFileImport.Import("s.ply", scan, PointFileSettings.Usual("s.ply") with { MetresPerUnit = 1000 }), "10,000 km");
        Expect(() => PointFileImport.Import("s.ply", Cloud(1, _ => (double.NaN, 0, 0)), PointFileSettings.Usual("s.ply")), "No point of the file");
        Expect(() => PointFileImport.Import("s.ply", scan, PointFileSettings.Usual("s.ply") with { MostPoints = 0 }), "Most points");
        Expect(() => PointFileImport.Import("s.ply", scan, PointFileSettings.Usual("s.ply") with { MetresPerUnit = 0 }), "above 0");
    }

    private static string Folder()
    {
        var folder = Path.Combine(Path.GetTempPath(), "liberafx-point-files-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        return folder;
    }

    private static bool Near(double a, double b, double tolerance = 1e-4) => Math.Abs(a - b) <= tolerance;
    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }

    private static void Expect(Action action, string message)
    {
        try { action(); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException)
        {
            Require(exception.Message.Contains(message, StringComparison.Ordinal), $"Expected '{message}', got '{exception.Message}'.");
            return;
        }
        throw new InvalidOperationException($"Expected an error with '{message}'.");
    }
}
