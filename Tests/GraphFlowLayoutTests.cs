using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.Media.Imaging;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using LiberaFx.Converter.Cpu;

internal static class GraphFlowLayoutTests
{
    public static void Run()
    {
        _ = new ThemeSettingsService();
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var chain = Enumerable.Range(0, 9).Select(index => graph.CreateNode(GraphNodeKind.Add,
            -9000 + index * 12, 7000 + index * 8)).ToArray();
        for (var index = 1; index < chain.Length; index++)
            Require(graph.TryConnectNodes(chain[index - 1], chain[index], out _, "a"), "Could not connect the test chain.");
        var manual = graph.CreateNode(GraphNodeKind.Float, -7000, 7400);
        var before = graph.CreateSnapshot();
        var revision = graph.History.CurrentNodeId;
        var ids = chain.Select(node => node.Id).ToArray();
        var preview = graph.PreviewLayout(ids);
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.CurrentNodeId == revision,
            "Preview changed graph coordinates or history.");
        var repeated = graph.PreviewLayout(ids.Reverse().ToArray());
        Require(preview.Moves.SequenceEqual(repeated.Moves), "Layout must be deterministic, independent of ID-list order.");
        graph.ApplyLayout(preview.PreviewId);
        var arranged = graph.CreateSnapshot();
        Require(VfxProgram.Compile(before).ToBinary().SequenceEqual(VfxProgram.Compile(arranged).ToBinary()),
            "Layout must not change compiled effect behavior.");
        for (var index = 1; index < chain.Length; index++)
            Require(chain[index].X > chain[index - 1].X + chain[index - 1].RenderedWidth,
                "A chain longer than four nodes wrapped or lost dependency order.");
        Require(manual.X == -7000 && manual.Y == 7400, "Unselected manual coordinates moved.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            graph.History.Redo() && GraphSnapshot.ContentEquals(arranged, graph.CreateSnapshot()),
            "Layout must be exactly one undoable edit.");
        var stale = graph.PreviewLayout(ids);
        graph.RenameNode(graph.GetNode(ids[0]), "Changed after preview");
        Reject(() => graph.ApplyLayout(stale.PreviewId));
        var source = graph.GetNode(ids[0]);
        var fixedPreview = graph.PreviewLayout(ids, [source.Id], originX: -8000, originY: -1200);
        var fixedMove = fixedPreview.Moves.Single(move => move.NodeId == source.Id);
        Require(fixedMove.Fixed && fixedMove.DeltaX == 0 && fixedMove.DeltaY == 0, "A fixed node would move.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var loaded = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult();
            Require(GraphSnapshot.ContentEquals(loaded.Graph, graph.CreateSnapshot()), "Layout coordinates did not persist.");
        }
        VerifyPlanAndGeometry();
        VerifyRerouteAndHorizontalPlacement();
        VerifyColumns();
        VerifyBundledLayout();
        Console.WriteLine("Deterministic flow layout, scope/fixed guards, stale previews, plans, geometry and Undo/Redo passed.");
    }

    // #358: a constant stands beside the node that uses it, in the order of the pins, and not at the left edge.
    private static void VerifyColumns()
    {
        var ids = Enumerable.Range(0, 7).Select(index => new Guid(index + 1, 0, 0, new byte[8])).ToArray();
        var boxes = ids.Select(id => new GraphColumns.Box(id, 200, 100)).ToArray();
        // 0 -> 1 -> 2 -> 3 is the chain; 4 and 5 are constants of 3 (5 in the upper pin), 6 is a constant of 1.
        GraphColumns.Wire[] wires = [new(ids[0], ids[1], 50, 60), new(ids[1], ids[2], 50, 60), new(ids[2], ids[3], 50, 60),
            new(ids[4], ids[3], 50, 108), new(ids[5], ids[3], 50, 84), new(ids[6], ids[1], 50, 84)];
        var places = GraphColumns.Place(boxes, wires, 100, 40);
        Require(places[ids[4]].X == places[ids[2]].X && places[ids[5]].X == places[ids[2]].X && places[ids[6]].X == places[ids[0]].X,
            "A constant must stand in the column just before the node that uses it.");
        Require(places[ids[2]].Y < places[ids[5]].Y && places[ids[5]].Y < places[ids[4]].Y, "Inputs must stand in the order of the pins.");
        Require(places.Values.Min(place => place.Y) == 0 && places.Values.Min(place => place.X) == 0, "The arrangement must start at 0, 0.");
        try { GraphColumns.Place(boxes, [.. wires, new(ids[3], ids[0], 50, 60)], 100, 40); }
        catch (ArgumentException) { return; }
        throw new InvalidOperationException("A cycle must be refused.");
    }

    // Every graph of every sample and standard module: wires go to the right, and nothing overlaps.
    private static void VerifyBundledLayout()
    {
        var root = AppContext.BaseDirectory;
        while (!Directory.Exists(Path.Combine(root, "Assets", "Samples"))) root = Path.GetDirectoryName(root) ?? throw new DirectoryNotFoundException("Assets/Samples");
        var graphs = 0;
        var problems = new List<string>();
        foreach (var file in Directory.GetFiles(Path.Combine(root, "Assets", "Samples"), "*.lfxproj").Order())
        {
            using var stream = new MemoryStream(File.ReadAllBytes(file));
            Check(new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph, Path.GetFileNameWithoutExtension(file));
        }
        var modules = new StandardGroupAssetLibrary().LoadAll(out _);
        Require(modules.Count > 0, "No standard modules.");
        foreach (var module in modules) Check(module.Graph, "Module " + module.Name);
        Require(problems.Count == 0, $"{problems.Count} layout problems in the samples and modules: " + string.Join("; ", problems.Take(12)));
        Console.WriteLine($"Sample layout: {graphs} graphs.");

        void Check(GraphSnapshot graph, string path)
        {
            graphs++;
            problems.AddRange(SnapshotLayout.Problems(graph.Nodes, graph.Connections).Select(problem => path + ": " + problem));
            foreach (var node in graph.Nodes) if (node.ChildGraph is { } child) Check(child, path + "/" + node.Name);
        }
    }

    private static void VerifyRerouteAndHorizontalPlacement()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var created = Enumerable.Range(0, 6).Select(_ => graph.CreateNode(GraphNodeKind.Float)).ToArray();
        Require(created.All(node => Math.Abs(node.Y - 80) < 0.01) &&
                created.Zip(created.Skip(1)).All(pair => pair.First.X < pair.Second.X),
            "Default node creation must stay horizontal left-to-right without 4-column wrapping.");

        var sum = graph.CreateNode(GraphNodeKind.Add, 2200, 80);
        Require(graph.TryConnectNodes(created[0], sum, out _, "a"), "Connect float to add.");
        var originalBinary = VfxProgram.Compile(graph.CreateSnapshot()).ToBinary();
        var connection = graph.Connections.Single();
        var mid = new Point((connection.StartPoint.X + connection.EndPoint.X) * 0.5,
            (connection.StartPoint.Y + connection.EndPoint.Y) * 0.5);
        Require(GraphSceneLayer.HitTestConnection(graph, mid) == connection, "HitTestConnection must detect wire midpoint.");
        var reroute = graph.InsertRerouteOnConnection(connection, mid.X, mid.Y);
        Require(reroute is not null && reroute.IsReroute && graph.Connections.Count == 2,
            "InsertRerouteOnConnection must insert one reroute node and split the wire.");
        var reroutedBinary = VfxProgram.Compile(graph.CreateSnapshot()).ToBinary();
        Require(originalBinary.SequenceEqual(reroutedBinary), "Reroute bypass must compile identically.");
        Require(graph.History.Undo() && graph.Connections.Count == 1 && !graph.Nodes.Any(n => n.IsReroute),
            "Undo must restore the original wire.");
        Require(graph.History.Redo() && graph.Connections.Count == 2 && graph.Nodes.Any(n => n.IsReroute),
            "Redo must reapply the reroute node.");
    }

    private static void VerifyPlanAndGeometry()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        var prior = graph.CreateNode(GraphNodeKind.Float, 80, 80);
        var before = graph.CreateSnapshot();
        var nodes = Enumerable.Range(0, 8).Select(index => new LiberaFxMcpPlanNode("n" + index, "Add",
            "Long readable stage " + index + " with descriptive author text", IsPolymorphic: false)).ToArray();
        var edges = Enumerable.Range(1, 7).Select(index =>
            new LiberaFxMcpPlanConnection("n" + (index - 1), "n" + index, "a")).ToArray();
        Complete(LiberaFxMcpTools.ApplyGraphPlan(provider, nodes, edges, layout: "flow"));
        var added = graph.Nodes.Where(node => !before.Nodes.Any(original => original.Id == node.Id)).ToArray();
        Require(added.Length == 8 && added.Zip(added.Skip(1)).All(pair => pair.First.X < pair.Second.X) &&
            prior.X == 80 && prior.Y == 80, "Flow plans must only position their new nodes.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.Redo(),
            "Creation plus automatic layout must share one history edit.");
        var fork = graph.CreateNode(GraphNodeKind.Add, 900, 200);
        var merge = graph.CreateNode(GraphNodeKind.Add, 1200, 200);
        var first = graph.GetNode(added[0].Id);
        var second = graph.GetNode(added[1].Id);
        Require(graph.TryConnectNodes(first, fork, out _, "a") &&
            graph.TryConnectNodes(fork, merge, out _, "a") &&
            graph.TryConnectNodes(second, merge, out _, "b"), "Could not create branch/merge fixture.");
        var group = graph.CreateNode(GraphNodeKind.GraphGroup, -4000, -3000);
        graph.SetInlinePresentation(group, true, 880, 480);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1400, Height = 900, Content = view };
        window.Show();
        try
        {
            Pump(window);
            var preview = graph.PreviewLayout(graph.Nodes.Select(node => node.Id).ToArray(), originX: -2500, originY: -2000);
            graph.ApplyLayout(preview.PreviewId);
            Pump(window);
            var rendered = view.GetVisualDescendants().OfType<GraphNodeView>().ToArray();
            foreach (var node in graph.Nodes)
            {
                var visual = rendered.Single(item => ReferenceEquals(item.DataContext, node));
                var box = GraphFlowLayout.Bounds(node);
                Require(visual.Bounds.Height <= box.Height + 1 && visual.Bounds.Width <= box.Width + 1,
                    "Layout dimensions underestimated an actual rendered node.");
            }
            var boxes = graph.Nodes.Select(GraphFlowLayout.Bounds).ToArray();
            for (var index = 0; index < boxes.Length; index++)
                for (var other = index + 1; other < boxes.Length; other++)
                    Require(!boxes[index].Intersects(boxes[other]), "Flow layout overlaps rendered nodes or expanded groups.");
            var snapshot = graph.CreateSnapshot();
            view.FrameAll();
            Pump(window);
            CaptureReview(view, "flow-overview.png");
            graph.NavigateToNode([], group.Id);
            Pump(window);
            CaptureReview(view, "flow-group.png");
            Require(GraphSnapshot.ContentEquals(snapshot, graph.CreateSnapshot()),
                "Framing a wide graph or selected node must not reposition it.");
        }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }
    private static void CaptureReview(Control view, string name)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_LAYOUT_REVIEW") is not { Length: > 0 } directory) return;
        if (!Path.IsPathFullyQualified(directory)) throw new ArgumentException("Use an absolute review output path.");
        Directory.CreateDirectory(directory);
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)view.Bounds.Width, (int)view.Bounds.Height));
        bitmap.Render(view);
        using var stream = File.Create(Path.Combine(directory, name));
        bitmap.Save(stream, PngBitmapEncoderOptions.Default);
    }
    private static T Complete<T>(Task<T> task)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromSeconds(15));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted) throw new TimeoutException("Layout MCP timed out.");
        return task.GetAwaiter().GetResult();
    }
    private static void Reject(Action action)
    {
        try { action(); }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException) { return; }
        throw new InvalidOperationException("Stale layout was accepted.");
    }
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
