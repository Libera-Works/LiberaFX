using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    // #111 SDF Field (docs/design/sdf.md): the shape chain, the package, native samples against the C# twin,
    // the shape and mesh bakes, and playing a bake back.
    public static void Sdf()
    {
        static bool Close(double value, double expected, double tolerance = 1e-4) => Math.Abs(value - expected) <= tolerance;
        foreach (var kind in new[] { WorldFieldTable.SdfKind, WorldFieldTable.SdfShapeKind })
            Require(Definition(kind).Layers.SequenceEqual(["field", "localField"]) && Definition(kind).Parameters.All(item => item.DisplayNameKey is not null),
                $"{kind} lives in the Field Graph with named parameters.");
        Require(Definition(WorldFieldTable.SdfKind).OutputPorts!.Single().PortType == "Field" &&
            Definition(WorldFieldTable.SdfShapeKind).OutputPorts!.Single().PortType == "SdfShape", "SDF Field outputs a Field; SDF Shape outputs a shape.");

        // A unit ball with a box (rotated 90° about Z) smoothly cut out of its top.
        var ball = SdfShape(("primitive", 0d), ("size", new[] { 1d, 0, 0 }));
        var cut = SdfShape(("primitive", 1d), ("operation", 4d), ("smooth", .1), ("center", new[] { 0d, 1, 0 }),
            ("rotation", new[] { 0d, 0, 90 }), ("size", new[] { .5, .25, .5 }));
        var surface = Kind(WorldFieldTable.SdfKind, "Surface", ("radius", 2d), ("strength", 3d), ("forceMode", 0d));
        var fields = Fields([ball, cut, surface], new(ball.Id, cut.Id, "previous", "shape"), new(cut.Id, surface.Id, "shapes", "shape"));
        var table = WorldFieldTable.Extract(fields);
        Require(table.Find("Surface") >= 0, $"The SDF Field is a row: {string.Join(", ", table.Fields.Select(item => item.Name + ":" + item.Kind))}; nodes {string.Join(", ", GraphLayers.Find(fields, GraphLayer.Field)!.ChildGraph!.Nodes.Select(item => item.Kind.Value))}.");
        var row = table.Fields[table.Find("Surface")];
        var shapes = row.Sdf!.Shapes;
        Require(row.Kind == WorldFieldKind.Sdf && shapes.Count == 2 && shapes[0].Primitive == WorldFieldSdfPrimitive.Sphere &&
            shapes[1].Operation == WorldFieldSdfOperation.SmoothSubtract && Close(shapes[1].Rotation.Z, Math.Sqrt(.5), 1e-9) && Close(shapes[1].Rotation.W, Math.Sqrt(.5), 1e-9),
            "The SDF Shape chain compiles first shape first, rotation as a quaternion.");
        var q = WorldFieldTable.Quaternion(30, 40, 50);
        Require(Close(q.X * q.X + q.Y * q.Y + q.Z * q.Z + q.W * q.W, 1, 1e-12), "Euler rotations become unit quaternions.");
        Expect(() => WorldFieldTable.Extract(Fields([Kind(WorldFieldTable.SdfKind, "Empty")])), "needs an SDF Shape wired to Shapes");
        Expect(() => WorldFieldTable.Extract(Fields([ball, cut, surface], new(ball.Id, cut.Id, "previous", "shape"), new(cut.Id, ball.Id, "previous", "shape"),
            new(cut.Id, surface.Id, "shapes", "shape"))), "chain loops");
        Expect(() => WorldFieldTable.Extract(Fields([Kind(WorldFieldTable.SdfKind, "B", ("source", 1d))])), "plays baked data but has none");

        // Native samples (CPU particles' World Field) match the C# twin used by the bake.
        var lanes = new (string, string?)[] { ("direction", "x"), ("direction", "y"), ("distance", null), ("inside", null) };
        var live = Reader("Leaf", fields, "Surface", lanes);
        var native = PreviewNativeLibrary.ResolveLibraryPath();
        double[] points = [2, 0, 0, 0, 0, 0, 0, 1.6, 0, .3, -.4, 1.2, -1.5, .5, .2];
        var samples = FieldSampler.Sample(live, "Surface", 0, points, native);
        for (var i = 0; i < points.Length / 3; ++i)
        {
            var expected = SdfBaker.ShapesDistance(shapes, points[i * 3], points[i * 3 + 1], points[i * 3 + 2]);
            Require(Close(samples[i * 8 + 4], expected, 1e-6), $"Native SDF distance {samples[i * 8 + 4]} = C# {expected} at point {i}.");
        }
        Require(Close(samples[4], 1) && Close(samples[5], 1) && Close(samples[3], .5) && Close(samples[0], 1.5) &&
            Close(samples[8 + 4], -.5) && samples[16 + 4] > 0,
            $"Distance, normal, influence and Repel force: {string.Join(", ", samples.Take(8))}; the cut reaches the centre ({samples[12]}) and opens the top ({samples[20]}).");

        // Bake the shapes into a grid, play it back: the same distances within a cell.
        var node = FieldBaker.FindFieldNode(live, "Surface") ?? GraphLayers.Find(live, GraphLayer.Field)!.ChildGraph!.Nodes.Single(item => item.Id == surface.Id);
        node = node with { Parameters = [.. node.Parameters!, Parameter("bakeResolution", "int", 40)] };
        live = ReplaceNode(live, node);
        var grid = SdfBaker.Bake(live, node, null);
        var data = BakeFile.Read(grid);
        Require(data.Header.Kind == BakeFile.BakeKind.Sdf && data.Header.Channels == 1 && data.Header.Dims.Max() == 40 &&
            data.Header.Dims.All(axis => axis <= 64), $"The SDF bake is a one-channel grid: {string.Join("×", data.Header.Dims)}.");
        Require(SdfBaker.Bake(live, node, null).AsSpan().SequenceEqual(grid), "Baking again gives the same bytes.");
        var bakedNode = node with { Parameters = SdfBaker.BakedParameters(node, grid) };
        var playback = ReplaceNode(live, bakedNode);
        Require(!SdfBaker.IsStale(playback, bakedNode, null), "A fresh bake is not out of date.");
        Require(WorldFieldTable.Extract(playback).Fields.Single(item => item.Name == "Surface").Sdf!.Source == WorldFieldSdfSource.Baked,
            "Bake turns the Source to Baked.");
        var cell = data.Header.BoxSize[0] / data.Header.Dims[0];
        var replayed = FieldSampler.Sample(playback, "Surface", 0, points, native);
        for (var i = 0; i < points.Length / 3; ++i)
            Require(Close(replayed[i * 8 + 4], samples[i * 8 + 4], cell), $"Baked distance {replayed[i * 8 + 4]} ≈ live {samples[i * 8 + 4]} at point {i} (cell {cell}).");
        var far = FieldSampler.Sample(playback, "Surface", 0, [20, 0, 0], native);
        Require(Close(far[4], 19, cell), $"Outside the baked box the distance keeps growing: {far[4]}.");
        var moved = cut with { Parameters = [.. cut.Parameters!.Where(item => item.Id != "size"), Parameter("size", "vector3", new[] { .6, .25, .5 })] };
        Require(SdfBaker.IsStale(ReplaceNode(playback, moved), bakedNode, null), "Editing a shape makes the bake out of date.");
        Require(WorldFieldTable.Extract(ReplaceNode(playback, bakedNode with { Parameters = SdfBaker.BakedParameters(bakedNode, null) }))
            .Fields.Single(item => item.Name == "Surface").Sdf!.Source == WorldFieldSdfSource.Shapes, "Clearing the bake goes back to the shapes.");
        Expect(() => SdfBaker.BakeShapes([new WorldFieldSdfShape(WorldFieldSdfOperation.Union, WorldFieldSdfPrimitive.Plane, 0, (0, 0, 0), (0, 0, 0, 1), (0, 0, 0))],
            8, 1, new byte[32]), "A Plane has no edge");

        // A mesh bake: a unit cube from an OBJ (quads fan into triangles), signed inside.
        const string cube = "v -.5 -.5 -.5\nv .5 -.5 -.5\nv .5 .5 -.5\nv -.5 .5 -.5\nv -.5 -.5 .5\nv .5 -.5 .5\nv .5 .5 .5\nv -.5 .5 .5\n" +
            "f 1 4 3 2\nf 5 6 7 8\nf 1 2 6 5\nf 2 3 7 6\nf 3 4 8 7\nf 4 1 5 8\n";
        // The numbers as an effect has them: a left-handed file, so nothing is mirrored.
        var plain = new PointFileSettings(2, 3, Mirror: true);
        SdfBaker.Mesh Obj(string text, PointFileSettings settings) => SdfBaker.ReadMesh(PointFiles.Read("m.obj", global::System.Text.Encoding.UTF8.GetBytes(text)), settings);
        var mesh = Obj(cube, plain);
        Require(mesh.Triangles.Count == 12, "OBJ quads fan into triangles.");
        var cubeGrid = BakeFile.Read(SdfBaker.BakeMesh(mesh, 32, .5, new byte[32]));
        double Grid(double x, double y, double z)
        {
            var h = cubeGrid.Header;
            var c = h.BoxSize[0] / h.Dims[0];
            int Index(double value, int axis) => Math.Clamp((int)Math.Floor((value - h.BoxMin[axis]) / c), 0, h.Dims[axis] - 1);
            return cubeGrid.Values[(Index(z, 2) * h.Dims[1] + Index(y, 1)) * h.Dims[0] + Index(x, 0)];
        }
        var meshCell = cubeGrid.Header.BoxSize[0] / cubeGrid.Header.Dims[0];
        Require(Close(Grid(0, 0, 0), -.5, meshCell) && Close(Grid(.9, 0, 0), .4, meshCell) && Close(Grid(.8, .8, 0), Math.Sqrt(.18), meshCell),
            $"The mesh bake is the signed distance to the cube: centre {Grid(0, 0, 0)}, side {Grid(.9, 0, 0)}, edge {Grid(.8, .8, 0)}.");
        Expect(() => Obj("v 0 0 0\nf 1 2 3\n", plain), "not defined yet");
        Expect(() => Obj("v 0 0 0\n", plain), "no faces");
        MeshSettings(ReplaceNode(playback, cut));
    }

    // #115: the mesh file of an SDF Field stands where the points of the same file stand.
    private static void MeshSettings(GraphSnapshot root)
    {
        static bool Close(double value, double expected, double tolerance) => Math.Abs(value - expected) <= tolerance;
        const string wedge = "v 1 0 0\nv 3 0 0\nv 1 2 0\nv 1 0 5\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
        var folder = Path.Combine(Path.GetTempPath(), "liberafx-sdf-mesh-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        try
        {
            var bytes = global::System.Text.Encoding.UTF8.GetBytes(wedge);
            File.WriteAllBytes(Path.Combine(folder, "wedge.obj"), bytes);
            var node = Node(WorldFieldTable.SdfKind) with { Parameters = [Parameter("fieldName", "string", "Wedge"), Parameter("bakeMesh", "string", "wedge.obj"), Parameter("radius", "float", .1)] };
            GraphNodeSnapshot With(params (string Id, string Type, object Value)[] values) => node with { Parameters = [.. node.Parameters!, .. values.Select(value => Parameter(value.Id, value.Type, value.Value))] };
            foreach (var (settings, card) in new[]
            {
                (new PointFileSettings(2, 3), node), (new PointFileSettings(3, -2, .5), With(("bakeMeshUp", "string", "+z"), ("bakeMeshFront", "string", "-y"), ("bakeMeshUnit", "float", .5))),
                (new PointFileSettings(-1, 2, 1, true), With(("bakeMeshUp", "string", "-x"), ("bakeMeshFront", "string", "+y"), ("bakeMeshMirror", "bool", true)))
            })
            {
                Require(SdfBaker.MeshSettings(card) == settings, "The node says the axes of its file.");
                var points = BakeFile.Read(PointFileImport.Import("wedge.obj", bytes, settings).Bytes);
                var mesh = SdfBaker.ReadMesh(PointFiles.Read("wedge.obj", bytes), settings);
                Require(mesh.Vertices.SelectMany(vertex => (float[])[(float)vertex.X, (float)vertex.Y, (float)vertex.Z]).SequenceEqual(points.Values.Chunk(12).SelectMany(row => row[..3])) &&
                    mesh.Triangles.SelectMany(corner => (uint[])[(uint)corner.A, (uint)corner.B, (uint)corner.C]).SequenceEqual(points.Indices), "The model of the bake and the points of a card are one.");
                var grid = BakeFile.Read(SdfBaker.Bake(root, card, folder));
                for (var lane = 0; lane < 3; lane++)
                    Require(Close(grid.Header.BoxMin[lane] + grid.Header.BoxSize[lane] / 2, points.Header.BoxMin[lane] + points.Header.BoxSize[lane] / 2, grid.Header.BoxSize.Max() / 16), "The grid lies around the points.");
            }
            Require(SdfBaker.SourceDescription(root, node, folder) != SdfBaker.SourceDescription(root, With(("bakeMeshUp", "string", "-y")), folder), "Another axis makes the bake out of date.");
            Expect(() => SdfBaker.Bake(root, With(("bakeMeshUp", "string", "+z")), folder), "two different axes");
        }
        finally { Directory.Delete(folder, true); }
    }

    private static GraphNodeSnapshot SdfShape(params (string Id, object Value)[] values)
    {
        var parameters = values.Select(item => item.Value switch
        {
            double[] vector => Parameter(item.Id, "vector3", vector),
            _ => Parameter(item.Id, "float", item.Value)
        }).ToArray();
        return Node(WorldFieldTable.SdfShapeKind) with { Parameters = parameters };
    }
}
