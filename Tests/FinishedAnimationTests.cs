using System.Buffers.Binary;
using System.Diagnostics;
using System.IO.Compression;
using System.Numerics;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #351 (docs/design/vat-model.md, section 4): finished textures of another tool become the frames that they were made from, in every layout
// that we know, without a question. The pictures are written here, with a writer that shares no code with the reader.
internal static class FinishedAnimationTests
{
    private static int _layouts;

    public static void Run(string? pictures = null)
    {
        Pictures();
        Foreign(pictures);
        Damaged();
        Cloth();
        Box();
        Refused();
        Model();
        Console.WriteLine($"Finished textures: {_layouts} layouts give back their frames.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Finished textures: " + message);
    }

    private static void Refuses(string part, Action read)
    {
        try { read(); }
        catch (InvalidDataException exception) when (exception.Message.Contains(part, StringComparison.Ordinal)) { return; }
        catch (InvalidDataException exception) { throw new InvalidOperationException($"Finished textures: '{part}' is not in '{exception.Message}'."); }
        throw new InvalidOperationException($"Finished textures: not refused: {part}");
    }

    // ---- the pictures ----

    private sealed record Way(int Compression = 0, bool Half = false, bool Alpha = true, bool Backwards = false, string Layer = "", int Top = 0, int Extra = 0);

    private static byte[] Exr(int width, int height, Func<int, int, Vector4> pixel, Way way)
    {
        using var file = new MemoryStream();
        void Whole(int value) { Span<byte> four = stackalloc byte[4]; BinaryPrimitives.WriteInt32LittleEndian(four, value); file.Write(four); }
        void Name(string name) { file.Write(Encoding.ASCII.GetBytes(name)); file.WriteByte(0); }
        void Attribute(string name, string type, byte[] value) { Name(name); Name(type); Whole(value.Length); file.Write(value); }
        static byte[] Wholes(params int[] values) => [.. values.SelectMany(BitConverter.GetBytes)];
        // The channels stand in the order of their names.
        List<(string Name, int Type, int Lane)> channels = [(way.Layer + "B", 0, 2), (way.Layer + "G", 0, 1), (way.Layer + "R", 0, 0)];
        if (way.Alpha) channels.Insert(0, (way.Layer + "A", 0, 3));
        for (var extra = 0; extra < way.Extra; extra++) channels.Add(($"{way.Layer}Z{extra:00}", 1, -1));
        Whole(20000630);
        Whole(2);
        var list = new MemoryStream();
        foreach (var channel in channels)
        {
            list.Write(Encoding.ASCII.GetBytes(channel.Name + "\0"));
            list.Write(Wholes(channel.Lane < 0 ? 2 : way.Half ? 1 : 2, 0, 1, 1));
        }
        list.WriteByte(0);
        Attribute("channels", "chlist", list.ToArray());
        Attribute("compression", "compression", [(byte)way.Compression]);
        Attribute("comments", "string", Encoding.ASCII.GetBytes("a test"));
        Attribute("dataWindow", "box2i", Wholes(3, way.Top, 3 + width - 1, way.Top + height - 1));
        Attribute("lineOrder", "lineOrder", [(byte)(way.Backwards ? 1 : 0)]);
        file.WriteByte(0);
        var step = way.Compression == 3 ? 16 : 1;
        var blocks = new List<(int Line, byte[] Bytes)>();
        for (var line = 0; line < height; line += step)
        {
            var raw = new MemoryStream();
            for (var y = line; y < Math.Min(line + step, height); y++)
                foreach (var channel in channels)
                    for (var x = 0; x < width; x++)
                    {
                        var value = channel.Lane < 0 ? 7 : pixel(x, y)[channel.Lane];
                        raw.Write(way.Half && channel.Lane >= 0 ? BitConverter.GetBytes((Half)value) : BitConverter.GetBytes(value));
                    }
            var bytes = raw.ToArray();
            var packed = way.Compression == 0 ? bytes : Packed(bytes, way.Compression);
            blocks.Add((line + way.Top, packed.Length < bytes.Length ? packed : bytes));
        }
        var places = new long[blocks.Count];
        var at = file.Position + blocks.Count * 8;
        var order = Enumerable.Range(0, blocks.Count).ToArray();
        if (way.Backwards) Array.Reverse(order);
        foreach (var block in order) { places[block] = at; at += 8 + blocks[block].Bytes.Length; }
        foreach (var place in places) file.Write(BitConverter.GetBytes(place));
        foreach (var block in order) { Whole(blocks[block].Line); Whole(blocks[block].Bytes.Length); file.Write(blocks[block].Bytes); }
        return file.ToArray();
    }

