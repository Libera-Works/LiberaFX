using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Tests;

// #115 stage 2: faces that a fan would fill wrongly, and the named values of a PLY as attributes.
internal static partial class PointFileTests
{
    // ---- faces ----

    // A square with a square hole: the outline goes in to the hole and out again through the same two points.
    internal static readonly (double X, double Y)[] Ring = [(0, 0), (4, 0), (4, 4), (0, 4), (0, 0), (1, 1), (1, 3), (3, 3), (3, 1), (1, 1)];

    internal static string FaceObj((double X, double Y)[] corners, Func<double, double, string>? place = null)
    {
        place ??= (x, y) => string.Create(CultureInfo.InvariantCulture, $"{x:R} {y:R} 0");
        return string.Concat(corners.Select(corner => $"v {place(corner.X, corner.Y)}\n")) + "f " + string.Join(' ', Enumerable.Range(1, corners.Length)) + "\n";
    }

    private static void Faces()
    {
        var random = new Random(115);
        var shapes = new Dictionary<string, (double X, double Y)[]>
        {
            ["a square"] = [(0, 0), (1, 0), (1, 1), (0, 1)],
            ["an arrow"] = [(0, 0), (2, 1), (0, 2), (.5, 1)],
            ["a U"] = [(0, 0), (3, 0), (3, 3), (2, 3), (2, 1), (1, 1), (1, 3), (0, 3)],
            ["a U with corners on its sides"] = [(0, 0), (1, 0), (2, 0), (3, 0), (3, 1), (3, 3), (2, 3), (2, 2), (2, 1), (1.5, 1), (1, 1), (1, 3), (0, 3), (0, 1)],
            ["a square with a hole"] = Ring,
            ["a comb"] = [(0, 0), (40, 0), .. Enumerable.Range(0, 20).SelectMany(tooth => ((double, double)[])[(40 - tooth * 2, 5), (39 - tooth * 2, 5), (39 - tooth * 2, 1), (38 - tooth * 2, 1)])],
            ["a corner twice"] = [(0, 0), (2, 0), (2, 0), (2, 2), (1, .5), (0, 2)]
        };
        for (var i = 0; i < 40; i++)
        {
            var count = random.Next(5, 60);
            shapes["a random star " + i] = [.. Enumerable.Range(0, count).Select(corner =>
            {
                var (angle, radius) = (corner * Math.Tau / count, random.NextDouble() + .05);
                return (Math.Cos(angle) * radius, Math.Sin(angle) * radius);
            })];
        }
        // Each way a face can lie, from each of its corners, seen from both sides.
        var places = new Func<double, double, string>[] { (x, y) => FormattableString.Invariant($"{x:R} {y:R} 0"), (x, y) => FormattableString.Invariant($"{y:R} 7 {x:R}"),
            (x, y) => FormattableString.Invariant($"{100 + x + y:R} {x - y:R} {x + 2 * y:R}") };
        var tried = 0;
        foreach (var (name, shape) in shapes)
            for (var first = 0; first < shape.Length; first++)
                foreach (var back in (bool[])[false, true])
                {
                    var corners = shape[first..].Concat(shape[..first]).ToArray();
                    if (back) Array.Reverse(corners);
                    var data = ObjFile.Read(Encoding.ASCII.GetBytes(FaceObj(corners, places[tried++ % places.Length])));
                    Require(data.UnsureFaces == 0 && data.Triangles.Length == (corners.Length - 2) * 3, $"{name} from corner {first}: cut for sure.");
                    // Triangles that turn like their face cover it exactly once: their areas, each above zero, are together that of the face.
                    var whole = corners.Select((corner, i) => (A: corner, B: corners[(i + 1) % corners.Length])).Sum(side => side.A.X * side.B.Y - side.A.Y * side.B.X);
                    var sum = 0d;
                    for (var i = 0; i < data.Triangles.Length; i += 3)
                    {
                        var (a, b, c) = (corners[data.Triangles[i]], corners[data.Triangles[i + 1]], corners[data.Triangles[i + 2]]);
                        var area = ((b.X - a.X) * (c.Y - a.Y) - (b.Y - a.Y) * (c.X - a.X)) * Math.Sign(whole);
                        Require(area > -1e-9, $"{name} from corner {first}, back {back}: a triangle lies outside.");
                        sum += area;
                    }
                    Require(Near(sum, Math.Abs(whole), 1e-9), $"{name} from corner {first}: the whole face is covered.");
                }

        // The same cut for a PLY, also when its faces stand before its points.
        const string points = "element vertex 4\nproperty float x\nproperty float y\nproperty float z\n", faces = "element face 2\nproperty list uchar int vertex_indices\n";
        var after = PlyFile.Read(Encoding.ASCII.GetBytes("ply\nformat ascii 1.0\n" + points + faces + "end_header\n0 0 0 2 1 0 0 2 0 .5 1 0\n4 0 1 2 3\n3 0 1 2\n"));
        var before = PlyFile.Read(Encoding.ASCII.GetBytes("ply\nformat ascii 1.0\n" + faces + points + "end_header\n4 0 1 2 3\n3 0 1 2\n0 0 0 2 1 0 0 2 0 .5 1 0\n"));
        Require(after.UnsureFaces == 0 && after.Triangles.Length == 9 && after.Triangles[..6].Chunk(3).All(corner => corner.Contains(1) && corner.Contains(3)) &&
            after.Triangles[6..].SequenceEqual([0, 1, 2]) && before.Triangles.SequenceEqual(after.Triangles), "An arrow is cut from its point to its notch.");

        // Sides that cross: the file is read, and the card can say that this face is not sure.
        Require(ObjFile.Read(Encoding.ASCII.GetBytes(FaceObj([(0, 0), (1, 1), (1, 0), (0, 1)]))) is { UnsureFaces: 1, Triangles.Length: 6 }, "A bow is not sure.");
        Require(ObjFile.Read(Encoding.ASCII.GetBytes(FaceObj([.. Enumerable.Range(0, 5).Select(i => (Math.Cos(i * 2 * Math.Tau / 5), Math.Sin(i * 2 * Math.Tau / 5)))]))).UnsureFaces == 1, "A star drawn in one line is not sure.");
        Require(ObjFile.Read("v 0 0 0\nv 1 0 0\nv 2 0 0\nv 3 0 0\nf 1 2 3 4\n"u8) is { UnsureFaces: 0 }, "A face without an area hides nothing.");

        // A face of a damaged file can have any number of corners: the work has an end.
        var watch = Stopwatch.StartNew();
        var zigzag = ObjFile.Read(Encoding.ASCII.GetBytes(FaceObj([.. Enumerable.Range(0, 100_000).Select(i => (random.NextDouble(), random.NextDouble()))])));
        Require(zigzag.UnsureFaces == 1 && watch.Elapsed < TimeSpan.FromSeconds(20), $"A face of 100,000 crossing corners took {watch.Elapsed}.");
    }

