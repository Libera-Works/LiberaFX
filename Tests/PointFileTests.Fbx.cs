using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #115 stage 5: the points of an FBX. No tool that writes FBX is at hand, so the files are built here, record by record.
internal static partial class PointFileTests
{
    private sealed record Row(string Name, object[] Values, params Row[] Inside);
    private static Row R(string name, params object[] values) => new(name, values);
    private static Row P(string name, params object[] values) => new("P", [name, name, "", "A", .. values]);

    /// <param name="wide">Records with 64-bit places, as from version 7.5 on.</param>
    private static byte[] Fbx(bool wide, bool packed, params Row[] rows)
    {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream);
        writer.Write("Kaydara FBX Binary  \0\x1a\0"u8);
        writer.Write(wide ? 7700 : 7400);
        void Place(long at, long value) { stream.Position = at; if (wide) writer.Write(value); else writer.Write((uint)value); stream.Position = stream.Length; }
        void List<T>(char type, T[] values, Action<BinaryWriter, T> write)
        {
            using var data = new MemoryStream();
            using (var inner = new BinaryWriter(data, Encoding.UTF8, true)) foreach (var value in values) write(inner, value);
            var bytes = data.ToArray();
            if (packed)
            {
                using var small = new MemoryStream();
                using (var zip = new ZLibStream(small, CompressionLevel.Fastest, true)) zip.Write(bytes);
                bytes = small.ToArray();
            }
            writer.Write((byte)type); writer.Write(values.Length); writer.Write(packed ? 1 : 0); writer.Write(bytes.Length); writer.Write(bytes);
        }
        void Value(object value)
        {
            switch (value)
            {
                case string text: writer.Write((byte)'S'); writer.Write(Encoding.UTF8.GetByteCount(text)); writer.Write(Encoding.UTF8.GetBytes(text)); break;
                case long number: writer.Write((byte)'L'); writer.Write(number); break;
                case int number: writer.Write((byte)'I'); writer.Write(number); break;
                case short number: writer.Write((byte)'Y'); writer.Write(number); break;
                case bool flag: writer.Write((byte)'C'); writer.Write(flag); break;
                case float number: writer.Write((byte)'F'); writer.Write(number); break;
                case double number: writer.Write((byte)'D'); writer.Write(number); break;
                case byte[] raw: writer.Write((byte)'R'); writer.Write(raw.Length); writer.Write(raw); break;
                case double[] list: List('d', list, (to, number) => to.Write(number)); break;
                case float[] list: List('f', list, (to, number) => to.Write(number)); break;
                case int[] list: List('i', list, (to, number) => to.Write(number)); break;
                default: throw new InvalidOperationException(value.GetType().Name);
            }
        }
        void Write(Row row)
        {
            var (at, size) = (stream.Length, wide ? 8 : 4);
            writer.Write(new byte[size * 3]);
            writer.Write((byte)row.Name.Length); writer.Write(Encoding.ASCII.GetBytes(row.Name));
            var start = stream.Length;
            foreach (var value in row.Values) Value(value);
            Place(at + size, row.Values.Length);
            Place(at + size * 2, stream.Length - start);
            foreach (var inside in row.Inside) Write(inside);
            if (row.Inside.Length > 0) writer.Write(new byte[size * 3 + 1]);
            Place(at, stream.Length);
        }
        foreach (var row in rows) Write(row);
        writer.Write(new byte[(wide ? 25 : 13) + 16]);
        return stream.ToArray();
    }

    private static Row Space(int up, int front, int coord, double unit) => new("GlobalSettings", [], new Row("Properties70", [],
        P("UpAxis", Math.Abs(up) - 1), P("UpAxisSign", Math.Sign(up)), P("FrontAxis", Math.Abs(front) - 1), P("FrontAxisSign", Math.Sign(front)),
        P("CoordAxis", Math.Abs(coord) - 1), P("CoordAxisSign", Math.Sign(coord)), P("UnitScaleFactor", unit)));
    private static Row Model(long id, params Row[] properties) => new("Model", [id, "part\0\u0001Model", "Mesh"], new Row("Properties70", [], properties));
    private static Row Shape(long id, params Row[] inside) => new("Geometry", [id, "\0\u0001Geometry", "Mesh"], inside);
    private static Row Wires(params (long Child, long Parent)[] wires) => new("Connections", [], [.. wires.Select(wire => R("C", "OO", wire.Child, wire.Parent))]);
    private static Row Layer(string name, string mapping, string reference, params Row[] lists) =>
        new("LayerElement" + name, [0], [R("MappingInformationType", mapping), R("ReferenceInformationType", reference), .. lists]);

    // The figure with its faces of four corners; its triangles are (a, b, c) and (a, c, d).
    private static Row FigureShape(long id, PointFileData data, Func<double, double, double, double[]> place, Func<double, double, double, double[]> turn)
    {
        double[] Moved(IReadOnlyList<double> p, int at, Func<double, double, double, double[]> how) => how(p[at * 3], p[at * 3 + 1], p[at * 3 + 2]);
        var faces = data.Triangles.Chunk(6).Select(face => (int[])[face[0], face[1], face[2], face[5]]).ToArray();
        var normals = Array.ConvertAll(data.Normals!, value => (double)value);
        return Shape(id, R("Vertices", Enumerable.Range(0, data.Count).SelectMany(point => Moved(data.Positions, point, place)).ToArray()),
            R("PolygonVertexIndex", faces.SelectMany(face => (int[])[face[0], face[1], face[2], ~face[3]]).ToArray()),
            Layer("Normal", "ByPolygonVertex", "Direct", R("Normals", faces.SelectMany(face => face).SelectMany(point => Moved(normals, point, turn)).ToArray())));
    }

    private static readonly int[] Square = [0, 1, 2, ~3];
    private static readonly double[] SquarePoints = [0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0];

    // A square with everything that a mesh can have, in a file with settings, usual values, bones and a camera.
    internal static byte[] RichFbx(bool wide, bool packed) => Fbx(wide, packed,
        new("FBXHeaderExtension", [], R("FBXHeaderVersion", 1003), R("Thumbnail", new byte[40])), Space(3, -2, 1, 2.54),
        new("Definitions", [], new Row("ObjectType", ["Model"], new Row("PropertyTemplate", ["FbxNode"], new Row("Properties70", [], P("Lcl Scaling", 1.0, 1.0, 1.0), P("RotationActive", 0))))),
        new("Objects", [],
            Shape(7, R("Vertices", SquarePoints), R("PolygonVertexIndex", Square),
                Layer("Normal", "ByVertice", "Direct", R("Normals", (float[])[0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1])),
                Layer("UV", "ByPolygonVertex", "IndexToDirect", R("UV", (double[])[0, 0, 1, .25]), R("UVIndex", (int[])[0, 1, 1, -1])), Layer("UV", "ByPolygonVertex", "Direct", R("UV", new double[8])),
                Layer("Color", "AllSame", "Direct", R("Colors", (double[])[1, .5, 0, .25]))),
            Model(1, P("Lcl Translation", 1.0, 0.0, 0.0), P("Lcl Scaling", 2.0, 2.0, 2.0)), new("NodeAttribute", [8L, "", "Camera"]), new("Geometry", [9L, "", "NurbsCurve"]), new("Deformer", [10L, "", "Skin"])),
        Wires((1, 0), (7, 1)));

    private static void FbxFiles()
    {
        // The same figure as in the other formats, below two nodes that turn, scale and move it: the same points and faces.
        var obj = Encoding.ASCII.GetBytes(FigureObj([-1, 2, 3], 1, false));
        var figure = ObjFile.Read(obj);
        var first = BakeFile.Read(PointFileImport.Import("f.obj", obj, PointFileSettings.Usual("f.obj")).Bytes);
        void Same(byte[] fbx, PointFileSettings settings, string what)
        {
            var other = BakeFile.Read(PointFileImport.Import("f.fbx", fbx, settings).Bytes);
            Require(other.Indices.SequenceEqual(first.Indices) && other.Values.Length == first.Values.Length && other.Values.Zip(first.Values).All(pair => Near(pair.First, pair.Second, 1e-5)), what + ": the same points and faces as the OBJ.");
        }
        foreach (var (wide, packed) in new[] { (false, false), (false, true), (true, false), (true, true) })
        {
            // The scene is: turned a quarter about Y (x, z become z, -x), twice as large, moved by 1, 2, 3.
            var shape = FigureShape(7, figure, (x, y, z) => [-(z - 3) / 2, (y - 2) / 2, (x - 1) / 2], (x, y, z) => [-z, y, x]);
            var fbx = Fbx(wide, packed, Space(2, 3, 1, 100), new("Objects", [], shape, Model(2, P("Lcl Scaling", 2.0, 2.0, 2.0)), Model(1, P("Lcl Translation", 1.0, 2.0, 3.0), P("Lcl Rotation", 0.0, 90.0, 0.0))), Wires((1, 0), (2, 1), (7, 2)));
            Same(fbx, FbxPoints.Settings(FbxFile.Open(fbx)), $"wide {wide}, packed {packed}");
        }
        // Every way a file can stand: what it says is right. The side of a right-handed file is up x front.
        var tried = 0;
        foreach (var up in (int[])[1, -1, 2, -2, 3, -3])
            foreach (var front in (int[])[1, -1, 2, -2, 3, -3])
                foreach (var mirror in (bool[])[false, true])
                {
                    if (Math.Abs(up) == Math.Abs(front)) continue;
                    var (u, f) = (new double[3], new double[3]);
                    (u[Math.Abs(up) - 1], f[Math.Abs(front) - 1]) = (Math.Sign(up), Math.Sign(front));
                    double[] side = [u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]];
                    var coord = (Array.FindIndex(side, value => value != 0) + 1) * (int)side.Sum() * (mirror ? -1 : 1);
                    // The right of an effect is the left of who looks at the front of a right-handed file.
                    var text = Encoding.ASCII.GetBytes(FigureObj([mirror ? coord : -coord, up, front], 100, mirror));
                    var stands = ObjFile.Read(text);
                    first = BakeFile.Read(PointFileImport.Import("f.obj", text, new(up, front, .01, mirror)).Bytes);
                    var fbx = Fbx(true, false, Space(up, front, coord, 1), new("Objects", [], FigureShape(7, stands, (x, y, z) => [x, y, z], (x, y, z) => [x, y, z]), Model(1)), Wires((1, 0), (7, 1)));
                    var settings = FbxPoints.Settings(FbxFile.Open(fbx));
                    Require(settings == new PointFileSettings(up, front, .01, mirror), $"up {up}, front {front}, mirror {mirror}: the file says {settings}.");
                    Same(fbx, settings, $"up {up}, front {front}, mirror {mirror}");
                    tried++;
                }
        Require(tried == 48, "Every way a file can stand was tried.");
        Require(FbxPoints.Settings(FbxFile.Open(Fbx(false, false, Space(2, -2, 1, 0)))) == new PointFileSettings(2, 3, .01), "Axes and a unit that cannot be are the usual ones.");

        // What the corners have, by corner, vertex, face and mesh.
        foreach (var wide in (bool[])[false, true])
        {
            var rich = FbxPoints.Read(RichFbx(wide, wide));
            Require(rich is { Format: "FBX", Count: 4, Moves: true, UnsureFaces: 0 } && rich.Triangles.SequenceEqual([0, 1, 2, 0, 2, 3]) && rich.Positions.SequenceEqual([1d, 0, 0, 3, 0, 0, 3, 2, 0, 1, 2, 0]) &&
                rich.Unread.SequenceEqual(["NurbsCurve", "more UV sets"]), "A square: " + string.Join(' ', rich.Positions) + " " + string.Join(", ", rich.Unread));
            Require(rich.Uvs!.SequenceEqual([0f, 1, 1, .75f, 1, .75f, 0, 0]) && Near(rich.Colors![1], .21404) && rich.Colors[3] == .25f && rich.Normals!.Chunk(3).All(row => row.SequenceEqual([0f, 0, 1])), "V counts from the top, and colours are linear.");
            Require(FbxPoints.Settings(FbxFile.Open(RichFbx(wide, wide))) is { Up: 3, Front: -2, Mirror: false } said && Near(said.MetresPerUnit, .0254), "Inches.");
        }
        // Two faces with a normal each share an edge: its vertices give two points. A hollow face, and an edge that is no face.
        var fold = FbxPoints.Read(Fbx(false, false, new("Objects", [], Shape(7, R("Vertices", (double[])[.. SquarePoints, .5, .2, 0]), R("PolygonVertexIndex", (int[])[0, 1, ~2, 0, ~1, 1, 2, 3, 0, ~4]),
            Layer("Normal", "ByPolygon", "Direct", R("Normals", (double[])[0, 0, 1, 1, 0, 0, 0, 1, 0]))), Model(1)), Wires((1, 0), (7, 1))));
        var area = fold.Triangles.Skip(3).Chunk(3).Sum(t => ((fold.Positions[t[1] * 3] - fold.Positions[t[0] * 3]) * (fold.Positions[t[2] * 3 + 1] - fold.Positions[t[0] * 3 + 1]) -
            (fold.Positions[t[2] * 3] - fold.Positions[t[0] * 3]) * (fold.Positions[t[1] * 3 + 1] - fold.Positions[t[0] * 3 + 1])) / 2);
        Require(fold is { Count: 8, Triangles.Length: 12, UnsureFaces: 0 } && Near(area, .9) && fold.Normals!.Skip(9).Take(3).SequenceEqual([0f, 1, 0]), $"A point for each normal; the hollow face has its own area {area}.");

        Places();
        RefusedFbx();
    }

    private static void Places()
    {
        // Where the point (x, y, z) of a mesh stands. Each expected place is worked out by hand.
        double[] Stand(double[] point, params Row[][] parts)
        {
            var models = parts.Select((part, index) => Model(index + 1, part)).ToArray();
            var data = FbxPoints.Read(Fbx(false, false, new("Objects", [], [Shape(100, R("Vertices", (double[])[.. point, 5, 0, 0, 0, 5, 0]), R("PolygonVertexIndex", (int[])[0, 1, ~2])), .. models]),
                Wires([(100, parts.Length), .. Enumerable.Range(1, parts.Length).Select(part => ((long)part, (long)part - 1))])));
            return data.Positions[..3];
        }
        void At(string what, double[] point, double[] expected, params Row[][] parts)
        {
            var place = Stand(point, parts);
            Require(place.Zip(expected).All(pair => Near(pair.First, pair.Second)), $"{what}: {string.Join(' ', place)} and not {string.Join(' ', expected)}.");
        }
        Row V(string name, double x, double y, double z) => P(name, x, y, z);
        At("X turns first", [0, 1, 0], [0, 0, 1], [V("Lcl Rotation", 90, 0, 90)]);
        At("Another order", [0, 1, 0], [-1, 0, 0], [V("Lcl Rotation", 90, 0, 90), P("RotationActive", 1), P("RotationOrder", 5)]);
        At("An order that is not active", [0, 1, 0], [0, 0, 1], [V("Lcl Rotation", 90, 0, 90), P("RotationOrder", 5)]);
        At("A turn before", [0, 1, 0], [0, 0, 1], [V("PreRotation", 90, 0, 0), P("RotationActive", true)]);
        At("A turn after is taken back", [0, 1, 0], [0, 0, -1], [V("PostRotation", 90, 0, 0), P("RotationActive", 1)]);
        At("Around a pivot", [2, 0, 0], [1, 1, 0], [V("RotationPivot", 1, 0, 0), V("Lcl Rotation", 0, 0, 90)]);
        At("With an offset", [2, 0, 0], [1, 1, 7], [V("RotationPivot", 1, 0, 0), V("RotationOffset", 0, 0, 7), V("Lcl Rotation", 0, 0, 90)]);
        At("Scaled around a pivot", [2, 0, 0], [4, 1, 0], [V("ScalingPivot", 1, 0, 0), V("ScalingOffset", 0, 1, 0), V("Lcl Scaling", 3, 3, 3)]);
        At("Its own offset", [1, 0, 0], [2, 12, 0], [V("GeometricScaling", 2, 2, 2), V("GeometricRotation", 0, 0, 90), V("GeometricTranslation", 2, 10, 0)]);
        // Below a part with a scale in one direction: the three ways a part takes it along. Its move is always scaled.
        Row[] wide = [V("Lcl Scaling", 2, 1, 1)];
        At("Scale of the parent last", [1, 0, 0], [2, 1, 0], wide, [V("Lcl Translation", 1, 0, 0), V("Lcl Rotation", 0, 0, 90), P("InheritType", 1)]);
        At("Scale of the parent before the turn", [1, 0, 0], [2, 2, 0], wide, [V("Lcl Translation", 1, 0, 0), V("Lcl Rotation", 0, 0, 90), P("InheritType", 0)]);
        At("Without the scale of the parent", [1, 0, 0], [2, 1, 0], wide, [V("Lcl Translation", 1, 0, 0), V("Lcl Rotation", 0, 0, 90), P("InheritType", 2)]);
        At("The offset of a part is not for its children", [1, 0, 0], [1, 0, 0], [V("GeometricTranslation", 9, 9, 9)], []);

        // A mirrored part, and a mesh at two places: outside stays outside.
        var data = FbxPoints.Read(Fbx(false, false, new("Objects", [], Shape(7, R("Vertices", SquarePoints), R("PolygonVertexIndex", Square), Layer("Normal", "AllSame", "Direct", R("Normals", (double[])[0, 0, 1]))),
            Model(1), Model(2, V("Lcl Scaling", -1, 3, 1))), Wires((1, 0), (2, 0), (7, 1), (7, 2))));
        Require(data is { Count: 8, Triangles.Length: 12 } && data.Triangles.Chunk(3).All(t =>
            (data.Positions[t[1] * 3] - data.Positions[t[0] * 3]) * (data.Positions[t[2] * 3 + 1] - data.Positions[t[0] * 3 + 1]) - (data.Positions[t[2] * 3] - data.Positions[t[0] * 3]) * (data.Positions[t[1] * 3 + 1] - data.Positions[t[0] * 3 + 1]) > 0)
            && data.Normals!.Chunk(3).All(row => row.SequenceEqual([0f, 0, 1])), "A mirrored part keeps its outside.");

        // Of the steps of detail the first one is taken.
        var detail = FbxPoints.Read(Fbx(false, false, new("Objects", [], Shape(7, R("Vertices", SquarePoints), R("PolygonVertexIndex", Square)), Shape(8, R("Vertices", SquarePoints), R("PolygonVertexIndex", (int[])[0, 1, ~2])),
            new("Model", [1L, "", "LodGroup"]), Model(2), Model(3)), Wires((1, 0), (2, 1), (3, 1), (7, 2), (8, 3))));
        Require(detail is { Count: 4, Normals: null, Colors: null, Uvs: null }, "The finest step of detail.");
    }

    private static void RefusedFbx()
    {
        byte[] Scene(params Row[] mesh) => Fbx(false, false, new("Objects", [], Shape(7, mesh), Model(1)), Wires((1, 0), (7, 1)));
        // The number of a list becomes another one: its three numbers stand behind the letter of its type.
        byte[] Claim(byte[] file, char type, int part, uint value)
        {
            var name = Encoding.ASCII.GetBytes(type == 'd' ? "Vertices" : "PolygonVertexIndex");
            BitConverter.TryWriteBytes(file.AsSpan(file.AsSpan().IndexOf(name) + name.Length + 1 + part * 4), value);
            return file;
        }
        Row vertices = R("Vertices", SquarePoints), faces = R("PolygonVertexIndex", Square);
        var good = Scene(vertices, faces);
        var packed = Fbx(false, true, new("Objects", [], Shape(7, vertices, faces), Model(1)), Wires((1, 0), (7, 1)));
        var version = (byte[])good.Clone();
        BitConverter.TryWriteBytes(version.AsSpan(23), 6100);
        var count = (byte[])good.Clone();
        BitConverter.TryWriteBytes(count.AsSpan(27 + 4), uint.MaxValue);
        var end = (byte[])good.Clone();
        BitConverter.TryWriteBytes(end.AsSpan(27), uint.MaxValue);
        var endless = Fbx(true, false, new Row("Objects", [], Shape(7, vertices, faces)));
        BitConverter.TryWriteBytes(endless.AsSpan(27), ulong.MaxValue);
        var cases = new (byte[] Bytes, string Message)[]
        {
            ("; FBX 7.5.0 project file\n; ---\nFBXHeaderExtension:  {\n"u8.ToArray(), "ASCII (text) FBX"), ("\r\nFBXHeaderExtension:  {\n"u8.ToArray(), "ASCII (text) FBX"), ("solid cube"u8.ToArray(), "does not begin as a binary FBX"),
            ([], "does not begin"), (good[..25], "does not begin"), (version, "version 6.1"), (count, "does not fit"), (end, "does not fit"), (endless, "does not fit"), (good[..27], "ends inside"), (good[..60], "does not fit"),
            (Claim((byte[])good.Clone(), 'd', 0, uint.MaxValue), "4294967295 numbers"), (Claim((byte[])good.Clone(), 'd', 0, 900_000), "does not hold them"), (Claim((byte[])packed.Clone(), 'd', 0, 900_000), "does not hold them"),
            (Claim((byte[])packed.Clone(), 'd', 0, 2_000), "does not hold them"), (Claim((byte[])good.Clone(), 'd', 1, 7), "packed in a way"), (Claim((byte[])good.Clone(), 'd', 2, uint.MaxValue), "longer than its record"),
            (Claim((byte[])good.Clone(), 'd', 1, 1), "damaged"), (Scene(R("Vertices", SquarePoints[..11]), faces), "no three numbers"), (Scene(vertices, R("PolygonVertexIndex", (int[])[0, 1, 2])), "has no end"),
            (Scene(vertices, R("PolygonVertexIndex", (int[])[0, 1, ~4])), "names vertex 4"), (Scene(vertices, R("PolygonVertexIndex", (int[])[0, int.MaxValue, int.MinValue])), "names vertex 2147483647"),
            (Scene(vertices, R("PolygonVertexIndex", SquarePoints)), "no whole numbers"), (Scene(R("Vertices", Square), faces), "no numbers with a point"), (Scene(R("Vertices"), faces), "the list is missing"),
            (Scene(vertices, faces, Layer("Normal", "ByPolygonVertex", "Direct", R("Normals", new double[9]))), "fewer rows"), (Scene(vertices, faces, Layer("UV", "ByVertice", "IndexToDirect", R("UV", new double[2]), R("UVIndex", (int[])[0, 0, 0, 1]))), "fewer rows"),
            (Scene(vertices, faces, Layer("UV", "ByVertice", "IndexToDirect", R("UV", new double[2]), R("UVIndex", (int[])[0, 0, 0, -2]))), "fewer rows"),
            (Scene(vertices), "no mesh with faces"), (Fbx(false, false), "no mesh with faces"), (Fbx(false, false, new Row("Objects", [], Shape(7, vertices, faces), Model(1), Model(2)), Wires((1, 2), (2, 1), (7, 1))), "its own parent"),
            (Fbx(false, false, new Row("Objects", [], new Row("Geometry", ["7", "", "Mesh"]))), "has no number")
        };
        foreach (var (bytes, message) in cases)
        {
            var before = GC.GetAllocatedBytesForCurrentThread();
            Expect(() => FbxPoints.Read(bytes), message);
            Require(GC.GetAllocatedBytesForCurrentThread() - before < 9 << 20, $"'{message}' takes no memory for what the file announces.");
        }

        // Records inside each other a hundred thousand deep, and a chain of parts as long: neither takes the stack.
        const int deep = 100_000;
        using var nested = new MemoryStream();
        nested.Write(good.AsSpan(0, 27));
        var total = 27 + deep * 26;
        var head = new byte[13];
        for (var level = 0; level < deep; level++)
        {
            BitConverter.TryWriteBytes(head, total - level * 13);
            nested.Write(head);
        }
        nested.Write(new byte[deep * 13]);
        nested.Write(good.AsSpan(27));

        var chain = Fbx(false, false, new("Objects", [], [Shape(deep + 1, vertices, faces), .. Enumerable.Range(1, deep).Select(part => Model(part))]), Wires([(deep + 1, deep), .. Enumerable.Range(1, deep).Select(part => ((long)part, (long)part - 1))]));
        var watch = Stopwatch.StartNew();
        Expect(() => FbxPoints.Read(nested.ToArray()), "does not fit"); // the good file behind it still names its old places
        Require(FbxPoints.Read(chain).Count == 4 && watch.Elapsed < TimeSpan.FromSeconds(20), $"Deep files are read in {watch.Elapsed}.");

        // Lists of zeros pack to a thousandth: a file of half a megabyte cannot unpack to more than the limit.
        var zeros = R("Vertices", new double[PointFiles.MaxPoints * 3]);
        var bomb = Fbx(false, true, new("Objects", [], [.. Enumerable.Range(10, 24).Select(id => Shape(id, zeros, R("PolygonVertexIndex", (int[])[0, 1, ~2]))), Model(1)]), Wires([.. Enumerable.Range(10, 24).Select(id => ((long)id, 1L))]));
        Expect(() => FbxPoints.Read(bomb), "take more than 512 MB");
        Require(bomb.Length < 8 << 20, "The file itself is small.");
    }

    // The card, the dialog and the SDF Field start with what the file says.
    private static async Task FbxStart()
    {
        var folder = Folder();
        try
        {
            byte[] Square(int up, int front, double unit) => Fbx(true, true, Space(up, front, 1, unit), new("Objects", [], Shape(7, R("Vertices", SquarePoints), R("PolygonVertexIndex", PointFileTests.Square)), Model(1)), Wires((1, 0), (7, 1)));
            string Write(string name, byte[] bytes) { var path = Path.Combine(folder, name); File.WriteAllBytes(path, bytes); return path; }
            var (a, b, c) = (Write("a.fbx", Square(2, 3, 1)), Write("b.fbx", Square(3, -2, 100)), Write("c.fbx", Square(2, 3, 1)));
            var obj = Write("d.obj", Encoding.ASCII.GetBytes(FigureObj([-1, 2, 3], 1, false)));
            var text = Write("text.fbx", "; FBX 7.5.0 project file\n"u8.ToArray());

            var model = new PointFileImportViewModel([a, b, c, text], folder);
            Require(model.SaysAxes && model.SameFormat == 3 && model.Settings == new PointFileSettings(2, 3, .01), "Files that say the same share one answer.");
            model.Settings = model.Settings with { MetresPerUnit = 1 };
            model.Index = 1;
            await model.RefreshAsync();
            Require(model.SameFormat == 1 && model.Settings == new PointFileSettings(3, -2, 1) && Near(model.Result!.Size[0], 1), "A file that says others has an answer of its own.");
            model.Index = 2;
            Require(model.Settings.MetresPerUnit == 1, "The third has the answer of the first.");
            model.Index = 3;
            await model.RefreshAsync();
            Require(model.Error!.Contains("ASCII", StringComparison.Ordinal), "A text file is refused with a message.");
            Require(new PointFileImportViewModel([c], folder, new(1, 2, 5), "a.fbx").Settings == new PointFileSettings(1, 2, 5) && new PointFileImportViewModel([b], folder, new(1, 2, 5), "a.fbx").Settings.Up == 3, "A card keeps its answer for a file that says the same.");

            // The settings of the card, as they are after each file.
            var card = Definition();
            PointFileSettings After(string before, string file, PointFileSettings now) => PointFileCard.ReadSettings(PointFileCard.WithStart(PointFileCard.With(card, before, now), before, file, folder));
            var other = new PointFileSettings(1, 2, 5, true);
            Require(After("", "a.fbx", new(2, 3)) == new PointFileSettings(2, 3, .01) && After("d.obj", "b.fbx", other) == new PointFileSettings(3, -2, 1), "An FBX brings its axes and its unit.");
            Require(After("a.fbx", "c.fbx", other) == other && After("a.fbx", "a.fbx", other) == other && After("a.fbx", "b.fbx", other) == new PointFileSettings(3, -2, 1), "Only a file that says others changes them.");
            Require(After("a.fbx", "d.obj", other) == new PointFileSettings(2, 3) && After("d.obj", "x.ply", other) == other with { Up = 3, Front = -2 } && After("d.obj", "e.obj", other) == other, "After an FBX another format starts with a unit of 1 m; else the unit stays.");

            // SDF Field: the same, when its mesh file is named.
            List<NodeParameterSnapshot> Mesh(string path, params (string Id, string Type, object Value)[] more) => [.. more.Prepend(("bakeMesh", "string", path))
                .Select(item => new NodeParameterSnapshot(item.Id, item.Type, System.Text.Json.JsonSerializer.SerializeToElement(item.Value)))];
            PointFileSettings Field(List<NodeParameterSnapshot> parameters) => SdfBaker.MeshSettings(card with { Parameters = parameters });
            var named = SdfBaker.WithMeshStart(null, Mesh("b.fbx", ("bakeMeshUnit", "float", 7.0)), folder);
            Require(Field(named) == new PointFileSettings(3, -2, 1), "A Field starts with what the FBX says.");
            Require(Field(SdfBaker.WithMeshStart(named, Mesh("a.fbx"), folder)) == new PointFileSettings(2, 3, .01) && Field(SdfBaker.WithMeshStart(named, Mesh("d.obj", ("bakeMeshUnit", "float", .01)), folder)) == new PointFileSettings(2, 3), "Another file, other settings.");
            var kept = Mesh("d.obj", ("bakeMeshUnit", "float", 7.0));
            Require(Field(SdfBaker.WithMeshStart(null, kept, folder)).MetresPerUnit == 7, "Other formats change nothing.");
            GC.KeepAlive(obj);
        }
        finally { Directory.Delete(folder, true); }
    }
}