    private static byte[] Packed(byte[] bytes, int compression)
    {
        var split = bytes.Where((_, at) => at % 2 == 0).Concat(bytes.Where((_, at) => at % 2 == 1)).ToArray();
        var steps = split.Select((value, at) => at == 0 ? value : (byte)(value - split[at - 1] + 128)).ToArray();
        var result = new MemoryStream();
        if (compression > 1)
        {
            using (var zlib = new ZLibStream(result, CompressionLevel.Optimal, leaveOpen: true)) zlib.Write(steps);
            return result.ToArray();
        }
        for (var at = 0; at < steps.Length;)
        {
            var run = 1;
            while (run < 128 && at + run < steps.Length && steps[at + run] == steps[at]) run++;
            if (run > 2) { result.WriteByte((byte)(run - 1)); result.WriteByte(steps[at]); at += run; continue; }
            var single = 1;
            while (single < 127 && at + single < steps.Length && (at + single + 2 >= steps.Length || steps[at + single] != steps[at + single + 1] || steps[at + single] != steps[at + single + 2])) single++;
            result.WriteByte((byte)(sbyte)-single);
            result.Write(steps, at, single);
            at += single;
        }
        return result.ToArray();
    }

    private static Vector4 Wave(int x, int y) => new(MathF.Sin(x * 0.3f + y) * 40, x < 5 ? 0 : y, -x / 8f, 0.25f);

    private static void Pictures()
    {
        for (var compression = 0; compression <= 3; compression++)
            foreach (var half in (bool[])[false, true])
                foreach (var alpha in (bool[])[false, true])
                {
                    var way = new Way(compression, half, alpha, Backwards: compression % 2 == 1, Layer: alpha ? "" : "Beauty.", Top: half ? -4 : 0, Extra: alpha ? 1 : 0);
                    var picture = ExrFile.Read(Exr(37, 35, Wave, way));
                    Require(picture is { Width: 37, Height: 35 } && picture.HasAlpha == alpha, $"{way}: the size");
                    for (var y = 0; y < 35; y++)
                        for (var x = 0; x < 37; x++)
                            for (var lane = 0; lane < 4; lane++)
                            {
                                var wanted = lane == 3 && !alpha ? 1 : half ? (float)(Half)Wave(x, y)[lane] : Wave(x, y)[lane];
                                Require(picture.At(x, y)[lane] == wanted, $"{way}: pixel {x}, {y}, {lane}");
                            }
                }
    }

