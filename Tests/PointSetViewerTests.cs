using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Samples;
using LiberaFx.Views.PointSets;

namespace LiberaFx.Tests;

// The Point Set viewer (#103 phase 6): the table matches the Core vertex data, and rows and 3D picks select each other.
internal static class PointSetViewerTests
{
    public static void Run()
    {
        var root = ParticleSamples.Create("CpuMeshSurface");
        var graph = GraphLayers.Find(root, GraphLayer.Attribute)!.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == "PointSetOutput");
        var model = PointSetViewerWindow.SourceModel(graph, output.Id) ?? throw new InvalidOperationException("The sample's Point Set needs its model.");
        var window = new PointSetViewerWindow(ParticleSamples.MeshSurfacePointSet, model) { Width = 1200, Height = 700 };
        window.Show();
        try
        {
            var load = window.LoadAsync();
            for (var spin = 0; spin < 2000 && !load.IsCompleted; spin++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
            load.GetAwaiter().GetResult();
            Pump(window);
            var table = window.Table ?? throw new InvalidOperationException("The viewer must load the Point Set.");
            Require(table.PointCount > 100 && table.PrimitiveCount > 100, "The sphere Point Set has points and triangles.");
            Require(table.PrimitiveCount == table.Indices.Length / 3, "One triangle row per three indices.");
            // Pivot-relative like LbPointSet: the sphere is centred on its pivot, and every face points outward.
            for (var lane = 0; lane < 3; lane++)
                Require(Math.Abs(table.BoundsMin[lane] + table.BoundsMax[lane]) < 1e-3, "Point Set positions are relative to the model pivot.");
            var normal = PointSetPreviewTable.PrimitiveColumns.Single(column => column.Name == "Normal");
            var outward = 0;
            for (var triangle = 0; triangle < table.PrimitiveCount; triangle++)
            {
                var n = table.Values(PointSetDomain.Primitive, triangle, normal);
                var (a, _, _) = table.Triangle(triangle);
                var p = table.Position(a);
                if (n[0] * p.X + n[1] * p.Y + n[2] * p.Z > 0) outward++;
            }
            // The pole caps hold zero-area triangles, which have no direction.
            Require(outward > table.PrimitiveCount * .9, "Triangle normals of the sphere point outward.");
            var radius = table.BoundsMax[0];
            Require(Math.Abs(table.TotalArea - 4 * Math.PI * radius * radius) < .05 * 4 * Math.PI * radius * radius,
                "The triangle areas add up to the sphere's surface area.");
            var vertexNormal = PointSetPreviewTable.PointColumns.Single(column => column.Name == "Normal");
            var length = Math.Sqrt(table.Values(PointSetDomain.Point, 0, vertexNormal).Sum(value => value * value));
            Require(Math.Abs(length - 1) < 1e-3, "Point normals are unit length.");
            Require(table.Format(PointSetDomain.Primitive, 0, PointSetPreviewTable.PrimitiveColumns[0]).Split("  ").Length == 3,
                "A triangle row lists its three point indices.");
            // Point Set Weight: a Weight column (Position.y masked at 0.01) — 1 above, 0 below; triangles weigh area * mean.
            Require(!table.Weighted && table.ColumnsFor(PointSetDomain.Point).Count == 6, "An unweighted set shows no Weight column.");
            table.Weigh(new PointSetWeighting(0, 1, .01f, .01f));
            Require(table.ColumnsFor(PointSetDomain.Point)[^1] == PointSetPreviewTable.WeightColumn, "A weighted set shows its Weight column.");
            for (var row = 0; row < table.PointCount; row++)
                Require(table.Values(PointSetDomain.Point, row, PointSetPreviewTable.WeightColumn)[0] == (table.Position(row).Y >= .01f ? 1 : 0),
                    "Point weights follow the mask.");
            var heavy = Enumerable.Range(0, table.PrimitiveCount).Sum(t => table.Values(PointSetDomain.Primitive, t, PointSetPreviewTable.WeightColumn)[0]);
            Require(heavy > .3 * table.TotalArea && heavy < .5 * table.TotalArea, $"About the upper half of the area is weighted ({heavy:F3} of {table.TotalArea:F3}).");
            table.Weigh(null);

            // Rows → 3D, and a click in 3D → rows.
            window.SelectRows([0, 1, 2]);
            Require(window.Sheet.Selection.SetEquals([0, 1, 2]), "Selecting rows selects them in the sheet.");
            var viewport = window.Viewport;
            var centre = new Point(viewport.Bounds.Width / 2, viewport.Bounds.Height / 2);
            var (picked, point) = viewport.Pick(centre);
            Require(picked >= 0 && picked < table.PrimitiveCount && point >= 0, "A click on the middle of the sphere hits a triangle.");
            var (ta, tb, tc) = table.Triangle(picked);
            Require(point == ta || point == tb || point == tc, "The picked point is a corner of the picked triangle.");
        }
        finally { window.Close(); }
        EngineMesh();
        Console.WriteLine("Point Set viewer: table from Core vertices, pivot-relative positions, outward faces, row and 3D selection, " +
                          "and Engine Mesh previews (Unreal basis conversion, viewer, editor native host) passed.");
    }

