using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Samples;
using LiberaFx.Views.PointSets;

namespace LiberaFx.Tests;

// The Point Set viewer (#103 phase 6): the table matches the Core vertex data, and rows and 3D picks select each other.
internal static class PointSetViewerTests
{
    public static void Run()
    {
        var root = LiberaFx.Tests.MeshSurfaceFixture.Create();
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
        Curve();
        Console.WriteLine("Point Set viewer: table from Core vertices, pivot-relative positions, outward faces, row and 3D selection, " +
                          "Engine Mesh previews (Unreal basis conversion, viewer, editor native host) and Procedural Spline knot editing passed.");
    }

    // #105 Procedural Spline in the viewer: knots and segments from Core's evaluation, and knot edits (a typed value,
    // a drag in 3D, add and delete) written back as the node's knots, one undoable parameter change each.
    private static void Curve()
    {
        var root = PointSetGpuTests.Spline(LiberaFx.Tests.MeshSurfaceFixture.Create(), PointSetGpuTests.CircleKnots, closed: true);
        var graph = GraphLayers.Find(root, GraphLayer.Attribute)!.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == "PointSetOutput");
        var spline = PointSetViewerWindow.SourceModel(graph, output.Id) ?? throw new InvalidOperationException("The spline feeds the output.");
        Require(spline.Kind.Value == PointSetTable.ProceduralSplineKind, "The viewer's source is the Procedural Spline.");
        // The editor path: the viewer writes through the workspace, so every edit is one undo step.
        var undo = new LiberaFx.Models.Commands.UndoRedoManager();
        var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(undo);
        workspace.InitializeFromSnapshot(root);
        Require(workspace.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        var node = workspace.Nodes.Single(item => item.Id == spline.Id);
        var writes = new List<string>();
        void SetKnots(string knots)
        {
            writes.Add(knots);
            workspace.SetParameter(node, "knots", System.Text.Json.JsonSerializer.SerializeToElement(knots));
        }
        string NodeKnots() => workspace.CreateCurrentSnapshot().Nodes.Single(item => item.Id == spline.Id)
            .Parameters!.Single(parameter => parameter.Id == "knots").Value.GetString()!;
        var window = new PointSetViewerWindow("Ring", spline, setKnots: SetKnots) { Width = 1200, Height = 700 };
        window.Show();
        try
        {
            var load = window.LoadAsync();
            for (var spin = 0; spin < 2000 && !load.IsCompleted; spin++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
            load.GetAwaiter().GetResult();
            Pump(window);
            var curve = window.CurveTable ?? throw new InvalidOperationException("The viewer must evaluate the curve.");
            Require(curve.KnotCount == 8 && curve.SegmentCount == 8 && Math.Abs(curve.TotalLength - 12.5118885) < 1e-3,
                $"Eight knots, eight segments, the GPU fixture's length ({curve.TotalLength}).");
            Require(curve.ColumnsFor(PointSetDomain.Point).Select(column => column.Name).SequenceEqual(["Position", "Up", "Roll", "Scale", "U"]),
                "Catmull-Rom knots hide the handles.");
            var lengths = Enumerable.Range(0, curve.SegmentCount).Sum(segment => curve.Values(PointSetDomain.Primitive, segment, CurvePreviewTable.SegmentColumns[1])[0]);
            Require(Math.Abs(lengths - curve.TotalLength) < 1e-4 && curve.Values(PointSetDomain.Primitive, 7, CurvePreviewTable.SegmentColumns[0]).SequenceEqual([7d, 0d]),
                "Segment lengths add up, and the closing segment returns to knot 0.");
            Require(Math.Abs(curve.Values(PointSetDomain.Point, 4, CurvePreviewTable.UColumn)[0] - .5) < 1e-4, "Knot 4 is halfway round.");
            for (var segment = 0; segment < curve.SegmentCount; segment++)
                for (var step = 0; step <= CurvePreviewTable.Steps; step++)
                {
                    var s = curve.Sample(segment, step);
                    Require(Math.Abs(Math.Sqrt(s[0] * s[0] + s[2] * s[2]) - 2) < .03 && Math.Abs(s[4] - 1) < 1e-4, "The drawn curve is Core's circle, normals up.");
                }

            // A typed value: knot 2's Position.y.
            window.Sheet.BeginEdit(2, CurvePreviewTable.PositionColumn, 1);
            Require(window.Sheet.Editor.IsVisible, "Double-click opens the cell editor.");
            window.Sheet.Editor.Text = "0.5";
            window.Sheet.EndEdit(true);
            Pump(window);
            Require(window.CurveTable!.Knot(2).Y == .5f && NodeKnots().Contains("[0,0.5,2]", StringComparison.Ordinal), "A typed value moves the knot and is written to the node: " + NodeKnots());
            Require(undo.Undo() && !NodeKnots().Contains("0.5", StringComparison.Ordinal), "The edit is one undo step.");
            window.SourceChanged(workspace.CreateCurrentSnapshot().Nodes.Single(item => item.Id == spline.Id));
            Pump(window);
            Require(window.CurveTable!.Knot(2).Y == 0, "After undo the viewer shows the node again.");

            // A drag of knot 0 in the view plane, written once on release.
            var view = window.CurveView;
            var start = view.ScreenOf(new CurvePreviewView.Grab(0, 0));
            var before = writes.Count;
            view.Press(start);
            view.Drag(start + new Vector(20, 0));
            view.Drag(start + new Vector(40, 0));
            Require(writes.Count == before && window.CurveTable!.Knot(0).X != 2, "Dragging previews without writing.");
            var (wx, _, wz) = view.ToWorld(new Vector(40, 0)); // the framing stays put while dragging
            view.Release(start + new Vector(40, 0));
            Pump(window);
            var (mx, my, mz) = window.CurveTable!.Knot(0);
            Require(writes.Count == before + 1 && Math.Abs(mx - 2 - wx) < 1e-4 && Math.Abs(mz - wz) < 1e-4 && my == 0,
                $"The release writes the knot moved by the view-plane drag ({mx}, {my}, {mz}).");
            var hit = view.GrabAt(view.ScreenOf(new CurvePreviewView.Grab(3, 0)));
            Require(hit == new CurvePreviewView.Grab(3, 0), "A press on a knot grabs it.");

            // Add after knot 0 (on its segment), then delete it again; a curve keeps two knots.
            window.SelectRows([0]);
            var middle = window.CurveTable!.Sample(0, CurvePreviewTable.Steps / 2).ToArray();
            window.AddKnot();
            Pump(window);
            var added = window.CurveTable!.Knot(1);
            Require(window.CurveTable.KnotCount == 9 && Math.Abs(added.X - middle[0]) < 1e-5 && Math.Abs(added.Z - middle[2]) < 1e-5 &&
                window.Sheet.Selection.SetEquals([1]), "Add knot puts a knot in the middle of the selected knot's segment and selects it.");
            window.DeleteKnots();
            Pump(window);
            Require(window.CurveTable!.KnotCount == 8, "Delete knots removes the selection.");
            window.SelectRows(Enumerable.Range(0, 7));
            window.DeleteKnots();
            Require(window.CurveTable!.KnotCount == 8, "A curve keeps at least two knots.");
            Require(ProceduralSplineKnots.Parse("catmullRom", true, NodeKnots(), "Ring").KnotCount == 8, "The node holds valid knots.");
        }
        finally { window.Close(); }

        // Bezier: the handles are columns and can be grabbed in 3D.
        var bezier = spline with
        {
            Parameters = [new("curveType", "string", System.Text.Json.JsonSerializer.SerializeToElement("bezier")),
                new("knots", "string", System.Text.Json.JsonSerializer.SerializeToElement(
                    "[{\"position\":[0,0,0],\"leave\":[1,1,0]},{\"position\":[3,0,0],\"arrive\":[-1,1,0]}]"))]
        };
        window = new PointSetViewerWindow("Arc", bezier, setKnots: _ => { }) { Width = 900, Height = 600 };
        window.Show();
        try
        {
            window.LoadAsync().GetAwaiter().GetResult();
            Pump(window);
            var curve = window.CurveTable ?? throw new InvalidOperationException("The Bezier curve loads.");
            Require(curve.Bezier && curve.ColumnsFor(PointSetDomain.Point).Any(column => column.Name == "Leave") && curve.SegmentCount == 1, "Bezier knots show their handles.");
            var view = window.CurveView;
            Require(view.GrabAt(view.ScreenOf(new CurvePreviewView.Grab(0, 6))) == new CurvePreviewView.Grab(0, 6), "A press on a handle grabs it.");
            Require(view.ScreenOf(new CurvePreviewView.Grab(1, 0)).X > view.ScreenOf(new CurvePreviewView.Grab(0, 0)).X, "Right is on the right, seen along +Z.");
            Require(ProceduralSplineKnots.Write(curve.Curve.Knots) == "[{\"position\":[0,0,0],\"leave\":[1,1,0]},{\"position\":[3,0,0],\"arrive\":[-1,1,0]}]",
                "Knots are written back with only the fields that differ from their defaults.");
        }
        finally { window.Close(); }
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
            var root = LiberaFx.Tests.PointSetGpuTests.EngineMesh(LiberaFx.Tests.MeshSurfaceFixture.Create());
            var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
            var graph = layer.ChildGraph!;
            var mesh = graph.Nodes.Single(node => node.Kind.Value == LiberaFx.Converter.Cpu.PointSetTable.EngineMeshKind);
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
            var library = LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath();
            using var session = new LiberaFx.Services.Preview.EditorNativeHostSession(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(root), library);
            session.Advance(0);
            var package = LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(root));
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