    // Two pictures of an engine's own writer (Tools/write-exr-pictures.gd), the only files here that no code of ours has made. An argument is a
    // folder with more of them, such as the sample pictures of the format: each is read or refused with a message.
    private static void Foreign(string? folder)
    {
        var fixtures = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "VertexAnimation");
        foreach (var name in (string[])["PictureFloat.exr", "PictureHalf.exr"])
        {
            var picture = ExrFile.Read(File.ReadAllBytes(Path.Combine(fixtures, name)));
            Require(picture is { Width: 37, Height: 40, HasAlpha: true }, name + ": the size");
            for (var y = 0; y < 40; y++)
                for (var x = 0; x < 37; x++)
                {
                    var wanted = new Vector4(x * 0.25f - 3, y * 1.5f + x, -(x * y) / 8f, 0.5f);
                    Require(new Vector4(picture.At(x, y)) == wanted, $"{name}: pixel {x}, {y} is {new Vector4(picture.At(x, y))} and not {wanted}");
                }
        }
        foreach (var path in folder is null ? [] : Directory.GetFiles(folder, "*.exr", SearchOption.AllDirectories))
        {
            string said;
            try
            {
                var picture = ExrFile.Read(File.ReadAllBytes(path));
                said = $"{picture.Width} x {picture.Height}, the middle is {new Vector4(picture.At(picture.Width / 2, picture.Height / 2))}";
            }
            catch (InvalidDataException exception) { said = exception.Message; }
            Console.WriteLine($"  {Path.GetFileName(path)}: {said}");
        }
        // A model with its texture in one folder, as a tool has written them.
        foreach (var path in folder is null ? [] : Directory.GetFiles(folder, "*.glb", SearchOption.AllDirectories))
        {
            var places = Directory.GetFiles(Path.GetDirectoryName(path)!, "*.exr").Single();
            var watch = Stopwatch.StartNew();
            try
            {
                var mesh = VertexAnimationSampler.Resting(VertexAnimationSource.Get(path).Model);
                var result = FinishedAnimation.Read(mesh, ExrFile.Read(File.ReadAllBytes(places)), null, new(false));
                Console.WriteLine($"  {path}: {mesh.Vertices.Length / 12} vertices, {result.Layout}, sure {result.Sure}, scaled {result.Scaled}, {result.Frames} frames, "
                    + $"either way {result.EitherWay}, loop {result.Animation.Loop}, {watch.ElapsedMilliseconds} ms");
            }
            catch (InvalidDataException exception) { Console.WriteLine($"  {path}: {exception.Message}"); }
        }
    }

    // Every byte of small files changed, and every length: a picture or a message, quickly and with little memory.
    private static void Damaged()
    {
        var watch = Stopwatch.StartNew();
        foreach (var compression in (int[])[0, 1, 3])
        {
            var good = Exr(9, 18, Wave, new(compression));
            for (var at = 0; at < good.Length; at++)
                foreach (var value in (byte[])[0, 1, 127, 128, 255])
                {
                    var bad = (byte[])good.Clone();
                    bad[at] = value;
                    Try(bad);
                }
            for (var length = 0; length < good.Length; length++) Try(good[..length]);
        }
        // PIZ: the engine's own small file, each byte with one other value.
        var piz = File.ReadAllBytes(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "VertexAnimation", "PictureHalf.exr"));
        for (var at = 0; at < piz.Length; at++)
        {
            var bad = (byte[])piz.Clone();
            bad[at] ^= (byte)(1 << at % 8);
            Try(bad);
            if (at % 16 == 0) Try(piz[..at]);
        }
        // A header alone cannot ask for gigabytes: 8 M pixels with 64 channels, in a small file and in one that is long enough for them.
        foreach (var compression in (int[])[0, 1, 2, 3, 4])
        {
            var wide = Exr(8, 1, Wave, new(compression, Extra: 60));
            var window = wide.AsSpan().IndexOf("dataWindow\0box2i\0"u8) + 17 + 4;
            BinaryPrimitives.WriteInt32LittleEndian(wide.AsSpan(window + 8), 3 + ExrFile.MaxPixels - 1);
            Refuses("cut off", () => Try(wide, tell: true));
            Refuses("too many channels", () => Try([.. wide, .. new byte[3 << 20]], tell: true));
        }
        // As small as a picture gets: the limit does not refuse it.
        Require(ExrFile.Read(Exr(1024, 512, (_, _) => Vector4.Zero, new(3))) is { Width: 1024, Height: 512 }, "a picture of zeros");
        Require(watch.Elapsed < TimeSpan.FromSeconds(60), $"damaged pictures take {watch.Elapsed.TotalSeconds:0} s");

        static void Try(byte[] bytes, bool tell = false)
        {
            var before = GC.GetAllocatedBytesForCurrentThread();
            try { ExrFile.Read(bytes); }
            catch (InvalidDataException) when (!tell) { }
            finally { Require(GC.GetAllocatedBytesForCurrentThread() - before < 200L << 20, "a damaged picture takes much memory"); }
        }
    }

    // ---- frames in many layouts ----

    // The numbers of one frame of one texel, in effect axes.
    private delegate (Vector3 Place, Vector4 Other) Spot(int column, int frame);

    // The second UV and both pictures, as a tool with this layout writes them. Wide: the texels of a row.
    private static (Vector2[] Texels, ExrFile Places, ExrFile Second) Written(FinishedAnimationLayout layout, int columns, int frames, int wide, bool startBelow,
        Spot spot, Func<int, Vector3> rest, bool pieces, (float Low, float High)? range, Way way)
    {
        var rows = (columns + wide - 1) / wide;
        var height = rows * frames;
        int Row(int frame, int row) => (startBelow ? frames - 1 - frame : frame) * rows + row;
        var map = layout.Map();
        Vector3 File(Vector3 value)
        {
            var file = Vector3.Zero;
            file[map.X] = value.X * map.Signs.X;
            file[map.Y] = value.Y * map.Signs.Y;
            file[map.Z] = value.Z * map.Signs.Z;
            return file;
        }
        var places = new Vector4[wide * height];
        var second = new Vector4[wide * height];
        for (var frame = 0; frame < frames; frame++)
            for (var column = 0; column < columns; column++)
            {
                var (place, other) = spot(column, frame);
                var value = File(place - (layout.Offsets ? rest(column) : Vector3.Zero)) / layout.Unit;
                if (range is { } scaled) value = (value - new Vector3(scaled.Low)) / (scaled.High - scaled.Low);
                var turned = File(new(other.X, other.Y, other.Z)) * (pieces ? map.Hand * (layout.Backwards ? -1 : 1) : 1);
                var at = Row(frame, column / wide) * wide + column % wide;
                places[at] = new(value, 1);
                second[at] = !pieces ? new(turned / 2 + new Vector3(0.5f), 1) : layout.WFirst ? new(other.W, turned.X, turned.Y, turned.Z) : new(turned, other.W);
            }
        var texels = Enumerable.Range(0, columns).Select(column =>
        {
            var v = (Row(0, column / wide) + 0.5f) / height;
            return new Vector2((column % wide + 0.5f) / wide, layout.FromBelow ? 1 - v : v);
        }).ToArray();
        ExrFile Picture(Vector4[] pixels) => ExrFile.Read(Exr(wide, height, (x, y) => pixels[y * wide + x], way));
        return (texels, Picture(places), Picture(second));
    }

    private static readonly FinishedAnimationLayout[] Layouts =
    [
        new(false, false, "-x,y,z", 1), new(false, false, "-x,z,-y", 0.01f), new(false, false, "y,z,x", 0.01f), new(false, false, "x,y,z", 1), new(false, false, "z,-x,y", 0.001f),
        new(true, false, "-x,y,z", 1), new(true, false, "-x,z,-y", 1), new(true, false, "y,z,x", 0.01f), new(true, false, "x,y,z", 0.01f), new(true, true, "-x,z,-y", 0.01f)
    ];

    // The flag of Tools/Write-VertexAnimationData.py: a wave that runs, so no frame is the resting mesh.
    private const int Across = 13, Up = 9, FlagFrames = 24;
    private static (Vector3 Place, Vector4 Normal) Flag(int column, int frame)
    {
        float u = column % Across / (Across - 1f), v = column / Across / (Up - 1f);
        var turn = 2 * MathF.PI * (1.25f * u - frame / (float)FlagFrames) + 0.6f * v;
        var across = 0.15f * (MathF.Sin(turn) + u * MathF.Cos(turn) * 2.5f * MathF.PI) / 1.2f;
        var up = 0.15f * u * MathF.Cos(turn) * 0.6f / 0.8f;
        // The front of the cloth as the triangles see it.
        return (new(1.2f * u, 1 + 0.8f * v, 0.15f * u * MathF.Sin(turn)), new(Vector3.Normalize(new(-across, -up, 1)), 0));
    }
    private static Vector3 FlagRest(int column) => new(1.2f * (column % Across) / (Across - 1), 1 + 0.8f * (column / Across) / (Up - 1), 0);

    private static FinishedMesh FlagMesh(Vector2[] texels)
    {
        var vertices = Enumerable.Range(0, Across * Up).SelectMany(column =>
        {
            var place = FlagRest(column);
            return (float[])[place.X, place.Y, place.Z, 0, 0, 1, 1, 1, 1, 1, 0, 0];
        }).ToArray();
        var indices = new List<uint>();
        for (var y = 0; y < Up - 1; y++)
            for (var x = 0; x < Across - 1; x++)
            {
                var at = (uint)(y * Across + x);
                indices.AddRange([at, at + 1, at + Across + 1, at, at + Across + 1, at + Across]);
            }
        return new(vertices, [.. indices], texels);
    }

    private static void Cloth()
    {
        foreach (var layout in Layouts)
            foreach (var (wide, below) in ((int, bool)[])[(Across * Up, false), (32, false), (32, true)])
            {
                var name = $"cloth, {layout}, {wide} wide, {(below ? "from below" : "from above")}";
                // Half floats of centimetres are exact to a tenth of a millimetre.
                var (texels, places, normals) = Written(layout, Across * Up, FlagFrames, wide, below, Flag, FlagRest, false, null, new(3, Half: below));
                var mesh = FlagMesh(texels);
                var result = FinishedAnimation.Read(mesh, places, normals, new(false, 24));
                // One row a frame, counted from below: nothing tears when it is read from above, it only runs backwards, and the result says so.
                Require(result.EitherWay == (wide == Across * Up), name + ": either way");
                if (result.EitherWay && layout.FromBelow)
                {
                    Require(!result.Layout.FromBelow, name + ": rows from below are found, which nothing can tell");
                    Same(name + ", backwards", result, FlagFrames, (column, frame) => Flag(column, FlagFrames - 1 - frame), 2e-3f);
                }
                else Same(name, result, FlagFrames, Flag, 2e-3f);
                Require(result.Sure, name + ": not sure");
                Require(!result.Animation.Pieces && result.Frames == FlagFrames && !result.Animation.Loop, name + ": the frames");
                // Without normals the two sides of a flat cloth look alike, but what the author chose is taken.
                var chosen = FinishedAnimation.Read(mesh, places, null, new(false, 24, Layout: layout));
                Same(name + ", chosen", chosen, FlagFrames, Flag, 2e-3f);
                for (var at = 0; at < chosen.Animation.Normals.Length; at += 3)
                {
                    var (_, normal) = Flag(at / 3 % (Across * Up), at / 3 / (Across * Up));
                    var worked = new Vector3(chosen.Animation.Normals.AsSpan(at, 3));
                    Require(Vector3.Dot(worked, new(normal.X, normal.Y, normal.Z)) > 0.9f, $"{name}: normal {at / 3}: {worked} and not {normal}");
                }
                ++_layouts;
            }
        // Offsets of a flat cloth without normals: nobody can tell its two sides apart, and it says so.
        var plain = Written(Layouts[5], Across * Up, FlagFrames, 32, false, Flag, FlagRest, false, null, new());
        Require(!FinishedAnimation.Read(FlagMesh(plain.Texels), plain.Places, null, new(false)).Sure, "a flat cloth without normals is sure");
        // Scaled numbers are seen, and with the range they are the frames again.
        var scaled = Written(Layouts[2], Across * Up, FlagFrames, 32, false, Flag, FlagRest, false, (-50, 250), new());
        Require(FinishedAnimation.Read(FlagMesh(scaled.Texels), scaled.Places, scaled.Second, new(false)) is { Scaled: true, Sure: false }, "scaled numbers are not seen");
        Same("scaled", FinishedAnimation.Read(FlagMesh(scaled.Texels), scaled.Places, scaled.Second, new(false, Range: (-50, 250))), FlagFrames, Flag, 2e-3f);
    }

    private static void Same(string name, FinishedAnimationResult result, int frames, Spot spot, float slack)
    {
        var positions = result.Animation.Positions;
        Require(result.Animation.Frames == frames, $"{name}: {result.Animation.Frames} frames");
        var columns = positions.Length / 3 / frames;
        for (var frame = 0; frame < frames; frame++)
            for (var column = 0; column < columns; column++)
            {
                var found = new Vector3(positions.AsSpan((frame * columns + column) * 3, 3));
                var wanted = spot(column, frame).Place;
                Require(Vector3.Distance(found, wanted) < slack, $"{name}: found {result.Layout}; vertex {column} of frame {frame} is at {found} and not {wanted}");
            }
    }

    // A box of 1 x 1.2 x 0.8 m in 8 parts of different sizes that fly off and turn. The first frame is the whole box.
    private const int BoxFrames = 20;
    private static readonly Vector3 Cut = new(0.1f, 0.65f, -0.05f), Low = new(-0.5f, 0, -0.4f), High = new(0.5f, 1.2f, 0.4f);
    private static (Vector3 From, Vector3 To) Part(int piece)
    {
        Vector3 from = Low, to = High;
        for (var axis = 0; axis < 3; axis++)
            if ((piece >> axis & 1) == 0) to[axis] = Cut[axis];
            else from[axis] = Cut[axis];
        return (from, to);
    }
    private static Vector3 Middle(int piece) => (Part(piece).From + Part(piece).To) / 2;
    private static (Vector3 Place, Vector4 Rotation) Pose(int piece, int frame)
    {
        var seconds = frame / 30f;
        var turn = Quaternion.CreateFromAxisAngle(Vector3.Normalize(new(1, piece - 3, 2)), seconds * (2 + piece));
        var middle = Middle(piece);
        return (middle + new Vector3(middle.X * 4, 2, middle.Z * 4) * seconds - new Vector3(0, 4.9f, 0) * seconds * seconds, new(turn.X, turn.Y, turn.Z, turn.W));
    }

    private static FinishedMesh BoxMesh(Vector2[] texels)
    {
        var vertices = new List<float>();
        var indices = new List<uint>();
        for (var piece = 0; piece < 8; piece++)
        {
            var (from, to) = Part(piece);
            var first = (uint)vertices.Count / 12;
            for (var corner = 0; corner < 8; corner++)
                vertices.AddRange([(corner & 1) == 0 ? from.X : to.X, (corner & 2) == 0 ? from.Y : to.Y, (corner & 4) == 0 ? from.Z : to.Z, 0, 1, 0, 1, 1, 1, 1, 0, 0]);
            foreach (var corner in (uint[])[0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5]) indices.Add(first + corner);
        }
        return new([.. vertices], [.. indices], [.. Enumerable.Range(0, 64).Select(vertex => texels[vertex / 8])]);
    }

    private static void Box()
    {
        foreach (var given in Layouts)
            foreach (var wFirst in (bool[])[false, true])
                foreach (var below in (bool[])[false, true])
                {
                    var layout = given with { WFirst = wFirst, Backwards = wFirst && below };
                    var name = $"box, {layout}, {(below ? "from below" : "from above")}";
                    var (texels, places, turns) = Written(layout, 8, BoxFrames, 8, below, Pose, Middle, true, null, new(2));
                    var mesh = BoxMesh(texels);
                    // What nobody can measure is given: the axes of offsets, and a rotation that is stored as the way back.
                    var asked = layout.Offsets || layout.Backwards || layout.FromBelow;
                    var result = FinishedAnimation.Read(mesh, places, turns, new(true, Layout: asked ? layout : null));
                    Require(result.Sure, name + ": not sure");
                    Require(result.Animation.Pieces && result.Animation.Frames == BoxFrames && result.Animation.Pivots.Length == 24, name + ": the parts");
                    for (var frame = 0; frame < BoxFrames; frame++)
                        for (var vertex = 0; vertex < 64; vertex++)
                        {
                            var (place, rotation) = Pose(vertex / 8, frame);
                            var wanted = place + Vector3.Transform(mesh.Position(vertex) - Middle(vertex / 8), new Quaternion(rotation.X, rotation.Y, rotation.Z, rotation.W));
                            var at = (frame * 8 + vertex / 8) * 8;
                            var poses = result.Animation.Poses;
                            var found = new Vector3(poses.AsSpan(at, 3)) + poses[at + 3] * Vector3.Transform(mesh.Position(vertex) - new Vector3(result.Animation.Pivots.AsSpan(vertex / 8 * 3, 3)),
                                new Quaternion(poses[at + 4], poses[at + 5], poses[at + 6], poses[at + 7]));
                            Require(Vector3.Distance(found, wanted) < 2e-3f, $"{name}: found {result.Layout}; vertex {vertex} of frame {frame} is at {found} and not {wanted}");
                        }
                    ++_layouts;
                    if (layout.Offsets && !layout.FromBelow)
                        Require(!FinishedAnimation.Read(mesh, places, turns, new(true)).Sure, name + ": offsets of parts are sure without a question");
                }
    }

    // ---- what is refused ----

    private static void Refused()
    {
        var good = Exr(8, 8, Wave, new());
        Refuses("no .exr", () => ExrFile.Read([.. Enumerable.Repeat((byte)1, 64)]));
        byte[] Changed(int at, byte value) { var bytes = (byte[])good.Clone(); bytes[at] = value; return bytes; }
        Refuses("tiles", () => ExrFile.Read(Changed(5, 2)));
        Refuses("several parts", () => ExrFile.Read(Changed(5, 16)));
        Refuses("PXR24", () => ExrFile.Read(Exr(8, 8, Wave, new(5))));
        Refuses("DWAA", () => ExrFile.Read(Exr(8, 8, Wave, new(8))));

        var (texels, places, normals) = Written(Layouts[0], Across * Up, FlagFrames, 32, false, Flag, FlagRest, false, null, new());
        var mesh = FlagMesh(texels);
        Refuses("no second UV", () => FinishedAnimation.Read(mesh with { Texels = [] }, places, null, new(false)));
        // Without a UV, a picture with a column for each vertex is enough.
        var row = Written(Layouts[0], Across * Up, FlagFrames, Across * Up, false, Flag, FlagRest, false, null, new());
        FinishedAnimationResult Row(Vector2[] texels) => FinishedAnimation.Read(mesh with { Texels = texels }, row.Places, row.Second, new(false));
        Require(Row([]).Sure && Row([]).Layout == Row(row.Texels).Layout && Row([]).Animation.Positions.SequenceEqual(Row(row.Texels).Animation.Positions), "the order of the vertices");
        Refuses("middle of a texel", () => FinishedAnimation.Read(mesh with { Texels = [.. texels.Select(texel => texel + new Vector2(0.5f / 32, 0))] }, places, null, new(false)));
        Refuses("different sizes", () => FinishedAnimation.Read(mesh, places, ExrFile.Read(good), new(false)));
        Refuses("rotations", () => FinishedAnimation.Read(mesh, places, null, new(true)));
        Refuses("not 25", () => FinishedAnimation.Read(mesh, places, null, new(false, Frames: 25)));
        Refuses("no axes", () => FinishedAnimation.Read(mesh, places, null, new(false, Layout: new(false, false, "x,x,z", 1))));
        Require(FinishedAnimation.Read(mesh, places, normals, new(false, Frames: 10)).Animation.Frames == 10, "fewer frames than the picture has");
        // Numbers without any order tear every mesh: the form is needed, and it does not take long.
        var random = new Random(7);
        var noise = new ExrFile(places.Width, places.Height, [.. places.Pixels.Select(_ => random.NextSingle() * 9 - 4)], true);
        var watch = Stopwatch.StartNew();
        Require(!FinishedAnimation.Read(mesh, noise, null, new(false)).Sure, "noise is sure");
        Require(watch.Elapsed < TimeSpan.FromSeconds(15), $"noise takes {watch.Elapsed.TotalSeconds:0.0} s");
    }

    // The mesh from a real .glb: its second UV, in the axes of the file, moved by its node.
    private static void Model()
    {
        var plate = VertexAnimationTests.Plate();
        var attributes = plate.Meshes[0]!["primitives"]![0]!["attributes"]!.AsObject();
        Require(VertexAnimationSampler.Resting(GltfAnimatedModel.Read(plate.Read())).Texels.Length == 0, "a model without a second UV");
        attributes["TEXCOORD_1"] = plate.Floats("VEC2", 2, 0.125f, 0.25f, 0.375f, 0.25f, 0.625f, 0.25f, 0.875f, 0.25f);
        var mesh = VertexAnimationSampler.Resting(GltfAnimatedModel.Read(plate.Read()));
        Require(mesh.Texels is [{ X: 0.125f, Y: 0.25f }, .., { X: 0.875f }] && mesh.Position(2) == new Vector3(-6, 2, 0), "the mesh of a .glb");
        // Two frames: at rest, and one metre up; in the axes of the file.
        var places = new float[32];
        for (var at = 0; at < 8; at++)
        {
            var place = mesh.Position(at % 4) + new Vector3(0, at / 4, 0);
            (places[at * 4], places[at * 4 + 1], places[at * 4 + 2]) = (-place.X, place.Y, place.Z);
        }
        var result = FinishedAnimation.Read(mesh, new(4, 2, places, true), null, new(false));
        Require(result.Animation.Positions[^3..] is [-5, 3, 0], $"the frames of a .glb: {string.Join(", ", result.Animation.Positions[^3..])}");
    }

    // The card: a model and its textures chosen together, what the state line says, the layout as text, and undo.
    internal static async Task Card(string folder)
    {
        var plate = VertexAnimationTests.Plate();
        plate.Root.Remove("animations");
        plate.Meshes[0]!["primitives"]![0]!["attributes"]!.AsObject()["TEXCOORD_1"] = plate.Floats("VEC2", 2, 0.125f, 0.25f, 0.375f, 0.25f, 0.625f, 0.25f, 0.875f, 0.25f);
        var mesh = VertexAnimationSampler.Resting(GltfAnimatedModel.Read(plate.Read()));
        string model = Path.Combine(folder, "plate.glb"), places = Path.Combine(folder, "plate_place.exr"), normals = Path.Combine(folder, "a_normals.exr");
        File.WriteAllBytes(model, plate.Glb());
        File.WriteAllBytes(places, Exr(4, 2, (x, y) => new(-mesh.Position(x).X, mesh.Position(x).Y + y, mesh.Position(x).Z, 1), new(3)));
        File.WriteAllBytes(normals, Exr(4, 2, (_, _) => new(0, 0, 1, 1), new(3)));
        var (graph, card) = VertexAnimationTests.OpenCard(folder);
        GraphNodeSnapshot Shot() => graph.CreateCurrentSnapshot().Nodes.Single(node => node.Id == card.Id);
        string Setting(string id) => Shot().Parameters!.Single(parameter => parameter.Id == id).Value.ToString();
        void Layout(string text) => graph.SetParameter(card, VertexAnimationCard.LayoutParameter, JsonSerializer.SerializeToElement(text));
        var refused = "";
        try { await graph.ReadVertexAnimationAsync(card, model); }
        catch (InvalidDataException exception) { refused = exception.Message; }
        Require(refused.Contains(".exr", StringComparison.Ordinal), "a model without a movement asks for its textures: " + refused);
        await graph.ReadVertexAnimationAsync(card, model, [normals, places]);
        var info = VertexAnimationCard.Info(Shot())!;
        Require(Setting(VertexAnimationCard.PlacesParameter) == "plate_place.exr" && Setting(VertexAnimationCard.SecondParameter) == "a_normals.exr", "the name tells the places from the normals");
        Require(info is { Frames: 2, Pieces: false, EitherWay: true, Layout: not null } && Math.Abs(info.Size[1] - 3) < 0.01f, "the frames of the textures: " + info);
        Require(graph.VertexAnimationStatus(card).Contains(info.Layout!, StringComparison.Ordinal), "the state line shows the layout");
        // The line that is shown can be changed and written back.
        var turned = FinishedAnimationLayout.Parse(info.Layout!) with { FromBelow = true };
        Require(FinishedAnimationLayout.Parse(turned.ToString()) == turned, "a layout is read as it is written");
        Layout(turned.ToString());
        Require(VertexAnimationCard.Info(Shot()) is { EitherWay: false, Unsure: false } changed && changed.Layout == turned.ToString(), "a layout of the author is taken");
        Refuses("no layout", () => Layout("sideways"));
        Require(graph.History.Undo() && VertexAnimationCard.Info(Shot())!.Layout == info.Layout, "undo brings the layout back with its frames");
        card = graph.Nodes.Single(node => node.Id == card.Id);
        // A changed texture is told.
        var text = LocalizationService.Shared.Get("VertexAnimation.Changed");
        Require(!graph.VertexAnimationStatus(card).Contains(text, StringComparison.Ordinal), "unchanged textures");
        File.WriteAllBytes(places, Exr(4, 2, (x, y) => new(-mesh.Position(x).X, mesh.Position(x).Y + y * 2, mesh.Position(x).Z, 1), new(2)));
        File.SetLastWriteTimeUtc(places, DateTime.UtcNow.AddMinutes(1));
        Require(graph.VertexAnimationStatus(card).Contains(text, StringComparison.Ordinal), "a changed texture is told");
        await graph.ReadVertexAnimationAsync(card);
        Require(Math.Abs(VertexAnimationCard.Info(Shot())!.Size[1] - 4) < 0.01f, "read again");
    }
}