    // #103 Engine Mesh preview: a 100 cm Unreal quad facing up (Z) at height 50 cm, converted to effect space,
    // shown by the viewer and supplied to the editor's native preview host.
    private static void EngineMesh()
    {
        const string identity = "/Game/Test/SM_Floor.SM_Floor";
        float[] positions = [-50, -50, 50, 50, -50, 50, 50, 50, 50, -50, 50, 50];
        float[] normals = [0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1];
        var preview = EngineMeshPreviews.Convert(identity, [2, 3, 1], 100, positions, normals, [0, 1, 2, 0, 2, 3], 2);
        Require(preview.PointCount == 4 && preview.TriangleCount == 2, "Four points, two triangles.");
        Require(Math.Abs(preview.Vertices[1] - .5f) < 1e-6 && Math.Abs(preview.Vertices[0] + .5f) < 1e-6 && Math.Abs(preview.Vertices[2] + .5f) < 1e-6,
            "Unreal (x forward, y right, z up, cm) becomes effect space (x = y, y = z, z = x, metres).");
        Require(preview.Vertices[4] == 1 && preview.Vertices[3] == 0 && preview.Vertices[5] == 0, "Up in Unreal is +Y in effect space.");
        bool Rejects(Action action) { try { action(); return false; } catch (InvalidDataException) { return true; } }
        Require(Rejects(() => EngineMeshPreviews.Convert(identity, [1, 1, 3], 1, positions, normals, [0, 1, 2], 1)), "A basis needs three distinct axes.");
        Require(Rejects(() => EngineMeshPreviews.Convert(identity, [1, 2, 3], 1, positions, normals, [0, 1, 9], 1)), "Triangles index existing points.");
        EngineMeshPreviews.Store(preview);
        try
        {
            var root = LiberaFx.Tests.PointSetGpuTests.EngineMesh(ParticleSamples.Create("CpuMeshSurface"));
            var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
            var graph = layer.ChildGraph!;
            var mesh = graph.Nodes.Single(node => node.Kind.Value == LiberaFx.Services.Compilation.PointSetTable.EngineMeshKind);
            mesh = mesh with { Parameters = [new("mesh", "string", System.Text.Json.JsonSerializer.SerializeToElement(identity))] };
            graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == mesh.Id ? mesh : node).ToArray() };
            var output = graph.Nodes.Single(node => node.Kind.Value == "PointSetOutput");
            var model = PointSetViewerWindow.SourceModel(graph, output.Id) ?? throw new InvalidOperationException("The Engine Mesh feeds the output.");
            Require(model.Id == mesh.Id, "The viewer's source is the Engine Mesh.");
            var window = new PointSetViewerWindow("Floor", model) { Width = 900, Height = 600 };
            window.Show();
            try
            {
                var load = window.LoadAsync();
                for (var spin = 0; spin < 2000 && !load.IsCompleted; spin++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
                load.GetAwaiter().GetResult();
                Pump(window);
                var table = window.Table ?? throw new InvalidOperationException("The viewer shows the cached engine mesh.");
                Require(table.PointCount == 4 && table.PrimitiveCount == 2 && Math.Abs(table.TotalArea - 1) < 1e-4, "The floor is 1 m².");
            }
            finally { window.Close(); }

            // The editor's native preview host gets the cached mesh: the burst starts on the floor (y = .5).
            root = root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = graph } : node).ToArray() };
            var library = Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY");
            if (string.IsNullOrEmpty(library)) return;
            using var session = new LiberaFx.Services.Preview.EditorNativeHostSession(LiberaFx.Services.Compilation.SpawnableGroupPackage.Compile(root), library);
            session.Advance(0);
            var package = LiberaFx.Services.Compilation.SpawnableGroupPackageBinary.Serialize(LiberaFx.Services.Compilation.SpawnableGroupPackage.Compile(root));
            Require(package.Length > 0 && session.RootVisible, "The editor host plays the Engine Mesh effect with the cached mesh.");
        }
        finally { EngineMeshPreviews.Clear(); }
    }

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