    // ---- values ----

    // Three points with a value of each kind: one number, three, four, a list between them, and names that cannot stay as they are.
    internal static byte[] ValuesPly() => Encoding.ASCII.GetBytes("ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\n" +
        "property ushort intensity\nproperty list uchar int seen_by\nproperty float vx\nproperty float vy\nproperty float vz\nproperty float turn_x\nproperty float turn_y\nproperty float turn_z\nproperty float turn_w\n" +
        "property float size\nproperty uchar 2nd-class\nproperty uchar Color\nproperty float lone_x\nend_header\n" +
        "0 0 0 7 2 1 2 1 2 3 .1 .2 .3 .9 10 1 4 .5\n1 0 0 8 0 4 5 6 .4 .5 .6 .7 20 2 5 .25\n0 0 1 nan 1 9 7 8 9 0 0 0 1 30 3 6 .125\n");

    internal static readonly PointFileSettings ValueSettings = PointFileSettings.Usual("v.ply") with
        { MetresPerUnit = .1, Values = "intensity=intensity\nVelocity=v\nRotation=turn\nRadius=size\nplain=lone_x" };

    private static void Values()
    {
        var data = PlyFile.Read(ValuesPly(), new HashSet<string> { "v" });
        Require(string.Join(' ', data.Values.Select(value => value.Name + ":" + value.Width)) == "intensity:1 v:3 turn:4 size:1 2nd-class:1 Color:1 lone_x:1" && data.Unread.SequenceEqual(["seen_by"]),
            "Numbers that belong together are one value; a list is none.");
        Require(data.Values.All(value => value.Numbers is not null == (value.Name == "v")) && data.Values[1].Numbers!.SequenceEqual([1f, 2, 3, 4, 5, 6, 7, 8, 9]), "Only what was asked for is kept.");

        // Up +Z, front -Y, right-handed: right is -x of the file. Lengths are tenths; a turn goes the other way around in a mirrored space.
        var result = PointFileImport.Import("v.ply", ValuesPly(), ValueSettings);
        var columns = BakeFile.Read(result.Bytes).Columns;
        float[] Column(string name) => columns.Single(column => column.Name == name).Values;
        Require(columns.Select(column => column.Name).SequenceEqual(["intensity", "Velocity", "Rotation", "Radius", "plain"]) && Column("intensity").SequenceEqual([7f, 8, 0]) && Column("plain").SequenceEqual([.5f, .25f, .125f]),
            "A value is taken as it is; one that is no number is 0.");
        Require(Column("Velocity")[..3].Zip([-.1, .3, -.2]).All(pair => Near(pair.First, pair.Second)) && Column("Rotation")[..4].Zip([.1, -.3, .2, .9]).All(pair => Near(pair.First, pair.Second)) &&
            Near(Column("Radius")[1], 2), "Velocity, Rotation and Radius turn with the axes and scale with the unit.");
        // A turn that takes one direction of the file to another one does the same with the directions of the effect.
        TurnsAlike(ValueSettings);
        TurnsAlike(ValueSettings with { Mirror = true });
        TurnsAlike(ValueSettings with { Up = -1, Front = 2 });

        // A cloud that is thinned takes the values of the points that stay.
        var many = new StringBuilder("ply\nformat ascii 1.0\nelement vertex 1000\nproperty float x\nproperty float y\nproperty float z\nproperty float number\nend_header\n");
        for (var i = 0; i < 1000; i++) many.Append(CultureInfo.InvariantCulture, $"0 0 {i} {i}\n");
        var thin = BakeFile.Read(PointFileImport.Import("m.ply", Encoding.ASCII.GetBytes(many.ToString()), PointFileSettings.Usual("m.ply") with { MostPoints = 10, Values = "number" }).Bytes);
        Require(thin.Columns.Single().Values.SequenceEqual(thin.Values.Chunk(12).Select(row => row[1])), "The values stay with their points.");

        // The names.
        Require(PointFilePick.NameFor("2nd-class", 1, []) == "_2nd_class" && PointFilePick.NameFor("Color", 1, []) == "Color_" && PointFilePick.NameFor("Velocity", 1, []) == "Velocity_" &&
            PointFilePick.NameFor("Velocity", 3, []) == "Velocity" && PointFilePick.NameFor("a", 1, ["a", "a_"]) == "a__", "A name that cannot be is changed, never refused.");
        var picks = PointFilePick.Parse(" a = x \n\nintensity\n");
        Require(picks.SequenceEqual([new("a", "x"), new("intensity", "intensity")]) && PointFilePick.Parse(PointFilePick.Text(picks)).SequenceEqual(picks), "A choice reads back.");
        foreach (var (text, message) in new[]
        {
            ("Color=intensity", "is a built-in attribute"), ("a b=intensity", "cannot be the name of an attribute"), ("a=intensity\na=size", "Give each its own"), ("a=size\nb=size", "is chosen twice"),
            ("a=", "needs the name of a value"), ("a=nothing", "has no value 'nothing'"), ("Velocity=size", "has 3 numbers here"), (string.Join('\n', Enumerable.Range(0, 17).Select(i => $"a{i}=b{i}")), "17 values are chosen")
        }) Expect(() => PointFileImport.Import("v.ply", ValuesPly(), ValueSettings with { Values = text }), message);

        static void TurnsAlike(PointFileSettings settings)
        {
            var axes = settings.Axes();
            double[] Effect(double[] file, double scale) => [.. axes.Select(axis => file[Math.Abs(axis) - 1] * Math.Sign(axis) * scale)];
            double[] turn = [.1, .2, .3, .9], from = [.3, -.7, .4];
            var row = BakeFile.Read(PointFileImport.Import("v.ply", ValuesPly(), settings).Bytes).Columns.Single(column => column.Name == "Rotation").Values[..4].Select(value => (double)value).ToArray();
            Require(Turned(row, Effect(from, 1)).Zip(Effect(Turned(turn, from), 1)).All(pair => Near(pair.First, pair.Second)), "A turn of the file is the same turn in the effect: " + settings.Describe());
        }
        // The turn of a quaternion of any length, times its length squared.
        static double[] Turned(double[] q, double[] v)
        {
            double[] Cross(double[] a, double[] b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
            var dot = q[0] * v[0] + q[1] * v[1] + q[2] * v[2];
            var square = q[3] * q[3] - q[0] * q[0] - q[1] * q[1] - q[2] * q[2];
            var cross = Cross(q, v);
            return [.. Enumerable.Range(0, 3).Select(lane => 2 * dot * q[lane] + square * v[lane] + 2 * q[3] * cross[lane])];
        }
    }

    private static async Task ChooseValues()
    {
        var folder = Folder();
        try
        {
            var (graph, card, undo) = Open(folder);
            File.WriteAllBytes(Path.Combine(folder, "v.ply"), ValuesPly());
            File.WriteAllBytes(Path.Combine(folder, "plain.ply"), Cloud(3, i => (0, 0, i)));
            var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
            graph.SelectNode(card);
            await pane.ReadPointFileAsync(Path.Combine(folder, "v.ply"));
            PointFileValueRow Row(string value) => pane.PointFileValues.Single(row => row.Value == value);
            Require(pane.HasPointFileValues && pane.PointFileValues.Count == 7 && pane.PointFileValues.All(row => !row.IsRead) && Points(Shot(graph, card)).Columns.Count == 0 && Row("turn").Type == "Float4", "A new file offers its values and takes none.");
            Require(ReferenceEquals(pane.PointFileValues, pane.PointFileValues), "The list stays the same while nothing changes.");

            await pane.ChoosePointFileValueAsync(Row("size"), "");
            await pane.ChoosePointFileValueAsync(Row("intensity"), "");
            await Row("size").RenameAsync("Place");
            Require(Points(Shot(graph, card)).Columns.Select(column => column.Name).SequenceEqual(["intensity", "Place"]) && graph.PointAttributeColumnList().Select(column => column.Name).SequenceEqual(["intensity", "Place"]),
                "Ticked values are attributes, in the order of the file, and Read Point Attribute offers them.");
            await Row("size").RenameAsync("intensity");
            Require(Row("size").Attribute == "Place", "A name that another value has is refused, and the row shows the old one.");
            await Row("size").RenameAsync(" ");
            Require(Row("size").Attribute == "size", "An empty name is the value's own.");
            await pane.ChoosePointFileValueAsync(Row("size"), null);
            Require(undo.Undo() && undo.Undo() && Points(Shot(graph, card)).Columns.Any(column => column.Name == "Place"), "Each choice is one step to undo.");

            // Another file keeps the values that it has too; the same file must still have them.
            card = graph.Nodes.Single(node => node.Id == card.Id);
            await graph.ReadPointFileAsync(card, new(Path.Combine(folder, "plain.ply")));
            Require(Points(Shot(graph, card)).Columns.Count == 0 && PointFileCard.ReadSettings(Shot(graph, card)).Values.Length == 0, "Another file without the values is read without them.");
            Require(undo.Undo(), "Back to the first file.");
            card = graph.Nodes.Single(node => node.Id == card.Id);
            File.WriteAllBytes(Path.Combine(folder, "v.ply"), Cloud(3, i => (0, 0, i)));
            await Refuse(() => graph.ReadPointFileAsync(card), "has no value 'intensity'");
            Require(Points(Shot(graph, card)).Columns.Count == 2, "A file that lost its values changes nothing.");
            File.WriteAllBytes(Path.Combine(folder, "v.ply"), ValuesPly());

            // MCP: the answer lists the values, the choice is given whole.
            var active = new ActiveGraphProvider(graph);
            using var answer = JsonDocument.Parse(await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), values: ["intensity", "Flow=v"]));
            var flow = answer.RootElement.GetProperty("values").EnumerateArray().Single(value => value.GetProperty("name").GetString() == "v");
            Require(flow.GetProperty("type").GetString() == "Float3" && flow.GetProperty("attribute").GetString() == "Flow", "The tool names each value, its type and its attribute.");
            await Refuse(() => LiberaFxMcpTools.PointFile(active, card.Id.ToString(), values: ["Velocity=size"]), "has 3 numbers here");
            await LiberaFxMcpTools.PointFile(active, card.Id.ToString(), values: []);
            Require(Points(Shot(graph, card)).Columns.Count == 0, "An empty list takes none.");
        }
        finally { Directory.Delete(folder, true); }
        ParticlesReadValues();
    }

    // The game: particles stand where a value of the file says, and a value that nothing reads is not in the package.
    private static void ParticlesReadValues()
    {
        var text = new StringBuilder("ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\nproperty float to_x\nproperty float to_y\nproperty float to_z\nproperty float unread\n" +
            "element face 1\nproperty list uchar int vertex_indices\nend_header\n0 0 0 10 0 0 77.125\n1 0 0 11 0 0 77.125\n0 0 1 10 1 0 77.125\n3 0 1 2\n");
        GraphSnapshot Graph(string values)
        {
            var settings = PointFileSettings.Usual("t.ply") with { Values = values };
            return PointSetCompilationTests.ReadPlace(WithCard(PointFileCard.With(PointFileCard.With(Definition(), "t.ply", settings), PointFileImport.Import("t.ply", Encoding.ASCII.GetBytes(text.ToString()), settings))));
        }
        byte[] Package(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var (one, two) = (Graph("Place=to"), Graph("Place=to\nunread=unread"));
        var number = BitConverter.GetBytes(77.125f);
        Require(Package(two).AsSpan().IndexOf(number) < 0 && Points(GraphLayers.Find(two, GraphLayer.Attribute)!.ChildGraph!.Nodes.Single(node => PointFileCard.Is(node.Kind))).Columns.Count == 2,
            "A value that nothing reads stays in the project.");
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var born = Particles(library, one, 0);
            Require(born.Count == 256 && born.All(item => item.Lanes[0] is > 9.999 and < 11.001 && item.Lanes[1] is > -.001 and < 1.001) && born.Max(item => item.Lanes[1]) > .8, "Particles are born where the value of the file says.");
        }
        finally { NativeLibrary.Free(library); }
    }
}
